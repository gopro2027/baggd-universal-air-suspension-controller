#include "mlink_gamepad.h"

namespace mlink
{

// ---------------------------------------------------------------- GamepadMapper

void GamepadMapper::reset()
{
    armed_ = true;
    armHeld_ = false;
    lastPresetKeys_ = 0;
}

// One OAS-Man joystick (joystickLoop2). OAS-Man's corners: driver = left (LF/LR), passenger =
// right (RF/RR); "in" solenoid = up, "out" = down.
static void stick(int32_t x, int32_t y, bool right, uint8_t &up, uint8_t &down)
{
    const int t = GamepadMapper::STICK_THRESHOLD;
    const uint8_t LFm = 1 << LF, RFm = 1 << RF, LRm = 1 << LR, RRm = 1 << RR;
    if (!right)
    {
        if (x <= -t) up |= LFm | LRm;     // left: driver side in
        if (x >= t) down |= LFm | LRm;    // right: driver side out
        if (y <= -t) up |= LFm | RFm;     // up: front in
        if (y >= t) down |= LFm | RFm;    // down: front out
    }
    else
    {
        if (x <= -t) down |= RFm | RRm;   // left: passenger side out
        if (x >= t) up |= RFm | RRm;      // right: passenger side in
        if (y <= -t) up |= LRm | RRm;     // up: rear in
        if (y >= t) down |= LRm | RRm;    // down: rear out
    }
}

MapperOutput GamepadMapper::update(const GamepadState &s)
{
    MapperOutput out;

    // processGamepad: the system button disconnects the pad (and re-arms for next time).
    if (s.misc & pad::MISC_SYSTEM)
    {
        out.disconnect = true;
        armed_ = true;
        armHeld_ = false;
        return out;
    }

    // L1 + R1 toggles armed, once per press.
    bool armCombo = (s.buttons & pad::BUTTON_L1) && (s.buttons & pad::BUTTON_R1);
    if (armCombo && !armHeld_)
    {
        armed_ = !armed_;
        out.armToggled = true;
    }
    armHeld_ = armCombo;
    if (!armed_)
    {
        lastPresetKeys_ = 0;
        return out;
    }

    // Presets (new for the 3P): hold R2 and press D-pad down/left/up/right = presets 1-4, Y = 5.
    bool r2 = (s.buttons & pad::BUTTON_R2) || s.throttle > TRIGGER_THRESHOLD;
    uint8_t keys = 0;
    if (r2)
    {
        if (s.dpad & pad::DPAD_DOWN) keys |= 1 << 0;
        if (s.dpad & pad::DPAD_LEFT) keys |= 1 << 1;
        if (s.dpad & pad::DPAD_UP) keys |= 1 << 2;
        if (s.dpad & pad::DPAD_RIGHT) keys |= 1 << 3;
        if (s.buttons & pad::BUTTON_Y) keys |= 1 << 4;
    }
    uint8_t pressed = keys & ~lastPresetKeys_;
    lastPresetKeys_ = keys;
    for (int i = 0; i < 5; i++)
        if (pressed & (1 << i))
        {
            out.preset = (int8_t)i;
            break;
        }

    // Sticks. Holding B makes the left stick drive the right-stick corners (single-stick pads).
    int32_t lx = s.lx, ly = s.ly, rx = s.rx, ry = s.ry;
    if (s.buttons & pad::BUTTON_B)
    {
        rx = lx;
        ry = ly;
        lx = 0;
        ly = 0;
    }
    stick(lx, ly, false, out.upMask, out.downMask);
    stick(rx, ry, true, out.upMask, out.downMask);
    return out;
}

// ---------------------------------------------------------------- ManualArbiter

void ManualArbiter::set(int source, uint8_t upMask, uint8_t downMask, bool fullSpeed)
{
    if (!valid(source))
        return;
    up_[source] = upMask & CORNER_MASK_ALL;
    down_[source] = downMask & CORNER_MASK_ALL;
    full_[source] = fullSpeed;
}

void ManualArbiter::clear(int source)
{
    set(source, 0, 0, false);
}

void ManualArbiter::clearAll()
{
    for (int i = 0; i < MAX_SOURCES; i++)
        clear(i);
}

bool ManualArbiter::conflicts(bool up) const
{
    uint8_t cur = s_.state().direction;
    if (cur == direction::NONE || s_.state().springs == 0)
        return false;
    return direction::isUp(cur) != up;
}

void ManualArbiter::apply(uint32_t nowMs)
{
    now_ = nowMs;
    uint8_t ups = 0, downs = 0;
    bool fullUp = false, fullDown = false;
    if (!locked_)
        for (int i = 0; i < MAX_SOURCES; i++)
        {
            ups |= up_[i];
            downs |= down_[i];
            if (up_[i] && full_[i]) fullUp = true;
            if (down_[i] && full_[i]) fullDown = true;
        }

    const State &st = s_.state();
    uint8_t curMask = st.springs;
    uint8_t curDir = curMask ? st.direction : direction::NONE;

    // The direction already running keeps priority while anyone still asks for it.
    bool wantUp;
    if (curDir != direction::NONE && direction::isUp(curDir) && ups)
        wantUp = true;
    else if (curDir != direction::NONE && !direction::isUp(curDir) && downs)
        wantUp = false;
    else
        wantUp = ups != 0; // nothing running: raising wins a simultaneous tie
    uint8_t mask = wantUp ? ups : downs;
    if (mask == 0)
        holding_ = false;
    else
    {
        if (!holding_ || holdUp_ != wantUp)
        {
            holding_ = true;
            holdUp_ = wantUp;
            holdStart_ = nowMs;
        }
        if (nowMs - holdStart_ >= HOLD_FULL_MS)
            (wantUp ? fullUp : fullDown) = true;
    }
    uint8_t dir = mask == 0 ? direction::NONE
                  : wantUp ? (fullUp ? direction::FULL_UP : direction::UP)
                           : (fullDown ? direction::FULL_DOWN : direction::DOWN);

    if (mask == 0)
    {
        if (curMask)
            s_.manualRelease(curMask);
        return;
    }
    if (curMask && direction::isUp(curDir) != wantUp)
    {
        // Direction flips: close everything first, then open the new set.
        s_.manualRelease(curMask);
        curMask = 0;
    }
    uint8_t closeMask = curMask & ~mask;
    if (closeMask)
        s_.manualRelease(closeMask);
    uint8_t openMask = mask & ~curMask;
    // Session::manual only ever raises the speed (UP -> FULL_UP).
    if (openMask || dir > s_.state().direction)
        s_.manual(openMask ? openMask : mask, dir);
}

} // namespace mlink
