// Onboard status LED (STATUS_LED_PIN, -1 = none). Non-blocking: call statusLedLoop() often.
#pragma once

#include <Arduino.h>

enum class LedMode : uint8_t
{
    Off,
    Searching, // 1 blink per second: looking for / connecting to the manifold
    Connected, // solid on: manifold session running
    Pairing,   // 2 quick blinks then a pause, once per second: accepting a new controller
    Reset,     // 10 blinks per second for 10 s: the 5-plug reset just ran
};

void statusLedBegin();
void statusLedSet(LedMode mode);
LedMode statusLedMode();
void statusLedLoop(uint32_t now);
const char *statusLedName(LedMode mode);
