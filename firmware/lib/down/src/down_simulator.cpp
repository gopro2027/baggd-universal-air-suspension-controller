#include "down_simulator.h"

#include <initializer_list>
#include <string.h>

namespace down
{

namespace
{
constexpr uint32_t TELEMETRY_MS = 150;
constexpr uint32_t JOG_HOLD_MS = 350; // a jog stays active this long after its last repeat
constexpr float JOG_RATE = 12.0f;     // psi per second
constexpr float PRESET_RATE = 15.0f;

Frame makeFrame(std::initializer_list<uint8_t> body)
{
    Frame f;
    for (uint8_t v : body)
        f.b[f.len++] = v;
    f.b[f.len] = checksum(f.b, f.len);
    f.len++;
    return f;
}

uint8_t clampPsi(float v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f); }
} // namespace

Simulator::Simulator(Emit toController, SimulatorOptions o) : options(o), out_(std::move(toController))
{
    awake_ = !o.needsWake;
}

void Simulator::emit(const Frame &f)
{
    if (!options.silent && out_)
        out_(f.b, f.len);
}

void Simulator::receive(const uint8_t *data, size_t len, uint32_t nowMs)
{
    now_ = nowMs;
    rx_.push(data, len);
    Frame f;
    while (rx_.next(f))
    {
        received.push_back(f);
        awake_ = true;
        handle(f);
    }
}

void Simulator::handle(const Frame &f)
{
    switch (f.header())
    {
    case header::COMMAND:
    {
        uint8_t a = f.b[1], b = f.b[2];
        if (a == 0x18 && b >= 1 && b <= 5)
        {
            activeGear_ = b;
            targeting_ = true;
            for (int i = 0; i < 4; i++)
                target_[i] = gears_[b - 1][i];
        }
        else if (a == b && a >= 0xD1 && a <= 0xD5)
        {
            uint8_t n = (uint8_t)(a - 0xD0);
            emit(makeFrame({header::SLOT, n, gears_[n - 1][0], gears_[n - 1][1], gears_[n - 1][2], gears_[n - 1][3]}));
        }
        else if (a == 0xD6 && b == 0xD6)
            emit(makeFrame({header::SLOT, PIN_SLOT, pinHi, pinLo, 0, 0}));
        else if (a == 0x5D && b == 0x5D)
            emit(makeFrame({header::SETTINGS, settings_[0], settings_[1], settings_[2], settings_[3]}));
        else if (a == 0x13 && b == 0x13)
        {
            loweredFlat = true;
            activeGear_ = 0;
            targeting_ = true;
            for (int i = 0; i < 4; i++)
                target_[i] = 5;
        }
        else if (a == b && a >= 0x06 && a <= 0x11)
        {
            // jog: even = up, odd = down. Targets in lf lr rr rf order.
            bool up = (a & 1) == 0;
            uint8_t base = (uint8_t)(a & ~1);
            int8_t d = up ? 1 : -1;
            static const struct { uint8_t code; uint8_t mask; } map[] = {
                {0x0A, 1 << 0}, {0x10, 1 << 1}, {0x0E, 1 << 2}, {0x08, 1 << 3}, {0x06, (1 << 0) | (1 << 3)}, {0x0C, (1 << 1) | (1 << 2)},
            };
            for (auto &m : map)
                if (m.code == base)
                    for (int i = 0; i < 4; i++)
                        if (m.mask & (1 << i))
                            jogDir_[i] = d;
            lastJogAt_ = now_;
            activeGear_ = 0;
            targeting_ = false;
        }
        break;
    }
    case header::SLOT:
        if (f.b[1] == PIN_SLOT)
        {
            pinHi = f.b[2];
            pinLo = f.b[3];
        }
        else if (f.b[1] >= 1 && f.b[1] <= 5)
            memcpy(gears_[f.b[1] - 1], &f.b[2], 4);
        break;
    case header::SETTINGS_WRITE:
        memcpy(settings_, &f.b[1], 4);
        break;
    default:
        break;
    }
}

void Simulator::tick(uint32_t nowMs)
{
    now_ = nowMs;
    float dt = lastPhysics_ ? (nowMs - lastPhysics_) / 1000.0f : 0;
    lastPhysics_ = nowMs;

    if (nowMs - lastJogAt_ > JOG_HOLD_MS)
        memset(jogDir_, 0, sizeof(jogDir_));
    for (int i = 0; i < 4; i++)
    {
        if (jogDir_[i] > 0 && tank_ > psi_[i])
            psi_[i] += JOG_RATE * dt, tank_ -= 0.3f * JOG_RATE * dt;
        else if (jogDir_[i] < 0)
            psi_[i] -= JOG_RATE * dt;
        else if (targeting_)
        {
            float diff = target_[i] - psi_[i];
            float step = PRESET_RATE * dt;
            psi_[i] += diff > step ? step : diff < -step ? -step : diff;
        }
        if (psi_[i] < 0)
            psi_[i] = 0;
    }
    if (tank_ < 150)
        tank_ += 2.0f * dt; // compressor

    if (awake_ && nowMs - lastTelemetry_ >= TELEMETRY_MS)
    {
        lastTelemetry_ = nowMs;
        emit(makeFrame({header::TELEMETRY, activeGear_, clampPsi(tank_), clampPsi(psi_[0]), clampPsi(psi_[1]),
                        clampPsi(psi_[2]), clampPsi(psi_[3])}));
    }
}

} // namespace down
