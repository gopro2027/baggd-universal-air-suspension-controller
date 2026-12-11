// Calibration wizard engine.
// Runs on the BLE task on top of Session; the UI only renders view() and forwards buttons.
//
// Flow (setup questions -> ...):
//   write (9,1) pressureOnly, (3,6) compressor count
//   Accelerometer (mode 10)
//   [Manual pressure (mode 15)]          if pressure calibration is manual
//   Pressure (mode 7)
//   Auto limits (6) | Manual limits (12) if height sensors are fitted
//   Height (8)                           if height sensors are fitted
#pragma once

#include "mlink_session.h"

namespace mlink
{

struct CalibrationAnswers
{
    bool twoCompressors = false;
    bool autoPressure = true;
    bool heightSensors = true;
    bool autoHeight = true; // only used when heightSensors
};

enum class CalStep : uint8_t
{
    None,
    SavingAnswers,
    Accelerometer,
    ManualPressure,
    Pressure,
    AutoLimits,
    ManualLimits,
    Height,
    Done,
};

struct CalibrationView
{
    bool active = false;
    CalStep step = CalStep::None;
    uint8_t stepIndex = 0; // 1-based position among the ECU steps
    uint8_t stepCount = 0;
    char title[40] = "";
    char message[96] = "";
    bool fault = false;          // show Retry / Cancel
    bool canContinue = false;    // manual cal: "Continue" (save this limit)
    bool showJog = false;        // manual cal: show per-corner up/down
    bool showPressures = false;  // manual pressure cal: show live corner pressures
    bool lowPressure = false;    // "tank low, compressor filling"
    bool finished = false;       // Done screen
    bool error = false;          // communication error (e.g. saving the answers failed)
};

const char *calStepName(CalStep s);

class CalibrationWizard
{
public:
    explicit CalibrationWizard(Session &session) : s_(session) {}

    /** Write the questionnaire answers and start the first step. */
    void begin(const CalibrationAnswers &answers, uint32_t nowMs);
    /** Manual cal: save the current upper/lower limit. */
    void continueStep();
    /** Re-send the current step after a fault. */
    void retry(uint32_t nowMs);
    /** Abort: closes valves and returns the ECU to manual control. */
    void cancel();
    /** Dismiss the Done/error screen. */
    void close();
    /** Call after every Session::tick / state change. */
    void tick(uint32_t nowMs);
    /** Link lost: forget everything (the ECU aborts on its own). */
    void reset();

    const CalibrationView &view() const { return view_; }
    bool active() const { return view_.active; }
    uint32_t revision() const { return revision_; }

private:
    void enter(CalStep step, uint32_t nowMs);
    void advance(CalStep next, uint32_t nowMs);
    void finish();
    void fault(const char *title, const char *message);
    void setText(const char *title, const char *message);
    static uint8_t modeFor(CalStep s);

    Session &s_;
    CalibrationAnswers answers_;
    CalibrationView view_;
    CalStep steps_[6] = {};
    uint8_t stepTotal_ = 0;
    uint32_t enteredAt_ = 0;
    uint8_t lastSub_ = 255;
    bool shownLowerPrompt_ = false;
    bool pendingStart_ = false;
    uint32_t gen_ = 0;
    uint32_t revision_ = 0;
};

} // namespace mlink
