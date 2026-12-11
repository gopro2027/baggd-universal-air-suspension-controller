// Wire protocol of the "DOWN" manifold module (sold under the Airtekk name, among others).
//
// The module is a generic transparent-UART BLE bridge: service FFF0, notifications on FFF1,
// writes (with response) on FFF2. It advertises the local name "DOWN".
//
// Every frame is   [header] [payload...] [checksum]
//   - the header byte alone sets the frame length (there is no length byte)
//   - the checksum is the sum of every earlier byte, modulo 256
//
//   header  len  direction         meaning
//   02      4    controller->mod   command: 02 cc cc cs, or 02 18 0n cs (apply gear n)
//   04      6    controller->mod   settings write (same layout as the 84 record)
//   06      8    mod->controller   live telemetry, ~every 150 ms: gear tank LF LR RR RF
//   84      6    mod->controller   settings record
//   85      7    both              slot record: slots 1-5 gear presets, slot 6 the PIN
//
// Nothing in this library depends on the build flavor, so the native tests always build it.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace down
{

// ---------------------------------------------------------------- transport

constexpr uint16_t SERVICE_UUID16 = 0xFFF0;
constexpr uint16_t NOTIFY_UUID16 = 0xFFF1;
constexpr uint16_t WRITE_UUID16 = 0xFFF2;
/** Some modules also advertise service data under this UUID. */
constexpr uint16_t ADV_SERVICE_DATA_UUID16 = 0xFFE1;
constexpr const char *ADV_NAME = "DOWN";

constexpr size_t MAX_FRAME = 8;
constexpr uint8_t GEAR_COUNT = 5;
constexpr uint8_t PIN_SLOT = 6;

namespace header
{
constexpr uint8_t COMMAND = 0x02;
constexpr uint8_t SETTINGS_WRITE = 0x04;
constexpr uint8_t TELEMETRY = 0x06;
constexpr uint8_t SETTINGS = 0x84;
constexpr uint8_t SLOT = 0x85;
} // namespace header

/** Frame length for a header byte, 0 if the header is unknown. */
uint8_t frameLength(uint8_t header);
uint8_t checksum(const uint8_t *data, size_t len);

struct Frame
{
    uint8_t len = 0;
    uint8_t b[MAX_FRAME] = {};
    uint8_t header() const { return b[0]; }
};

// ---------------------------------------------------------------- controller -> module

/** Valve targets that have their own command. Each has an up code (even) and a down code (+1). */
enum class Target : uint8_t { LF, RF, LR, RR, Front, Rear };
uint8_t jogCode(Target t, bool up);

Frame buildJog(Target t, bool up);
/** Run stored gear n (1-5). */
Frame buildApplyGear(uint8_t gear);
/** Ask for the 85 record of gear n (1-5). */
Frame buildReadGear(uint8_t gear);
Frame buildReadPin();
Frame buildReadSettings();
/** Purpose not known; listed for completeness, the session never sends it. */
Frame buildNormalState();
/** Drop the car to its lowest position now. */
Frame buildLieDown();
/** Store four corner pressures (integer psi) as gear n. */
Frame buildSaveGear(uint8_t gear, uint8_t lf, uint8_t lr, uint8_t rr, uint8_t rf);
/** Store a 4-digit PIN given as two 2-digit halves (12, 34 for "1234"). 0, 0 clears it. */
Frame buildSetPin(uint8_t hi, uint8_t lo);
/**
 * Login frame: 85 06 12 34 hi lo cs, with the last byte as seen in practice: it is not the plain
 * checksum (12 and 34 are added in decimal). Kept for reference; the session never sends it.
 */
Frame buildLogin(uint8_t hi, uint8_t lo);
/** Settings write: the four data bytes of an 84 record, sent under header 04. */
Frame buildSettingsWrite(const uint8_t data[4]);

// ---------------------------------------------------------------- module -> controller

struct Telemetry
{
    uint8_t gear = 0; // 1-5, 0 = none (values above 5 read as none)
    uint8_t tank = 0; // psi
    uint8_t lf = 0, lr = 0, rr = 0, rf = 0; // psi
};

struct GearRecord
{
    uint8_t gear = 0;
    uint8_t lf = 0, lr = 0, rr = 0, rf = 0; // psi
};

struct PinRecord
{
    bool set = false;
    uint8_t hi = 0, lo = 0;
};

/**
 * The 4-byte settings record (84 from the module, 04 to it).
 *   d[0]: ignition: bit 0 = enable flag, bits 1+ = gear to enter when the ignition comes on
 *   d[1]: unknown, copied back unchanged
 *   d[2]: gear enable mask, bit g for gear g (1-5)
 *   d[3]: bit 2 = drop the car when the ignition turns off; other bits copied unchanged
 *
 * UNVERIFIED: a 0 bit is taken to mean "on" and a 1 bit "off"; not yet confirmed on a module.
 * Every flag goes through flagOn()/flagBit(), so flipping the polarity is one change.
 */
struct Settings
{
    uint8_t d[4] = {};

    static constexpr bool flagOn(uint8_t bit) { return bit == 0; }
    static constexpr uint8_t flagBit(bool on) { return on ? 0 : 1; }

    bool ignitionEnabled() const { return flagOn(d[0] & 1); }
    uint8_t ignitionGear() const { uint8_t g = d[0] >> 1; return g > 6 ? 6 : g; }
    bool gearEnabled(uint8_t gear) const { return flagOn((d[2] >> gear) & 1); }
    bool dropOnIgnitionOff() const { return flagOn((d[3] >> 2) & 1); }

    void setIgnition(bool enabled, uint8_t gear) { d[0] = (uint8_t)((gear << 1) | flagBit(enabled)); }
    void setGearEnabled(uint8_t gear, bool on)
    {
        d[2] = (uint8_t)((d[2] & ~(1u << gear)) | (flagBit(on) << gear));
    }
    void setDropOnIgnitionOff(bool on) { d[3] = (uint8_t)((d[3] & ~0x04u) | (flagBit(on) << 2)); }
};

Telemetry decodeTelemetry(const Frame &f);
GearRecord decodeGear(const Frame &f);
PinRecord decodePin(const Frame &f);
Settings decodeSettings(const Frame &f);
inline bool isPinRecord(const Frame &f) { return f.header() == header::SLOT && f.b[1] == PIN_SLOT; }
inline bool isGearRecord(const Frame &f)
{
    return f.header() == header::SLOT && f.b[1] >= 1 && f.b[1] <= GEAR_COUNT;
}

// ---------------------------------------------------------------- stream parser

/**
 * Splits a byte stream into frames. Several frames may arrive in one notification, or one frame
 * across two. An unknown header or a bad checksum drops one byte and resyncs.
 */
class FrameParser
{
public:
    /** Feed bytes; returns true and fills `out` for every complete frame (call until false). */
    void push(const uint8_t *data, size_t len);
    bool next(Frame &out);
    void reset() { count_ = 0; }
    uint32_t errors() const { return errors_; }

private:
    uint8_t buf_[64] = {};
    size_t count_ = 0;
    uint32_t errors_ = 0;
    void drop(size_t n);
};

} // namespace down
