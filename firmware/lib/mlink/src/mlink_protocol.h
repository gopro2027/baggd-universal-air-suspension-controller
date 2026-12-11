// BLE protocol spoken by Air Lift Performance 3P/3H manifolds: framing, constants, encoders and
// decoders. C++ version of packages/baggd-ble/src/protocol.ts. Portable: no Arduino, NimBLE or
// LVGL dependencies. Unofficial; not affiliated with Air Lift Company.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <functional>

namespace mlink
{

// ---------------------------------------------------------------- GATT (Microchip RN4020 MLDP)

constexpr const char *MLDP_SERVICE_UUID = "00035b03-58e6-07dd-021a-08123a000300";
constexpr const char *MLDP_DATA_CHAR_UUID = "00035b03-58e6-07dd-021a-08123a000301";
constexpr const char *MLDP_CONTROL_CHAR_UUID = "00035b03-58e6-07dd-021a-08123a0003ff";
/** Outgoing frames are split into writes of at most this many bytes. */
constexpr size_t BLE_CHUNK_SIZE = 20;

// ---------------------------------------------------------------- framing

constexpr uint8_t MESSAGE_ID = 0x18;
constexpr uint8_t SOURCE_ECU = 0;
constexpr uint8_t SOURCE_PCC = 2;
constexpr uint8_t SOURCE_PHONE = 3;
constexpr int ACCEPT_ANY_SOURCE = -1;

/** The length byte allows 255; the largest real payload (EE_SECTOR_REPLY) is 126. */
constexpr size_t MAX_DATA = 255;
/** sync(4) + header(5) + data + checksum(1) */
constexpr size_t MAX_FRAME = 4 + 5 + MAX_DATA + 1;

namespace pgn
{
constexpr uint16_t EE_SECTOR_READ = 10000;
constexpr uint16_t EE_SECTOR_REPLY = 10013;
constexpr uint16_t CONNECT = 20000;
constexpr uint16_t CONNECT_REPLY = 20013;
constexpr uint16_t ECU_FAULT = 65280;
constexpr uint16_t ECU_STATUS = 65300;
constexpr uint16_t SPRING_PRESSURE = 65301;
constexpr uint16_t SPRING_HEIGHT = 65302;
constexpr uint16_t ANALOG_STATUS = 65303;
constexpr uint16_t IO_STATUS = 65304;
constexpr uint16_t TARGET_HEIGHT = 65305;
constexpr uint16_t TARGET_PRESSURE = 65306;
constexpr uint16_t ACCEL = 65307;
constexpr uint16_t SPRING_HEIGHT_AD = 65308;
constexpr uint16_t CONTROLLER_STATUS = 65400;
constexpr uint16_t MANUAL_CONTROL = 65404;
constexpr uint16_t EE_MEMORY = 65500;
constexpr uint16_t EE_MEMORY_REPLY = 65513;
constexpr uint16_t VARIABLE = 65520;
constexpr uint16_t VARIABLE_REPLY = 65533;
} // namespace pgn

namespace action
{
constexpr uint8_t READ = 0;
constexpr uint8_t WRITE = 1;
constexpr uint8_t COMMIT_FLASH = 2;
constexpr uint8_t READ_OK = 16;
constexpr uint8_t WRITE_OK = 17;
constexpr uint8_t COMMIT_OK = 18;
} // namespace action

struct Frame
{
    uint16_t pgn = 0;
    uint8_t source = 0;
    uint8_t len = 0;
    uint8_t data[MAX_DATA] = {};
};

/** A complete encoded frame ready to be chunked onto the MLDP data characteristic. */
struct Packet
{
    uint8_t bytes[MAX_FRAME];
    uint16_t len = 0;
};

/** One's complement of the 8-bit sum of bytes [from, to). Covers messageId..last data byte. */
uint8_t checksum(const uint8_t *bytes, size_t from, size_t to);

/** AA 55 AA 56 | 18 pgnLo pgnHi src len | data[len] | checksum */
Packet encodeFrame(uint16_t pgn, const uint8_t *data, uint8_t len, uint8_t source = SOURCE_PHONE);

/**
 * Streaming de-framer. Feed it raw notification
 * payloads in arrival order; frames may be split across or packed into notifications.
 */
class FrameParser
{
public:
    using Callback = std::function<void(const Frame &)>;

