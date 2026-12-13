// Gamepad -> manifold manual control, portable (no Bluepad32 types).
//
// GamepadMapper ports OAS-Man's bp32.cpp (joystickLoop2 / processGamepad) to the 3P's corners.
// ManualArbiter merges every input source (touch screen, each gamepad) into the single manifold
// MANUAL_CONTROL request, because the 3P has one Direction byte for all four corners: the first
// active direction wins and opposite requests wait until it is released.
#pragma once

#include "mlink_session.h"

namespace mlink
{

// Bit values match Bluepad32's (BUTTON_*, DPAD_*, MISC_BUTTON_*), so the glue copies them as is.
namespace pad
{
constexpr uint16_t BUTTON_A = 0x0001;
constexpr uint16_t BUTTON_B = 0x0002;
constexpr uint16_t BUTTON_X = 0x0004;
constexpr uint16_t BUTTON_Y = 0x0008;
constexpr uint16_t BUTTON_L1 = 0x0010;
constexpr uint16_t BUTTON_R1 = 0x0020;
constexpr uint16_t BUTTON_L2 = 0x0040;
constexpr uint16_t BUTTON_R2 = 0x0080;
constexpr uint8_t DPAD_UP = 0x01;
constexpr uint8_t DPAD_DOWN = 0x02;
constexpr uint8_t DPAD_RIGHT = 0x04;
constexpr uint8_t DPAD_LEFT = 0x08;
constexpr uint8_t MISC_SYSTEM = 0x01;
} // namespace pad

struct GamepadState
{
    int16_t lx = 0, ly = 0, rx = 0, ry = 0; // -511..512, stick up is negative Y
    uint16_t buttons = 0;
    uint8_t dpad = 0;
    uint8_t misc = 0;
    int16_t brake = 0, throttle = 0; // 0..1023 (L2 / R2 analog)
};

struct MapperOutput
{
    uint8_t upMask = 0;   // corners the pad asks to raise
    uint8_t downMask = 0; // corners the pad asks to lower
    int8_t preset = -1;   // preset 0-4 to recall (edge-triggered), -1 = none
    bool armToggled = false;
    bool disconnect = false; // system/home button pressed
};

class GamepadMapper
{
public:
    static constexpr int STICK_THRESHOLD = 400; // OAS-Man joystickLoop2
    static constexpr int TRIGGER_THRESHOLD = 512;

    MapperOutput update(const GamepadState &s);
    bool armed() const { return armed_; }
    void reset();

private:
    bool armed_ = true;
    bool armHeld_ = false;
    uint8_t lastPresetKeys_ = 0;
};

class ManualArbiter
{
public:
    static constexpr int MAX_SOURCES = 8;
    static constexpr int SOURCE_TOUCH = 0; // gamepad slot n uses SOURCE_GAMEPAD0 + n
    static constexpr int SOURCE_GAMEPAD0 = 1;
    /** A 3P manifold only gives a short bump of air for UP/DOWN. A set held this long switches to
     *  FULL_UP/FULL_DOWN so the valves stay open while the button is held. */
    static constexpr uint32_t HOLD_FULL_MS = 150;

    explicit ManualArbiter(ManualTarget &session) : s_(session) {}

    /** Replace a source's request. fullSpeed = FULL_UP/FULL_DOWN (touch long press). */
    void set(int source, uint8_t upMask, uint8_t downMask, bool fullSpeed = false);
    void clear(int source);
    void clearAll();
    /** Drive lock: while locked every request is ignored and the valves are closed. */
    void setLocked(bool locked) { locked_ = locked; }
    bool locked() const { return locked_; }
    /** True if a request in `up` direction would currently be refused (other direction active). */
    bool conflicts(bool up) const;
    /** Push the merged request to the session (only the difference is sent). Call it every loop
     *  with the time: a held set turns FULL_* after HOLD_FULL_MS. */
    void apply(uint32_t nowMs);
    /** Same, at the time of the last apply(nowMs). */
    void apply() { apply(now_); }

    uint8_t requestedUp(int source) const { return valid(source) ? up_[source] : 0; }
    uint8_t requestedDown(int source) const { return valid(source) ? down_[source] : 0; }

private:
    static bool valid(int source) { return source >= 0 && source < MAX_SOURCES; }

    ManualTarget &s_;
    uint8_t up_[MAX_SOURCES] = {};
    uint8_t down_[MAX_SOURCES] = {};
    bool full_[MAX_SOURCES] = {};
    bool locked_ = false;
    uint32_t now_ = 0;
    bool holding_ = false; // a set is open; holdUp_/holdStart_ say which way and since when
    bool holdUp_ = false;
    uint32_t holdStart_ = 0;
};

} // namespace mlink
