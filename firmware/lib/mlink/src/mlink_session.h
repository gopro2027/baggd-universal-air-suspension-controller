// Manifold session engine: authorisation, the 250 ms keep-alive/control loop, request/response
// with retries, and a live state model. C++ version of packages/baggd-ble/src/client.ts, as a
// non-blocking engine:
//
//   session.begin(clientId, now)   when the BLE link is up
//   session.onBytes(data, len, now) for every MLDP notification
//   session.tick(now)               every ~10 ms
//   session.end()                   when the link drops
//
// Outgoing bytes go through the Writer, one chunk of <= 20 bytes per call. All methods must be
// called from one thread (the BLE task); the UI talks to it through src/app/bridge.
#pragma once

#include "mlink_protocol.h"

#include <deque>
#include <functional>
#include <memory>

namespace mlink
{

constexpr uint32_t TICK_PERIOD_MS = 250;   // keep-alive period
constexpr uint32_t REPLY_TIMEOUT_MS = 550; // per-attempt reply timeout
constexpr uint8_t REQUEST_ATTEMPTS = 3;
constexpr uint32_t RX_TIMEOUT_MS = 4000;    // 400 ticks of 10 ms
constexpr uint32_t CAL_PULSE_MS = 750;      // manual-cal Continue pulse

// ---------------------------------------------------------------- manifold settings

/** Manifold settings exposed in the settings screens. */
enum SettingId : uint8_t
{
    SET_RISE_ON_START,     // (9,3) 0/1
    SET_PRESET_MAINTAIN,   // (9,2) 0/1
    SET_MIN_DRIVE_HEIGHT,  // (9,4) 0.1 % (0..1000, app steps of 10), marker (18,13)
    SET_CONTROL_MODE,      // (9,1) 0 height, 1 pressure (also "pressure only" for calibration)
    SET_EQUALIZE,          // (9,6) 0/1, marker (18,13). "Anti cross-load" in height mode
    SET_SHOW_MODE,         // (9,7) 0/1
    SET_MIN_BATTERY,       // (9,5) 0.1 V (100..150)
    SET_PRESET_MODE,       // (12,12) 0 double tap, 1 single tap
    SET_DISPLAY_UNITS,     // (12,7) 0 psi, 1 bar
    SET_ALL_UP_BUTTON,     // (12,8) 0 all up, 1 front up, 2 preset
    SET_ALL_DOWN_BUTTON,   // (12,9) 0 all down, 1 front down, 2 preset, 3 air out
    SET_MAX_TANK,          // (3,2) 0.1 psi (1500..2000)
    SET_COMPRESSOR_COUNT,  // (3,6) 0 single, 1 dual
    SET_DUTY_OFF,          // (3,3) ms
    SET_DUTY_ON,           // (3,4) ms, marker (18,15) after the pair
    SET_COUNT
};

struct SettingDef
{
    uint8_t record;
    uint8_t variable;
    uint8_t markerVar; // write (18, markerVar) = 1 afterwards; 0 = none
};
const SettingDef &settingDef(SettingId id);

/** Duty-cycle presets from SettingsCompressor: index -> (3,3) off, (3,4) on. */
struct DutyPreset
{
    const char *label;
    uint32_t off, on;
};
constexpr uint8_t DUTY_PRESET_COUNT = 5;
const DutyPreset &dutyPreset(uint8_t i);
/** duty = on / (off + on), bucketed into levels. Returns 0..4, or -1 if unknown. */
int dutyPresetFromValues(int64_t off, int64_t on);

// ---------------------------------------------------------------- state

enum class LinkPhase : uint8_t
{
    Idle,       // no link
    Connecting, // CONNECT sent, waiting for reply
    Rejected,   // CONNECT answered with "not authorised"
    NoReply,    // CONNECT never answered
    Sync,       // authorised, waiting for ECU status / control
    Running,    // we have control
};

struct Presets
{
    bool valid = false;
    uint16_t v[5][4] = {};
};

struct CalibrationFlags
{
    bool valid = false;
    uint32_t accel = 0, accelMount = 0, pressureOnly = 0, heightLimit = 0, heightAlg = 0, pressureAlg = 0;
    /** Calibration flags: anything not equal to 1 means calibration is needed. */
    bool needsCalibration() const;
};

struct DisplaySettings
{
    bool valid = false;
    uint8_t rotation = 0, units = 0, allUp = 0, allDown = 0, refreshRate = 0, presetMode = 0;
};

struct State
{
    LinkPhase phase = LinkPhase::Idle;
    bool haveControl = false;
    /** ECU was in a calibration mode when we connected; we are sending the hands-off status. */
    bool calibrationInProgress = false;

