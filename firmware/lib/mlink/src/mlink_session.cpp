#include "mlink_session.h"

#include <string.h>

namespace mlink
{

// ---------------------------------------------------------------- settings tables

static const SettingDef SETTING_DEFS[SET_COUNT] = {
    {9, 3, 0},   // SET_RISE_ON_START
    {9, 2, 0},   // SET_PRESET_MAINTAIN
    {9, 4, 13},  // SET_MIN_DRIVE_HEIGHT
    {9, 1, 0},   // SET_CONTROL_MODE
    {9, 6, 13},  // SET_EQUALIZE
    {9, 7, 0},   // SET_SHOW_MODE
    {9, 5, 0},   // SET_MIN_BATTERY
    {12, 12, 0}, // SET_PRESET_MODE
    {12, 7, 0},  // SET_DISPLAY_UNITS
    {12, 8, 0},  // SET_ALL_UP_BUTTON
    {12, 9, 0},  // SET_ALL_DOWN_BUTTON
    {3, 2, 0},   // SET_MAX_TANK
    {3, 6, 0},   // SET_COMPRESSOR_COUNT
    {3, 3, 0},   // SET_DUTY_OFF
    {3, 4, 0},   // SET_DUTY_ON (the marker is written by writeDutyCycle after the pair)
};

const SettingDef &settingDef(SettingId id) { return SETTING_DEFS[id < SET_COUNT ? id : 0]; }

static const DutyPreset DUTY_PRESETS[DUTY_PRESET_COUNT] = {
    {"33%", 1200000, 600000},
    {"50%", 900000, 900000},
    {"66%", 600000, 1200000},
    {"75%", 420000, 1380000},
    {"100%", 0, 1800000},
};

const DutyPreset &dutyPreset(uint8_t i) { return DUTY_PRESETS[i < DUTY_PRESET_COUNT ? i : 0]; }

int dutyPresetFromValues(int64_t off, int64_t on)
{
    if (off < 0 || on < 0 || off + on <= 0)
        return -1;
    int pct = (int)((float)on / (float)(off + on) * 100.0f);
    if (pct < 40) return 0;
    if (pct < 55) return 1;
    if (pct < 70) return 2;
    if (pct < 80) return 3;
    if (pct < 110) return 4;
    return -1;
}

bool CalibrationFlags::needsCalibration() const
{
    if (!valid)
        return false;
    bool z = accel != 1 || accelMount != 1 || pressureAlg != 1;
    if (pressureOnly == 0 && (heightAlg != 1 || heightLimit != 1))
        z = true;
    return z;
}

State::State()
{
    for (auto &s : settings)
        s = -1;
}

// ---------------------------------------------------------------- lifecycle

Session::Session(Writer writer)
    : writer_(std::move(writer)), parser_([this](const Frame &f) { handleFrame(f); }, SOURCE_ECU) {}

void Session::begin(const uint8_t clientId[8], uint32_t nowMs)
{
    end();
    now_ = nowMs;
    state_.phase = LinkPhase::Connecting;
    state_.lastFrameMs = nowMs;
    changed();

    Job j;
    j.packet = buildConnect(clientId);
    j.match = [](const Frame &f) { return f.pgn == pgn::CONNECT_REPLY; };
    j.done = [this](const Frame *f) {
        if (!f)
        {
            state_.phase = LinkPhase::NoReply;
        }
        else if (f->data[0] == 1)
        {
            state_.phase = LinkPhase::Sync;
            lastTick_ = now_;
        }
        else
        {
            state_.phase = LinkPhase::Rejected;
        }
        changed();
    };
    enqueue(std::move(j));
}

void Session::end()
{
    // Tell everyone waiting that their request failed. Completion callbacks may try to queue
    // follow-up work; ending_ makes enqueue() drop it.
    ending_ = true;
    std::deque<Job> pending;
    pending.swap(jobs_);
    if (inflight_)
    {
        pending.push_front(std::move(*inflight_));
        inflight_.reset();
    }
    for (auto &j : pending)
        if (j.done)
            j.done(nullptr);
    jobs_.clear();
    inflight_.reset();
    ending_ = false;

    parser_.reset();
    state_ = State();
    ui_ = ControllerStatus();
    txPhase_ = TxPhase::Status;
    tickNow_ = false;
    overrideCalibration_ = false;
    pulseUntil_ = 0;
    memset(pressureAccum_, 0, sizeof(pressureAccum_));
    changed();
}

bool Session::rxTimedOut(uint32_t nowMs) const
{
    return state_.phase != LinkPhase::Idle && nowMs - state_.lastFrameMs > RX_TIMEOUT_MS;
}

void Session::onBytes(const uint8_t *data, size_t len, uint32_t nowMs)
{
    now_ = nowMs;
    uint32_t errs = parser_.errors;
    parser_.push(data, len);
    if (parser_.errors != errs)
    {
        state_.parseErrors = parser_.errors;
        changed();
    }
}

void Session::tick(uint32_t nowMs)
{
    now_ = nowMs;

    if (inflight_ && (int32_t)(now_ - inflight_->deadline) >= 0)
    {
        if (inflight_->attempts < REQUEST_ATTEMPTS)
        {
            inflight_->attempts++;
            inflight_->deadline = now_ + REPLY_TIMEOUT_MS;
            send(inflight_->packet);
        }
        else
        {
            finishInflight(nullptr);
        }
    }
    if (!inflight_)
        startNext();

    if (pulseUntil_ && (int32_t)(now_ - pulseUntil_) >= 0)
    {
        pulseUntil_ = 0;
        if (ui_.modeParam == pulseSub_)
        {
            ui_.modeParam = 255;
            changed();
        }
    }

    if (state_.phase == LinkPhase::Sync || state_.phase == LinkPhase::Running)
    {
        if (tickNow_ || now_ - lastTick_ >= TICK_PERIOD_MS)
        {
            tickNow_ = false;
            lastTick_ = now_;
            keepAlive();
        }
    }
}

// ---------------------------------------------------------------- keep-alive

static bool isCalibrationMode(uint8_t m) { return m >= mode::CAL_LIMITS && m <= mode::CAL_PRESSURE_MANUAL; }

void Session::keepAlive()
{
    const EcuStatus &ecu = state_.status;
    if (state_.phase == LinkPhase::Sync)
    {
        if (ui_.status != UI_STATUS_CONNECTED || !state_.statusValid)
            return;
        if (!overrideCalibration_ && isCalibrationMode(ecu.controlMode))
        {
            // Hands off: the ECU is calibrating. Send all-0xFF until the user takes control.
            ui_.controlMode = mode::CAL_BUSY;
            ui_.modeParam = 0;
            ui_.commandSeq = 0;
            if (!state_.calibrationInProgress)
            {
                state_.calibrationInProgress = true;
                changed();
            }
            sendStatus();
            return;
        }
        // Echo the ECU's current mode so taking control changes nothing.
        ui_.controlMode = ecu.controlMode;
        ui_.modeParam = ecu.modeParam;
        ui_.commandSeq = ecu.ecuSeq;
        sendStatus();
        if (state_.haveControl)
        {
            state_.phase = LinkPhase::Running;
            state_.calibrationInProgress = false;
            txPhase_ = TxPhase::Status;
            changed();
            if (!state_.syncDone)
                syncAll();
        }
        return;
    }

    if (txPhase_ == TxPhase::Status)
    {
        if (overrideCalibration_)
        {
            overrideCalibration_ = false;
            ui_.controlMode = mode::VALVES;
            ui_.modeParam = 0;
        }
        sendStatus();
        txPhase_ = TxPhase::Control;
    }
    else
    {
        uint8_t m = ui_.controlMode;
        if (m == mode::VALVES || m == mode::DEMO || m == mode::CAL_HEIGHT_MANUAL ||
            m == mode::CAL_PRESSURE_MANUAL)
            sendManual();
        txPhase_ = TxPhase::Status;
    }
}

// ---------------------------------------------------------------- sending

void Session::send(const Packet &p)
{
    if (!writer_)
        return;
    for (size_t i = 0; i < p.len; i += BLE_CHUNK_SIZE)
    {
        size_t n = p.len - i < BLE_CHUNK_SIZE ? p.len - i : BLE_CHUNK_SIZE;
        writer_(&p.bytes[i], n);
    }
}

void Session::sendStatus()
{
    ui_.compressorDisabled = state_.compressorDisabled;
    ui_.compressorForceOn = state_.compressorForceOn;
    send(buildControllerStatus(ui_));
}

void Session::sendManual()
{
    uint8_t springs[4];
    for (int c = 0; c < 4; c++)
        springs[c] = (state_.springs >> c) & 1;
    send(buildManualControl(springs, state_.direction));
}

// ---------------------------------------------------------------- driving

bool Session::recallPreset(uint8_t preset)
{
    if (state_.phase != LinkPhase::Running || preset > 4)
        return false;
    ui_.controlMode = state_.pressureMode() ? mode::PRESSURE_PRESET : mode::HEIGHT_PRESET;
    ui_.modeParam = preset;
    ui_.commandSeq++;
    sendStatus();
    changed();
    return true;
}

static bool isManualCal(uint8_t m) { return m == mode::CAL_HEIGHT_MANUAL || m == mode::CAL_PRESSURE_MANUAL; }

bool Session::manual(uint8_t cornerMask, uint8_t dir)
{
    if (state_.phase != LinkPhase::Running || cornerMask == 0 || dir == direction::NONE)
        return false;
    uint8_t cur = state_.direction;
    if (!(cur == direction::NONE || cur == dir || direction::isUp(cur) == direction::isUp(dir)))
        return false;

    state_.springs |= cornerMask & CORNER_MASK_ALL;
    if (dir > state_.direction)
        state_.direction = dir;
    bool sendStatusNow = false;
    if (!isManualCal(ui_.controlMode) && ui_.controlMode != mode::VALVES)
    {
        ui_.controlMode = mode::VALVES;
        ui_.commandSeq++;
        sendStatusNow = true;
    }
    if (!isManualCal(ui_.controlMode))
        ui_.modeParam = 1;
    if (sendStatusNow)
        sendStatus(); // send now, already carrying modeParam = 1
    sendManual();
    changed();
    return true;
}

void Session::manualRelease(uint8_t cornerMask)
{
    if (state_.phase == LinkPhase::Idle)
        return;
    uint8_t before = state_.springs;
    state_.springs &= ~cornerMask;
    if (!isManualCal(ui_.controlMode))
        ui_.controlMode = mode::VALVES;
    if (state_.springs == 0)
    {
        if (!isManualCal(ui_.controlMode))
            ui_.modeParam = 0;
        state_.direction = direction::NONE;
    }
    // Only talk to the ECU if something was actually open (avoids grabbing manual mode on every
    // stray release event).
    if (before != 0 && state_.phase == LinkPhase::Running)
        sendManual();
    changed();
}

void Session::setCompressorDisabled(bool disabled)
{
    state_.compressorDisabled = disabled ? 1 : 0;
    if (state_.phase == LinkPhase::Running)
        sendStatus();
    changed();
}

void Session::setCompressorForceOn(uint8_t value)
{
    state_.compressorForceOn = value > 2 ? 0 : value;
    if (state_.phase == LinkPhase::Running)
        sendStatus();
    changed();
}

void Session::takeControlFromCalibration()
{
    overrideCalibration_ = true;
    changed();
}

void Session::calStart(uint8_t controlMode)
{
    ui_.controlMode = controlMode;
    ui_.modeParam = 1;
    pulseUntil_ = 0;
    if (state_.phase == LinkPhase::Running)
        sendStatus();
    changed();
}

void Session::calStop()
{
    bool valvesOpen = state_.springs != 0;
    state_.springs = 0;
    state_.direction = direction::NONE;
    ui_.controlMode = mode::VALVES;
    ui_.modeParam = 0;
    pulseUntil_ = 0;
    if (state_.phase == LinkPhase::Running)
    {
        if (valvesOpen)
            sendManual();
        sendStatus();
    }
    changed();
}

void Session::calPulse(uint8_t sub)
{
    ui_.modeParam = sub;
    pulseSub_ = sub;
    pulseUntil_ = now_ + CAL_PULSE_MS;
    if (pulseUntil_ == 0)
        pulseUntil_ = 1;
    changed();
}

// ---------------------------------------------------------------- RX

void Session::filterPressure(int i, uint16_t raw)
{
    // First-order low-pass, tau = RefreshRate * 4 (0 -> 4)
    uint32_t tau = state_.display.valid ? (uint32_t)state_.display.refreshRate * 4 : 0;
    if (tau == 0)
        tau = 4;
    if (pressureAccum_[i] == 0 && state_.pressureFiltered[i] == 0)
        pressureAccum_[i] = (uint32_t)raw << 14;
    uint32_t a = pressureAccum_[i];
    a = a - a / tau + (((uint32_t)raw << 14) / tau);
    pressureAccum_[i] = a;
    state_.pressureFiltered[i] = (uint16_t)(a >> 14);
}

void Session::handleFrame(const Frame &f)
{
    state_.lastFrameMs = now_;
    state_.framesRx++;
    if (onFrame)
        onFrame(f);

    if (inflight_ && inflight_->match && inflight_->match(f))
        finishInflight(&f);

    switch (f.pgn)
    {
    case pgn::ECU_STATUS:
        state_.status = decodeEcuStatus(f);
        state_.statusValid = true;
        state_.haveControl = state_.status.controlSource == SOURCE_PHONE;
        if (ui_.status == UI_STATUS_NOT_CONNECTED)
            ui_.status = UI_STATUS_CONNECTED;
        break;
    case pgn::SPRING_PRESSURE:
        decodeQuad(f, state_.pressure);
        for (int i = 0; i < 4; i++)
            filterPressure(i, state_.pressure[i]);
        state_.pressureValid = true;
        break;
    case pgn::SPRING_HEIGHT:
        decodeQuad(f, state_.height);
        state_.heightValid = true;
        break;
    case pgn::ANALOG_STATUS:
        state_.analog = decodeAnalogStatus(f);
        state_.analogValid = true;
        break;
    case pgn::IO_STATUS:
        state_.io = decodeIoStatus(f);
        state_.ioValid = true;
        tickNow_ = true; // also tick right after every IO status
        break;
    case pgn::TARGET_HEIGHT:
        decodeQuad(f, state_.targetHeight);
        state_.targetHeightValid = true;
        break;
    case pgn::TARGET_PRESSURE:
        decodeQuad(f, state_.targetPressure);
        state_.targetPressureValid = true;
        break;
    case pgn::ACCEL:
        state_.accel = decodeAccel(f);
        state_.accelValid = true;
        break;
    case pgn::SPRING_HEIGHT_AD:
        decodeQuad(f, state_.heightAd);
        state_.heightAdValid = true;
        break;
    case pgn::ECU_FAULT:
        state_.faults = decodeFaults(f);
        state_.faultsValid = true;
        break;
    default:
        break;
    }
    changed();
}

// ---------------------------------------------------------------- request queue

void Session::enqueue(Job job)
{
    if (ending_)
        return;
    jobs_.push_back(std::move(job));
    if (!inflight_)
        startNext();
}

void Session::startNext()
{
    if (inflight_ || jobs_.empty())
        return;
    if (state_.phase == LinkPhase::Idle)
        return;
    inflight_.reset(new Job(std::move(jobs_.front())));
    jobs_.pop_front();
    inflight_->attempts = 1;
    inflight_->deadline = now_ + REPLY_TIMEOUT_MS;
    send(inflight_->packet);
}

void Session::finishInflight(const Frame *reply)
{
    std::unique_ptr<Job> job(std::move(inflight_));
    if (!reply)
    {
        state_.requestFailures++;
        changed();
    }
    if (job->done)
        job->done(reply);
    startNext();
}

std::shared_ptr<Session::Group> Session::group(Done done)
{
    auto g = std::make_shared<Group>();
    g->done = std::move(done);
    return g;
}

void Session::seal(const std::shared_ptr<Group> &g)
{
    g->sealed = true;
    if (g->remaining == 0)
    {
        auto d = std::move(g->done);
        g->done = nullptr;
        if (d)
            d(!g->failed);
    }
}

void Session::jobFinished(const std::shared_ptr<Group> &g, bool ok)
{
    if (!g)
        return;
    g->remaining--;
    if (!ok && !g->failed)
    {
        g->failed = true;
        // Drop the rest of this group's queued work.
        for (auto it = jobs_.begin(); it != jobs_.end();)
        {
            if (it->group == g)
            {
                it = jobs_.erase(it);
                g->remaining--;
            }
            else
            {
                ++it;
            }
        }
    }
    if (g->sealed && g->remaining == 0)
    {
        auto d = std::move(g->done);
        g->done = nullptr;
        if (d)
            d(!g->failed);
    }
}

void Session::enqueueRecordRead(uint8_t record, uint8_t variable, std::shared_ptr<Group> g, std::function<void(uint32_t)> store)
{
    Job j;
    j.packet = buildGetRecord(record, variable);
    j.match = [record, variable](const Frame &f) {
        if (f.pgn != pgn::EE_MEMORY_REPLY)
            return false;
        RecordReply r = decodeRecordReply(f);
        return r.recordId == record && r.variableId == variable && r.action == action::READ_OK;
    };
    j.group = g;
    if (g)
        g->remaining++;
    j.done = [this, g, store](const Frame *f) {
        if (f && store)
            store(decodeRecordReply(*f).value);
        jobFinished(g, f != nullptr);
    };
    enqueue(std::move(j));
}

void Session::enqueueRecordWrite(uint8_t record, uint8_t variable, uint32_t value, std::shared_ptr<Group> g)
{
    Job j;
    j.packet = buildWriteRecord(record, variable, value, true);
    j.match = [record, variable](const Frame &f) {
        if (f.pgn != pgn::EE_MEMORY_REPLY)
            return false;
        RecordReply r = decodeRecordReply(f);
        return r.recordId == record && r.variableId == variable && r.action == action::WRITE_OK;
    };
    j.group = g;
    if (g)
        g->remaining++;
    j.done = [this, g](const Frame *f) { jobFinished(g, f != nullptr); };
    enqueue(std::move(j));
}

void Session::enqueueSectorRead(uint8_t record, std::shared_ptr<Group> g, std::function<void(const SectorReply &)> store)
{
    Job j;
    j.packet = buildGetSector(record);
    j.match = [record](const Frame &f) {
        if (f.pgn != pgn::EE_SECTOR_REPLY)
            return false;
        SectorReply r = decodeSectorReply(f);
        return r.recordId == record && r.action == action::READ_OK;
    };
    j.group = g;
    if (g)
        g->remaining++;
    j.done = [this, g, store](const Frame *f) {
        if (f && store)
            store(decodeSectorReply(*f));
        jobFinished(g, f != nullptr);
    };
    enqueue(std::move(j));
}

void Session::enqueueVariableRead(uint8_t variable, std::shared_ptr<Group> g, std::function<void(uint32_t)> store)
{
    Job j;
    j.packet = buildGetVariable(variable);
    j.match = [variable](const Frame &f) {
        if (f.pgn != pgn::VARIABLE_REPLY)
            return false;
        VariableReply r = decodeVariableReply(f);
        return r.variableId == variable && r.action == action::READ_OK;
    };
    j.group = g;
    if (g)
        g->remaining++;
    j.done = [this, g, store](const Frame *f) {
        if (f && store)
            store(decodeVariableReply(*f).value);
        jobFinished(g, f != nullptr);
    };
    enqueue(std::move(j));
}

// ---------------------------------------------------------------- single requests

void Session::getRecord(uint8_t record, uint8_t variable, ValueDone done)
{
    auto value = std::make_shared<uint32_t>(0);
    auto g = group([done, value](bool ok) {
        if (done)
            done(ok, *value);
    });
    enqueueRecordRead(record, variable, g, [value](uint32_t v) { *value = v; });
    seal(g);
}

void Session::writeRecord(uint8_t record, uint8_t variable, uint32_t value, Done done)
{
    auto g = group(std::move(done));
    enqueueRecordWrite(record, variable, value, g);
    seal(g);
}

void Session::commitFlash(Done done)
{
    Job j;
    j.packet = buildCommitFlash();
    j.match = [](const Frame &f) { return f.pgn == pgn::EE_MEMORY_REPLY && f.data[0] == action::COMMIT_OK; };
    j.done = [done](const Frame *f) {
        if (done)
            done(f != nullptr);
    };
    enqueue(std::move(j));
}

void Session::getVariable(uint8_t variable, ValueDone done)
{
    auto value = std::make_shared<uint32_t>(0);
    auto g = group([done, value](bool ok) {
        if (done)
            done(ok, *value);
    });
    enqueueVariableRead(variable, g, [value](uint32_t v) { *value = v; });
    seal(g);
}

void Session::setVariable(uint8_t variable, uint8_t value, Done done)
{
    Job j;
    j.packet = buildSetVariable(variable, value);
    j.match = [variable, value](const Frame &f) {
        if (f.pgn != pgn::VARIABLE_REPLY)
            return false;
        VariableReply r = decodeVariableReply(f);
        return r.variableId == variable && r.value == value && r.action == action::WRITE_OK;
    };
    j.done = [done](const Frame *f) {
        if (done)
            done(f != nullptr);
    };
    enqueue(std::move(j));
}

void Session::getSector(uint8_t record, SectorDone done)
{
    auto reply = std::make_shared<SectorReply>();
    auto g = group([done, reply](bool ok) {
        if (done)
            done(ok, *reply);
    });
    enqueueSectorRead(record, g, [reply](const SectorReply &r) { *reply = r; });
    seal(g);
}

// ---------------------------------------------------------------- composite operations

void Session::syncAll()
{
    state_.syncDone = true; // don't start a second sync while this one runs

    // Settings: display sector + sensor inverted flags
    auto display = group([this](bool) { changed(); });
    enqueueSectorRead(record::DISPLAY_SETTINGS, display, [this](const SectorReply &r) {
        DisplaySettings &d = state_.display;
        d.rotation = (uint8_t)r.values[6];
        d.units = (uint8_t)r.values[7];
        d.allUp = (uint8_t)r.values[8];
        d.allDown = (uint8_t)r.values[9];
        d.refreshRate = (uint8_t)r.values[10];
        d.presetMode = (uint8_t)r.values[12];
        d.valid = true;
        state_.settings[SET_DISPLAY_UNITS] = d.units;
        state_.settings[SET_ALL_UP_BUTTON] = d.allUp;
        state_.settings[SET_ALL_DOWN_BUTTON] = d.allDown;
        state_.settings[SET_PRESET_MODE] = d.presetMode;
    });
    for (uint8_t i = 0; i < 4; i++)
        enqueueRecordRead(1, (uint8_t)(14 + i), display, [this, i](uint32_t v) {
            state_.sensorInverted[i] = (uint8_t)v;
            if (i == 3)
                state_.sensorInvertedValid = true;
        });
    seal(display);

    syncPresets();

    // Version check
    auto versions = group([this](bool ok) {
        state_.versionsValid = ok;
        changed();
    });
    enqueueVariableRead(variable::ECU_API_VERSION, versions, [this](uint32_t v) {
        formatVersion(v, state_.ecuApiVersion, sizeof(state_.ecuApiVersion));
        if (((v >> 24) & 0xFF) != 1 || ((v >> 16) & 0xFF) != 3)
            state_.versionMismatch = true;
    });
    enqueueVariableRead(variable::ECU_FIRMWARE_VERSION, versions,
                        [this](uint32_t v) { formatVersion(v, state_.ecuVersion, sizeof(state_.ecuVersion)); });
    enqueueVariableRead(variable::DISPLAY_API_VERSION, versions, [this](uint32_t v) {
        formatVersion(v, state_.displayApiVersion, sizeof(state_.displayApiVersion));
        if ((v >> 8) & 0xFFFFFF)
            state_.versionMismatch = true; // flag any non-zero display API
    });
    enqueueVariableRead(variable::DISPLAY_FIRMWARE_VERSION, versions,
                        [this](uint32_t v) { formatVersion(v, state_.displayVersion, sizeof(state_.displayVersion)); });
    seal(versions);

    syncCalibration();

    // MAC suffix and serial number
    auto identity = group([this](bool) {
        // strip spaces
        auto squeeze = [](char *s) {
            char *w = s;
            for (char *r = s; *r; r++)
                if (*r != ' ')
                    *w++ = *r;
            *w = 0;
        };
        squeeze(state_.serial);
        squeeze(state_.macSuffix);
        state_.identityValid = true;
        changed();
    });
    memset(state_.serial, ' ', 12);
    state_.serial[12] = 0;
    memset(state_.macSuffix, ' ', 4);
    state_.macSuffix[4] = 0;
    auto printable = [](uint32_t v) -> char {
        char c = (char)(v & 0xFF);
        return (c >= 32 && c <= 126) ? c : ' ';
    };
    for (uint8_t i = 0; i < 12; i++)
        enqueueRecordRead(record::IDENTITY, (uint8_t)(1 + i), identity,
                          [this, i, printable](uint32_t v) { state_.serial[i] = printable(v); });
    for (uint8_t i = 0; i < 4; i++)
        enqueueRecordRead(record::IDENTITY, (uint8_t)(17 + i), identity,
                          [this, i, printable](uint32_t v) { state_.macSuffix[i] = printable(v); });
    seal(identity);
}

void Session::syncPresets(Done done)
{
    auto g = group([this, done](bool ok) {
        changed();
        if (done)
            done(ok);
    });
    auto store = [](Presets &p) {
        return [&p](const SectorReply &r) {
            for (int preset = 0; preset < 5; preset++)
                for (int c = 0; c < 4; c++)
                    p.v[preset][c] = (uint16_t)r.values[1 + preset * 4 + c];
            p.valid = true;
        };
    };
    enqueueSectorRead(record::HEIGHT_PRESETS, g, store(state_.heightPresets));
    enqueueSectorRead(record::PRESSURE_PRESETS, g, store(state_.pressurePresets));
    seal(g);
}

void Session::syncCalibration(Done done)
{
    auto g = group([this, done](bool ok) {
        state_.calibration.valid = ok;
        if (ok)
            state_.settings[SET_CONTROL_MODE] = (int32_t)state_.calibration.pressureOnly;
        changed();
        if (done)
            done(ok);
    });
    CalibrationFlags &c = state_.calibration;
    enqueueRecordRead(5, 14, g, [&c](uint32_t v) { c.accel = v; });
    enqueueRecordRead(5, 15, g, [&c](uint32_t v) { c.accelMount = v; });
    enqueueRecordRead(9, 1, g, [&c](uint32_t v) { c.pressureOnly = v; });
    enqueueRecordRead(1, 9, g, [&c](uint32_t v) { c.heightLimit = v; });
    enqueueRecordRead(11, 17, g, [&c](uint32_t v) { c.heightAlg = v; });
    enqueueRecordRead(7, 26, g, [&c](uint32_t v) { c.pressureAlg = v; });
    seal(g);
}

void Session::readSettings(const SettingId *ids, size_t count, Done done)
{
    auto g = group([this, done](bool ok) {
        changed();
        if (done)
            done(ok);
    });
    for (size_t i = 0; i < count; i++)
    {
        SettingId id = ids[i];
        const SettingDef &d = settingDef(id);
        enqueueRecordRead(d.record, d.variable, g, [this, id](uint32_t v) { state_.settings[id] = (int32_t)v; });
    }
    seal(g);
}

void Session::writeSetting(SettingId id, int32_t value, Done done)
{
    const SettingDef &d = settingDef(id);
    auto g = group([this, id, value, done](bool ok) {
        if (ok)
        {
            state_.settings[id] = value;
            if (id == SET_CONTROL_MODE)
                state_.calibration.pressureOnly = (uint32_t)value;
        }
        changed();
        if (done)
            done(ok);
    });
    enqueueRecordWrite(d.record, d.variable, (uint32_t)value, g);
    if (d.markerVar)
        enqueueRecordWrite(record::IDENTITY, d.markerVar, 1, g);
    seal(g);
}

void Session::writeDutyCycle(uint8_t presetIndex, Done done)
{
    const DutyPreset &p = dutyPreset(presetIndex);
    auto g = group([this, p, done](bool ok) {
        if (ok)
        {
            state_.settings[SET_DUTY_OFF] = (int32_t)p.off;
            state_.settings[SET_DUTY_ON] = (int32_t)p.on;
        }
        changed();
        if (done)
            done(ok);
    });
    enqueueRecordWrite(3, 3, p.off, g);
    enqueueRecordWrite(3, 4, p.on, g);
    enqueueRecordWrite(record::IDENTITY, 15, 1, g);
    seal(g);
}

void Session::savePreset(uint8_t preset, const uint16_t values[4], bool pressure, Done done)
{
    if (preset > 4)
    {
        if (done)
            done(false);
        return;
    }
    uint8_t rec = pressure ? record::PRESSURE_PRESETS : record::HEIGHT_PRESETS;
    uint16_t v[4] = {values[0], values[1], values[2], values[3]};
    auto g = group([this, done](bool ok) {
        if (!ok)
        {
            if (done)
                done(false);
            return;
        }
        commitFlash([this, done](bool committed) {
            if (!committed)
            {
                if (done)
                    done(false);
                return;
            }
            syncPresets([done](bool) {
                if (done)
                    done(true);
            });
        });
    });
    for (uint8_t c = 0; c < 4; c++)
        enqueueRecordWrite(rec, presetVariableId(preset, c), v[c], g);
    seal(g);
}

void Session::factoryReset(Done done)
{
    static const uint8_t records[] = {1, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 16};
    auto g = group(std::move(done));
    for (uint8_t r : records)
        enqueueRecordWrite(r, 0, 255, g);
    seal(g);
}

} // namespace mlink