    /** acceptSource: only frames from this source are accepted (default SOURCE_ECU). */
    explicit FrameParser(Callback onFrame, int acceptSource = SOURCE_ECU);

    void push(const uint8_t *data, size_t len);
    void reset();

    /** Frames that failed header or checksum validation. */
    uint32_t errors = 0;

private:
    void pushByte(uint8_t b);

    Callback onFrame_;
    int acceptSource_;
    uint32_t sync_ = 0;
    enum class State : uint8_t { Sync, Header, Data } state_ = State::Sync;
    uint8_t buf_[MAX_FRAME + 8] = {};
    size_t count_ = 0;
};

// ---------------------------------------------------------------- wire enums

/** ECU control mode, as carried in the mode bytes of ECU_STATUS and CONTROLLER_STATUS. */
namespace mode
{
constexpr uint8_t HEIGHT_PRESET = 0;
constexpr uint8_t HEIGHT_HOLD = 1;
constexpr uint8_t PRESSURE_PRESET = 2;
constexpr uint8_t PRESSURE_HOLD = 3;
constexpr uint8_t DIRECT = 4;
constexpr uint8_t VALVES = 5;
constexpr uint8_t CAL_LIMITS = 6;
constexpr uint8_t CAL_PRESSURE = 7;
constexpr uint8_t CAL_HEIGHT = 8;
constexpr uint8_t CAL_FACTORY = 9;
constexpr uint8_t CAL_ACCEL = 10;
constexpr uint8_t STARTUP = 11;
constexpr uint8_t CAL_HEIGHT_MANUAL = 12;
constexpr uint8_t DEMO = 13;
constexpr uint8_t CAL_LEAK = 14;
constexpr uint8_t CAL_PRESSURE_MANUAL = 15;
constexpr uint8_t CAL_BUSY = 16;
constexpr uint8_t FAULTED = 17; // "ERROR" collides with a Windows macro in native builds
} // namespace mode

const char *modeName(uint8_t controlMode);

/** Corner index used everywhere: pressure/height arrays, manual spring bits, presets. */
enum Corner : uint8_t { LF = 0, RF = 1, LR = 2, RR = 3 };
constexpr uint8_t CORNER_MASK_ALL = 0x0F;
constexpr uint8_t CORNER_MASK_FRONT = (1 << LF) | (1 << RF);
constexpr uint8_t CORNER_MASK_REAR = (1 << LR) | (1 << RR);

/** Direction byte of MANUAL_CONTROL. */
namespace direction
{
constexpr uint8_t NONE = 0;
constexpr uint8_t UP = 1;
constexpr uint8_t DOWN = 2;
constexpr uint8_t FULL_UP = 3;
constexpr uint8_t FULL_DOWN = 4;
inline bool isUp(uint8_t d) { return d == UP || d == FULL_UP; }
} // namespace direction

constexpr uint8_t UI_STATUS_NOT_CONNECTED = 0;
constexpr uint8_t UI_STATUS_CONNECTED = 16;

// ---------------------------------------------------------------- phone -> ECU builders

struct ControllerStatus
{
    uint8_t status = UI_STATUS_NOT_CONNECTED;
    uint8_t controlMode = 255;
    uint8_t modeParam = 255;
    uint8_t commandSeq = 0;
    uint8_t compressorDisabled = 0; // 2-bit field
    uint8_t compressorForceOn = 0;  // 2-bit field
};

Packet buildControllerStatus(const ControllerStatus &s);
/** springs: [LF, RF, LR, RR] valve active (0/1). */
Packet buildManualControl(const uint8_t springs[4], uint8_t dir);
Packet buildConnect(const uint8_t clientId[8]);
Packet buildGetVariable(uint8_t variableId);
Packet buildSetVariable(uint8_t variableId, uint8_t value);
Packet buildGetRecord(uint8_t recordId, uint8_t variableId);
/**
 * EE_MEMORY write. legacyEncoding=true sends byte 6 as (value >> 14) & 0xFF, matching what the
 * manifold receives from existing controllers; false sends plain little-endian (>> 24). They only
 * differ for values >= 16384.
 */
Packet buildWriteRecord(uint8_t recordId, uint8_t variableId, uint32_t value, bool legacyEncoding = true);
Packet buildCommitFlash();
Packet buildGetSector(uint8_t recordId);

// ---------------------------------------------------------------- ECU -> phone decoders

struct EcuStatus
{
    uint8_t okState = 3, pressureState = 0, pcState = 3;
    uint8_t activeMode = 0, modeStep = 0, controlMode = 0, modeParam = 0;
    uint8_t controlSource = 0, ecuSeq = 0;
    bool demoMode = false;
};

struct AnalogStatus
{
    uint16_t tank = 0; // 0.1 psi
    uint16_t ext5vSense = 0, pcbTemperature = 0, input1 = 0;
};

struct IoStatus
{
    bool outputs[2] = {false, false};
};

struct Accel
{
    uint16_t x = 0, y = 0, z = 0;
    uint8_t isMoving = 255;       // 0/1, 255 = error/unknown
    uint8_t isAccelerating = 255; // 0/1, 255 = error/unknown
};

struct EcuFaults
{
    uint8_t heightSensorLimit = 0;      // bit per corner
    uint8_t heightSensorNotPresent = 0; // bit per corner
    uint8_t pressureSensor = 0;         // bits 0-3 corners, bit 4 tank
    uint8_t calibration = 0;            // bit0 factory, 1 height limit, 2 pressure, 3 height, 4 accel
    uint8_t compressor = 0;             // bit0 freeze, 1 overrun, 2 tank pressure low
    uint8_t power = 0;                  // bit0 invalid mount, 1 high voltage, 2 low voltage, 3 ECU over-temp
    uint8_t valve = 0;                  // bits 0-5
    uint8_t heightSensorRange = 0;      // bit per corner
    uint8_t misc = 0;                   // bits 0-3 leak per corner, 4 BT fault, 5 min height, 6 version
    bool any() const;
};

struct RecordReply
{
    uint8_t action = 0, recordId = 0, variableId = 0;
    uint32_t value = 0;
};

struct VariableReply
{
    uint8_t action = 0, variableId = 0;
    uint32_t value = 0;
};

constexpr size_t SECTOR_VALUES = 31;
struct SectorReply
{
    uint8_t action = 0, recordId = 0;
    uint8_t count = 0;
    uint32_t values[SECTOR_VALUES] = {};
};

EcuStatus decodeEcuStatus(const Frame &f);
void decodeQuad(const Frame &f, uint16_t out[4]);
AnalogStatus decodeAnalogStatus(const Frame &f);
IoStatus decodeIoStatus(const Frame &f);
Accel decodeAccel(const Frame &f);
EcuFaults decodeFaults(const Frame &f);
RecordReply decodeRecordReply(const Frame &f);
VariableReply decodeVariableReply(const Frame &f);
SectorReply decodeSectorReply(const Frame &f);
/** Versions are packed major.minor.patch in the top three bytes of a u32. */
void formatVersion(uint32_t value, char *out, size_t outLen);

// ---------------------------------------------------------------- records & variables

namespace variable
{
constexpr uint8_t ECU_API_VERSION = 0;
constexpr uint8_t ECU_FIRMWARE_VERSION = 1;
constexpr uint8_t DISPLAY_API_VERSION = 2;
constexpr uint8_t DISPLAY_FIRMWARE_VERSION = 3;
constexpr uint8_t HEIGHT_SENSOR_AD_MODE = 144;
} // namespace variable

namespace record
{
constexpr uint8_t HEIGHT_PRESETS = 6;
constexpr uint8_t PRESSURE_PRESETS = 8;
constexpr uint8_t DISPLAY_SETTINGS = 12;
constexpr uint8_t IDENTITY = 18; // serial (vars 1-12) and MAC suffix (vars 17-20), 1 char each
} // namespace record

inline uint8_t presetVariableId(uint8_t preset, uint8_t corner) { return (uint8_t)(1 + preset * 4 + corner); }

constexpr double PSI_TO_BAR = 0.0689475729;

} // namespace mlink