    bool statusValid = false;
    EcuStatus status;
    bool pressureValid = false, heightValid = false, analogValid = false, ioValid = false;
    bool accelValid = false, faultsValid = false, targetHeightValid = false, targetPressureValid = false;
    bool heightAdValid = false;
    uint16_t pressure[4] = {};       // 0.1 psi
    uint16_t pressureFiltered[4] = {}; // 0.1 psi, low-pass filtered
    uint16_t height[4] = {};         // 0.1 % of travel
    uint16_t targetPressure[4] = {};
    uint16_t targetHeight[4] = {};
    uint16_t heightAd[4] = {};
    AnalogStatus analog;
    IoStatus io;
    Accel accel;
    EcuFaults faults;

    bool versionsValid = false;
    bool versionMismatch = false;
    char ecuApiVersion[12] = "";
    char ecuVersion[12] = "";
    char displayApiVersion[12] = "";
    char displayVersion[12] = "";

    Presets heightPresets, pressurePresets;
    DisplaySettings display;
    CalibrationFlags calibration;
    bool sensorInvertedValid = false;
    uint8_t sensorInverted[4] = {};

    bool identityValid = false;
    char serial[13] = "";
    char macSuffix[5] = "";

    int32_t settings[SET_COUNT];

    uint8_t compressorDisabled = 0;
    uint8_t compressorForceOn = 0;
    /** Current manual-control request (what we are sending). */
    uint8_t springs = 0; // bit per corner
    uint8_t direction = 0;

    bool syncDone = false;
    uint32_t framesRx = 0, parseErrors = 0, requestFailures = 0;
    uint32_t lastFrameMs = 0;

    State();
    bool pressureMode() const { return status.pressureState > 0; }
};

// ---------------------------------------------------------------- session

/**
 * What ManualArbiter drives: a session that opens/closes valves and reports the current request
 * in state().springs / state().direction. Implemented by mlink::Session and down::Session.
 */
class ManualTarget
{
public:
    virtual ~ManualTarget() = default;
    virtual const State &state() const = 0;
    virtual bool manual(uint8_t cornerMask, uint8_t dir) = 0;
    virtual void manualRelease(uint8_t cornerMask) = 0;
};

class Session : public ManualTarget
{
public:
    using Writer = std::function<void(const uint8_t *chunk, size_t len)>;
    using Done = std::function<void(bool ok)>;
    using ValueDone = std::function<void(bool ok, uint32_t value)>;
    using SectorDone = std::function<void(bool ok, const SectorReply &reply)>;
    using FrameHook = std::function<void(const Frame &)>;

    explicit Session(Writer writer);

    // ---- lifecycle
    void begin(const uint8_t clientId[8], uint32_t nowMs);
    void end();
    void onBytes(const uint8_t *data, size_t len, uint32_t nowMs);
    void tick(uint32_t nowMs);
    bool rxTimedOut(uint32_t nowMs) const;

    const State &state() const override { return state_; }
    /** Increments whenever state() changes, so observers can cheaply detect updates. */
    uint32_t revision() const { return revision_; }
    /** Optional raw frame observer (diagnostics). */
    FrameHook onFrame;

    // ---- driving
    /** Recall preset 0-4. Fails (returns false) without control. */
    bool recallPreset(uint8_t preset);
    /** Open valves for cornerMask in direction . False if the direction conflicts. */
    bool manual(uint8_t cornerMask, uint8_t dir) override;
    /** Close valves for cornerMask. */
    void manualRelease(uint8_t cornerMask) override;
    void releaseAll() { manualRelease(CORNER_MASK_ALL); }
    void setCompressorDisabled(bool disabled);
    /** 0 = automatic, 1 = force on, 2 = force off (SettingsCompressor's on/off dialog). */
    void setCompressorForceOn(uint8_t value);
    /** Take control while a calibration is running. Aborts the running calibration. */
    void takeControlFromCalibration();

