#include "down_session.h"

namespace down
{

using namespace mlink;

Session::Session(Writer writer) : writer_(std::move(writer)) {}

void Session::send(const Frame &f)
{
    if (writer_)
        writer_(f.b, f.len);
}

void Session::schedule(uint32_t delayMs, const Frame &f)
{
    queue_.push_back({now_ + delayMs, f});
}

// ---------------------------------------------------------------- lifecycle

void Session::begin(uint32_t nowMs)
{
    end();
    now_ = nowMs;
    begunAt_ = nowMs;
    state_.phase = LinkPhase::Sync;
    state_.haveControl = true; // no authorisation step on this module
    state_.lastFrameMs = nowMs;

    // Read-only start-up: PIN state, settings, then each stored gear.
    send(buildReadPin());
    schedule(500, buildReadSettings());
    for (uint8_t g = 1; g <= GEAR_COUNT; g++)
        schedule(500 + 250 * g, buildReadGear(g));
    changed();
}

void Session::end()
{
    state_ = State();
    extra_ = Extra();
    parser_.reset();
    queue_.clear();
    woke_ = false;
    telemetrySeen_ = false;
    presetSent_ = false;
    if (save_.active && save_.done)
    {
        Done d = save_.done;
        save_ = PendingSave();
        d(false);
    }
    save_ = PendingSave();
    changed();
}

void Session::onBytes(const uint8_t *data, size_t len, uint32_t nowMs)
{
    now_ = nowMs;
    // Feed in pieces so the parser buffer never overflows, draining frames as they complete.
    while (len > 0)
    {
        size_t n = len > 32 ? 32 : len;
        parser_.push(data, n);
        data += n;
        len -= n;
        Frame f;
        while (parser_.next(f))
        {
            state_.framesRx++;
            state_.lastFrameMs = nowMs;
            handle(f);
        }
    }
    if (parser_.errors() != state_.parseErrors)
    {
        state_.parseErrors = parser_.errors();
        changed();
    }
}

void Session::tick(uint32_t nowMs)
{
    now_ = nowMs;
    if (state_.phase == LinkPhase::Idle)
        return;

    for (size_t i = 0; i < queue_.size();)
    {
        if ((int32_t)(nowMs - queue_[i].due) >= 0)
        {
            Frame f = queue_[i].frame;
            queue_.erase(queue_.begin() + i);
            send(f);
        }
        else
            i++;
    }

    if (!telemetrySeen_ && !woke_ && nowMs - begunAt_ >= WAKE_AFTER_MS)
    {
        woke_ = true;
        send(buildReadPin());
    }

    if (state_.springs && nowMs - lastJog_ >= JOG_REPEAT_MS && (!txIdle_ || txIdle_()))
        sendJogs();

    if (save_.active && (int32_t)(nowMs - save_.deadline) >= 0)
    {
        Done d = save_.done;
        save_ = PendingSave();
        state_.requestFailures++;
        changed();
        if (d)
            d(false);
    }
}

bool Session::rxTimedOut(uint32_t nowMs) const
{
    return state_.phase != LinkPhase::Idle && nowMs - state_.lastFrameMs > RX_TIMEOUT_MS;
}

// ---------------------------------------------------------------- receive

void Session::handle(const Frame &f)
{
    switch (f.header())
    {
    case header::TELEMETRY:
    {
        Telemetry t = decodeTelemetry(f);
        state_.pressure[LF] = (uint16_t)(t.lf * 10);
        state_.pressure[RF] = (uint16_t)(t.rf * 10);
        state_.pressure[LR] = (uint16_t)(t.lr * 10);
        state_.pressure[RR] = (uint16_t)(t.rr * 10);
        for (int c = 0; c < 4; c++)
            state_.pressureFiltered[c] = state_.pressure[c];
        state_.pressureValid = true;
        state_.analog.tank = (uint16_t)(t.tank * 10);
        state_.analogValid = true;
        state_.statusValid = true;
        state_.status.pressureState = 1; // pressure-only system
        state_.status.okState = 0;
        if (t.gear)
        {
            state_.status.controlMode = mode::PRESSURE_PRESET;
            state_.status.modeParam = (uint8_t)(t.gear - 1);
        }
        else
        {
            state_.status.controlMode = mode::VALVES;
            state_.status.modeParam = 0;
        }
        if (!telemetrySeen_)
        {
            telemetrySeen_ = true;
            state_.phase = LinkPhase::Running;
            state_.syncDone = true;
        }
        changed();
        break;
    }
    case header::SLOT:
        if (isPinRecord(f))
        {
            PinRecord p = decodePin(f);
            extra_.pinKnown = true;
            extra_.pinSet = p.set;
            changed();
        }
        else if (isGearRecord(f))
        {
            GearRecord g = decodeGear(f);
            uint8_t i = (uint8_t)(g.gear - 1);
            Presets &p = state_.pressurePresets;
            p.v[i][LF] = (uint16_t)(g.lf * 10);
            p.v[i][RF] = (uint16_t)(g.rf * 10);
            p.v[i][LR] = (uint16_t)(g.lr * 10);
            p.v[i][RR] = (uint16_t)(g.rr * 10);
            p.valid = true;
            extra_.presetKnown[i] = true;
            if (save_.active && save_.gear == g.gear)
            {
                bool ok = g.lf == save_.v[0] && g.lr == save_.v[1] && g.rr == save_.v[2] && g.rf == save_.v[3];
                Done d = save_.done;
                save_ = PendingSave();
                if (!ok)
                    state_.requestFailures++;
                if (d)
                    d(ok);
            }
            changed();
        }
        break;
    case header::SETTINGS:
        extra_.settings = decodeSettings(f);
        extra_.settingsValid = true;
        changed();
        break;
    default:
        break; // 02 / 04 echoes, if any
    }
}

// ---------------------------------------------------------------- driving

void Session::sendJogs()
{
    lastJog_ = now_;
    bool up = direction::isUp(state_.direction);
    uint8_t m = state_.springs;
    if ((m & CORNER_MASK_FRONT) == CORNER_MASK_FRONT)
        send(buildJog(Target::Front, up));
    else
    {
        if (m & (1 << LF)) send(buildJog(Target::LF, up));
        if (m & (1 << RF)) send(buildJog(Target::RF, up));
    }
    if ((m & CORNER_MASK_REAR) == CORNER_MASK_REAR)
        send(buildJog(Target::Rear, up));
    else
    {
        if (m & (1 << LR)) send(buildJog(Target::LR, up));
        if (m & (1 << RR)) send(buildJog(Target::RR, up));
    }
}

bool Session::manual(uint8_t cornerMask, uint8_t dir)
{
    if (state_.phase != LinkPhase::Running || cornerMask == 0 || dir == direction::NONE)
        return false;
    uint8_t cur = state_.direction;
    if (!(cur == direction::NONE || cur == dir || direction::isUp(cur) == direction::isUp(dir)))
        return false;
    uint8_t before = state_.springs;
    state_.springs |= cornerMask & CORNER_MASK_ALL;
    if (dir > state_.direction)
        state_.direction = dir;
    if (state_.springs != before || before == 0)
        sendJogs(); // react at once; tick() keeps repeating
    changed();
    return true;
}

void Session::manualRelease(uint8_t cornerMask)
{
    if (state_.phase == LinkPhase::Idle)
        return;
    state_.springs &= ~cornerMask;
    if (state_.springs == 0)
        state_.direction = direction::NONE;
    // Nothing goes on the wire: the module stops when the repeats stop.
    changed();
}

bool Session::recallPreset(uint8_t preset)
{
    if (state_.phase != LinkPhase::Running || preset >= GEAR_COUNT || !extra_.presetKnown[preset])
        return false;
    if (presetSent_ && now_ - lastPreset_ < PRESET_COOLDOWN_MS)
        return false;
    releaseAll();
    presetSent_ = true;
    lastPreset_ = now_;
    uint8_t gear = (uint8_t)(preset + 1);
    send(buildApplyGear(gear));
    schedule(REREAD_DELAY_MS, buildReadGear(gear));
    changed();
    return true;
}

bool Session::lieDown()
{
    if (state_.phase != LinkPhase::Running)
        return false;
    releaseAll();
    send(buildLieDown());
    return true;
}

// ---------------------------------------------------------------- persistent writes

static uint8_t toPsi(uint16_t tenths)
{
    uint32_t v = (tenths + 5u) / 10u;
    return (uint8_t)(v > 255 ? 255 : v);
}

void Session::savePreset(uint8_t preset, const uint16_t values[4], Done done)
{
    if (state_.phase != LinkPhase::Running || preset >= GEAR_COUNT || save_.active)
    {
        if (done)
            done(false);
        return;
    }
    uint8_t gear = (uint8_t)(preset + 1);
    uint8_t lf = toPsi(values[LF]), lr = toPsi(values[LR]), rr = toPsi(values[RR]), rf = toPsi(values[RF]);
    save_.active = true;
    save_.gear = gear;
    save_.v[0] = lf;
    save_.v[1] = lr;
    save_.v[2] = rr;
    save_.v[3] = rf;
    save_.deadline = now_ + SAVE_TIMEOUT_MS;
    save_.done = std::move(done);
    send(buildSaveGear(gear, lf, lr, rr, rf));
    schedule(REREAD_DELAY_MS, buildReadGear(gear));
}

bool Session::writeSettings(const Settings &s)
{
    send(buildSettingsWrite(s.d));
    schedule(REREAD_DELAY_MS, buildReadSettings());
    return true;
}

bool Session::setIgnition(bool enabled, uint8_t gear)
{
    if (state_.phase != LinkPhase::Running || !extra_.settingsValid || gear > GEAR_COUNT)
        return false;
    Settings s = extra_.settings;
    s.setIgnition(enabled, gear);
    return writeSettings(s);
}

bool Session::setGearEnabled(uint8_t gear, bool on)
{
    if (state_.phase != LinkPhase::Running || !extra_.settingsValid || gear < 1 || gear > GEAR_COUNT)
        return false;
    Settings s = extra_.settings;
    s.setGearEnabled(gear, on);
    return writeSettings(s);
}

bool Session::setDropOnIgnitionOff(bool on)
{
    if (state_.phase != LinkPhase::Running || !extra_.settingsValid)
        return false;
    Settings s = extra_.settings;
    s.setDropOnIgnitionOff(on);
    return writeSettings(s);
}

bool Session::setPin(uint16_t pin)
{
    if (state_.phase != LinkPhase::Running || pin > 9999)
        return false;
    send(buildSetPin((uint8_t)(pin / 100), (uint8_t)(pin % 100)));
    schedule(REREAD_DELAY_MS, buildReadPin());
    return true;
}

} // namespace down
