// In-memory fake manifold. Speaks the same wire protocol as the real ECU (frames in, frames
// out) and roughly simulates pressures/heights, presets, settings records and every calibration
// mode. C++ version of packages/baggd-ble/src/transports/simulator.ts, extended with calibration.
//
// Used by the controller_ws2p8_sim firmware build and by the native unit tests.
#pragma once

#include "mlink_protocol.h"

#include <map>

namespace mlink
{

struct SimulatorOptions
{
    bool pressureMode = false;
    bool rejectConnect = false;
    bool silent = false;              // never answer anything (no-reply path)
    bool failCalibration = false;     // every calibration step ends in its fault state
    bool calibrationRunning = false;  // ECU is mid-calibration (mode 6) when the phone connects
    bool uncalibrated = false;        // calibration records start at 0
};

class Simulator
{
public:
    using Emit = std::function<void(const uint8_t *data, size_t len)>;

    Simulator(Emit toPhone, SimulatorOptions options = SimulatorOptions());

    /** Bytes written by the phone (any chunking). */
    void receive(const uint8_t *data, size_t len, uint32_t nowMs);
    /** Advance physics/broadcasts. Call every ~10-50 ms. */
    void tick(uint32_t nowMs);

    SimulatorOptions options;

    // Inspection (tests)
    uint8_t controller() const { return controller_; }
    uint8_t controlMode() const { return controlMode_; }
    uint8_t modeStep() const { return modeStep_; }
    uint32_t record(uint8_t r, uint8_t v) const;
    const uint8_t *springs() const { return springs_; }
    uint8_t direction() const { return direction_; }
    uint16_t pressure(int c) const { return (uint16_t)pressure_[c]; }
    uint16_t height(int c) const { return (uint16_t)height_[c]; }
    uint8_t lastStatus[5] = {};       // last CONTROLLER_STATUS payload
    uint32_t statusFrames = 0, manualFrames = 0, writes = 0, commits = 0;

private:
    void handle(const Frame &f);
    void emit(uint16_t pgn, const uint8_t *data, uint8_t len);
    void setRecord(uint8_t r, uint8_t v, uint32_t value) { records_[(r << 8) | v] = value; }
    void startCalibration(uint8_t mode);
    void stepCalibration();
    void endCalibration(bool success);

    Emit toPhone_;
    FrameParser rx_;
    std::map<uint16_t, uint32_t> records_;
    uint32_t now_ = 0;

    uint8_t controller_ = 0;
    uint8_t controlMode_ = 0;
    uint8_t modeParam_ = 0;
    uint8_t modeStep_ = 0;
    uint8_t sequence_ = 0;
    bool pressureMode_ = false;
    bool compressorForced_ = false;
    bool compressorDisabled_ = false;

    uint8_t springs_[4] = {};
    uint8_t direction_ = 0;
    uint32_t lastManualAt_ = 0;

    float pressure_[4] = {600, 600, 700, 700};
    float height_[4] = {480, 480, 470, 470};
    float tank_ = 1450;
    bool hasTarget_ = false;
    float target_[4] = {};

    uint8_t calMode_ = 0; // 0 = not calibrating
    uint32_t calNextAt_ = 0;
    bool calWaitingForPulse_ = false;

    uint32_t lastPhysics_ = 0, lastBroadcast_ = 0, lastFaults_ = 0;
};

} // namespace mlink