    // ---- calibration primitives (used by CalibrationWizard)
    /** controlMode = mode, modeParam = 1, no sequence bump; sent immediately. */
    void calStart(uint8_t controlMode);
    /** ControlMode = MANUAL_CONTROL, modeParam = 0; closes valves; sent immediately. */
    void calStop();
    /** Manual-cal Continue: modeParam = sub for 750 ms, then 255. */
    void calPulse(uint8_t sub);
    uint8_t uiControlMode() const { return ui_.controlMode; }
    uint8_t uiModeParam() const { return ui_.modeParam; }

    // ---- requests (queued; one in flight; 3 attempts x 550 ms)
    void getRecord(uint8_t record, uint8_t variable, ValueDone done);
    void writeRecord(uint8_t record, uint8_t variable, uint32_t value, Done done);
    void commitFlash(Done done);
    void getVariable(uint8_t variable, ValueDone done);
    void setVariable(uint8_t variable, uint8_t value, Done done);
    void getSector(uint8_t record, SectorDone done);

    // ---- composite operations
    void syncAll();
    void syncPresets(Done done = nullptr);
    void syncCalibration(Done done = nullptr);
    void readSettings(const SettingId *ids, size_t count, Done done = nullptr);
    /** Write a setting, including its marker write. Updates state on success. */
    void writeSetting(SettingId id, int32_t value, Done done = nullptr);
    /** SettingsCompressor duty cycle: (3,3), (3,4), then marker (18,15). */
    void writeDutyCycle(uint8_t presetIndex, Done done = nullptr);
    /** Save a preset: 4 record writes, commit, re-read presets. */
    void savePreset(uint8_t preset, const uint16_t values[4], bool pressure, Done done = nullptr);
    /** Factory reset: 14 records <- 255. Caller should wait ~5 s after. */
    void factoryReset(Done done = nullptr);

    size_t pendingRequests() const { return jobs_.size() + (inflight_ ? 1 : 0); }

private:
    struct Group
    {
        Done done;
        int remaining = 0;
        bool failed = false;
        bool sealed = false;
    };

    struct Job
    {
        Packet packet;
        std::function<bool(const Frame &)> match;
        std::function<void(const Frame *)> done; // nullptr frame = failed
        std::shared_ptr<Group> group;
        uint8_t attempts = 0;
        uint32_t deadline = 0;
    };

    void send(const Packet &p);
    void sendStatus();
    void sendManual();
    void enqueue(Job job);
    void startNext();
    void finishInflight(const Frame *reply);
    void handleFrame(const Frame &f);
    void keepAlive();
    void changed() { revision_++; }
    std::shared_ptr<Group> group(Done done);
    void seal(const std::shared_ptr<Group> &g);
    void jobFinished(const std::shared_ptr<Group> &g, bool ok);
    void enqueueRecordRead(uint8_t record, uint8_t variable, std::shared_ptr<Group> g, std::function<void(uint32_t)> store);
    void enqueueRecordWrite(uint8_t record, uint8_t variable, uint32_t value, std::shared_ptr<Group> g);
    void enqueueSectorRead(uint8_t record, std::shared_ptr<Group> g, std::function<void(const SectorReply &)> store);
    void enqueueVariableRead(uint8_t variable, std::shared_ptr<Group> g, std::function<void(uint32_t)> store);
    void filterPressure(int i, uint16_t raw);

    Writer writer_;
    FrameParser parser_;
    State state_;
    uint32_t revision_ = 0;
    uint32_t now_ = 0;

    ControllerStatus ui_;
    enum class TxPhase : uint8_t { Status, Control } txPhase_ = TxPhase::Status;
    uint32_t lastTick_ = 0;
    bool tickNow_ = false;
    bool overrideCalibration_ = false;
    bool ending_ = false;
    uint32_t pulseUntil_ = 0;
    uint8_t pulseSub_ = 0;
    uint32_t pressureAccum_[4] = {};

    std::deque<Job> jobs_;
    std::unique_ptr<Job> inflight_;
};

} // namespace mlink
