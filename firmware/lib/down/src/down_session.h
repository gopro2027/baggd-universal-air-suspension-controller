// Session engine for the DOWN manifold module. Same shape as mlink::Session so the BLE task, the
// manual arbiter and the UI can drive either one:
//
//   session.begin(now)               when the BLE link is up
//   session.onBytes(data, len, now)  for every notification
//   session.tick(now)                every ~10 ms
//   session.end()                    when the link drops
//
// The module needs no login and no keep-alive: it streams telemetry by itself. Jogs are resent
// every 100 ms while held and nothing is sent on release. On connect the session only reads
// (PIN state, settings, the five gears); it never writes persistent state unless asked to.
//
// The live state is published as an mlink::State so the existing UI shows it unchanged: pressures
// and tank in 0.1 psi, pressure mode on, active gear as a pressure preset. DOWN-only state (PIN,
// settings record, which gears are known) is in extra().
#pragma once

#include "down_protocol.h"
#include "mlink_session.h"

#include <functional>
#include <vector>

namespace down
{

/** The module keeps a valve open only briefly per jog, so a held move stutters at 200 ms. */
constexpr uint32_t JOG_REPEAT_MS = 100;
constexpr uint32_t PRESET_COOLDOWN_MS = 3000;
constexpr uint32_t REREAD_DELAY_MS = 500;
constexpr uint32_t RX_TIMEOUT_MS = mlink::RX_TIMEOUT_MS;
/** If no telemetry has arrived this long after connecting, poke the module with a PIN read. */
constexpr uint32_t WAKE_AFTER_MS = 2000;
constexpr uint32_t SAVE_TIMEOUT_MS = 2500;

struct Extra
{
    bool pinKnown = false;
    bool pinSet = false;
    bool settingsValid = false;
    Settings settings;
    bool presetKnown[GEAR_COUNT] = {};
};

class Session : public mlink::ManualTarget
{
public:
    using Writer = std::function<void(const uint8_t *frame, size_t len)>;
    using Done = std::function<void(bool ok)>;
    using TxIdle = std::function<bool()>;

    /** The writer gets exactly one whole frame per call. */
    explicit Session(Writer writer);
    /** False while earlier frames still wait to go out. Jog repeats wait for it, so a slow link
     *  never piles up jogs that would keep the car moving after release. */
    void setTxIdle(TxIdle txIdle) { txIdle_ = std::move(txIdle); }

    // ---- lifecycle
    void begin(uint32_t nowMs);
    void end();
    void onBytes(const uint8_t *data, size_t len, uint32_t nowMs);
    void tick(uint32_t nowMs);
    bool rxTimedOut(uint32_t nowMs) const;

    const mlink::State &state() const override { return state_; }
    const Extra &extra() const { return extra_; }
    uint32_t revision() const { return revision_; }

    // ---- driving
    /** Apply gear preset 0-4. False without telemetry, for an unreported gear or within 3 s. */
    bool recallPreset(uint8_t preset);
    bool manual(uint8_t cornerMask, uint8_t dir) override;
    void manualRelease(uint8_t cornerMask) override;
    void releaseAll() { manualRelease(mlink::CORNER_MASK_ALL); }
    bool lieDown();

    // ---- stored on the module (persistent)
    /** Store values (0.1 psi, mlink corner order) as preset 0-4. done(ok) once read back. */
    void savePreset(uint8_t preset, const uint16_t values[4], Done done = nullptr);
    bool setIgnition(bool enabled, uint8_t gear);
    bool setGearEnabled(uint8_t gear, bool on);
    bool setDropOnIgnitionOff(bool on);
    /** 0-9999; 0 clears the PIN. */
    bool setPin(uint16_t pin);

private:
    struct Scheduled
    {
        uint32_t due;
        Frame frame;
    };
    struct PendingSave
    {
        bool active = false;
        uint8_t gear = 0;
        uint8_t v[4] = {}; // lf lr rr rf as sent
        uint32_t deadline = 0;
        Done done;
    };

    void send(const Frame &f);
    void schedule(uint32_t delayMs, const Frame &f);
    void sendJogs();
    void handle(const Frame &f);
    bool writeSettings(const Settings &s);
    void changed() { revision_++; }

    Writer writer_;
    TxIdle txIdle_;
    FrameParser parser_;
    mlink::State state_;
    Extra extra_;
    uint32_t revision_ = 0;
    uint32_t now_ = 0;
    uint32_t begunAt_ = 0;
    bool woke_ = false;
    bool telemetrySeen_ = false;
    uint32_t lastJog_ = 0;
    uint32_t lastPreset_ = 0;
    bool presetSent_ = false;
    std::vector<Scheduled> queue_;
    PendingSave save_;
};

} // namespace down
