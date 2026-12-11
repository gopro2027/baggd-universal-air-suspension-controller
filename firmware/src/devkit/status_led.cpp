#include "status_led.h"

#ifndef STATUS_LED_PIN
#define STATUS_LED_PIN 2
#endif

namespace
{
// Each pattern alternates on/off durations (ms), starting with "on", and repeats.
const uint16_t SEARCHING[] = {500, 500};        // 1 blink per second
const uint16_t PAIRING[] = {100, 100, 100, 700}; // 2 quick blinks, pause: 1 s per cycle
const uint16_t RESET[] = {50, 50};               // 10 blinks per second

struct Pattern
{
    const uint16_t *steps; // nullptr = steady (on when Connected, else off)
    uint8_t count;
};

LedMode mode_ = LedMode::Off;
Pattern pat_ = {nullptr, 0};
uint8_t step_ = 0;
uint32_t stepStart_ = 0;

Pattern patternFor(LedMode m)
{
    switch (m)
    {
    case LedMode::Searching: return {SEARCHING, 2};
    case LedMode::Pairing: return {PAIRING, 4};
    case LedMode::Reset: return {RESET, 2};
    default: return {nullptr, 0};
    }
}

void write(bool on)
{
#if STATUS_LED_PIN >= 0
    digitalWrite(STATUS_LED_PIN, on ? HIGH : LOW);
#else
    (void)on;
#endif
}
} // namespace

void statusLedBegin()
{
#if STATUS_LED_PIN >= 0
    pinMode(STATUS_LED_PIN, OUTPUT);
#endif
    write(false);
}

void statusLedSet(LedMode mode)
{
    if (mode == mode_)
        return;
    mode_ = mode;
    pat_ = patternFor(mode);
    step_ = 0;
    stepStart_ = millis();
}

LedMode statusLedMode()
{
    return mode_;
}

void statusLedLoop(uint32_t now)
{
    if (!pat_.steps)
    {
        write(mode_ == LedMode::Connected);
        return;
    }
    while (now - stepStart_ >= pat_.steps[step_])
    {
        stepStart_ += pat_.steps[step_];
        if (++step_ >= pat_.count)
            step_ = 0;
    }
    write((step_ & 1) == 0);
}

const char *statusLedName(LedMode mode)
{
    switch (mode)
    {
    case LedMode::Off: return "off";
    case LedMode::Searching: return "1 blink/s (manifold)";
    case LedMode::Connected: return "solid (running)";
    case LedMode::Pairing: return "2 blinks, pause (controller pairing)";
    case LedMode::Reset: return "10 blinks/s (reset)";
    }
    return "?";
}
