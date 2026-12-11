// In-memory fake DOWN module: frames in, frames out, with rough pressure physics. Used by the
// *_down_sim firmware builds, the DOWN UI preview and the native tests.
#pragma once

#include "down_protocol.h"

#include <functional>
#include <vector>

namespace down
{

struct SimulatorOptions
{
    bool silent = false;       // never sends anything
    bool needsWake = false;    // telemetry starts only after the first frame from the controller
};

class Simulator
{
public:
    using Emit = std::function<void(const uint8_t *data, size_t len)>;

    explicit Simulator(Emit toController, SimulatorOptions options = SimulatorOptions());

    /** Bytes written by the controller (one or more whole frames). */
    void receive(const uint8_t *data, size_t len, uint32_t nowMs);
    void tick(uint32_t nowMs);

    SimulatorOptions options;

    // Inspection (tests)
    std::vector<Frame> received; // every frame the controller sent
    float pressure(int i) const { return psi_[i]; } // lf lr rr rf
    uint8_t gear(uint8_t n, int i) const { return gears_[n - 1][i]; }
    const uint8_t *settings() const { return settings_; }
    uint8_t pinHi = 0, pinLo = 0;
    bool loweredFlat = false;

private:
    void handle(const Frame &f);
    void emit(const Frame &f);

    Emit out_;
    FrameParser rx_;
    uint32_t now_ = 0, lastTelemetry_ = 0, lastPhysics_ = 0, lastJogAt_ = 0;
    bool awake_ = false;
    float psi_[4] = {60, 58, 58, 61}; // lf lr rr rf
    float tank_ = 150;
    uint8_t gears_[5][4] = {{40, 40, 40, 40}, {60, 58, 58, 60}, {80, 78, 78, 80}, {95, 92, 92, 95}, {110, 110, 110, 110}};
    uint8_t settings_[4] = {0x04, 0x00, 0x00, 0x04}; // ignition on, gear 2; all gears on; drop off
    uint8_t activeGear_ = 0;
    int8_t jogDir_[4] = {};
    bool targeting_ = false;
    float target_[4] = {};
};

} // namespace down
