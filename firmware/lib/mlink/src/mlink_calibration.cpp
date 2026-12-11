#include "mlink_calibration.h"

#include <stdio.h>
#include <string.h>

namespace mlink
{

// The ECU may still be reporting the previous run of a mode for a moment after we (re)start it,
// so terminal sub-states (success/fault) are ignored for this long after entering a step.
static constexpr uint32_t SETTLE_MS = 700;

const char *calStepName(CalStep s)
{
    switch (s)
    {
    case CalStep::SavingAnswers: return "Saving";
    case CalStep::Accelerometer: return "Accelerometer";
    case CalStep::ManualPressure: return "Pressure limits";
    case CalStep::Pressure: return "Pressure";
    case CalStep::AutoLimits: return "Height sensor limits";
    case CalStep::ManualLimits: return "Height sensor limits";
    case CalStep::Height: return "Height";
    case CalStep::Done: return "Complete";
    default: return "";
    }
}

uint8_t CalibrationWizard::modeFor(CalStep s)
{
    switch (s)
    {
    case CalStep::Accelerometer: return mode::CAL_ACCEL;
    case CalStep::ManualPressure: return mode::CAL_PRESSURE_MANUAL;
    case CalStep::Pressure: return mode::CAL_PRESSURE;
    case CalStep::AutoLimits: return mode::CAL_LIMITS;
    case CalStep::ManualLimits: return mode::CAL_HEIGHT_MANUAL;
    case CalStep::Height: return mode::CAL_HEIGHT;
    default: return 255;
    }
}

void CalibrationWizard::setText(const char *title, const char *message)
{
    if (strcmp(view_.title, title) == 0 && strcmp(view_.message, message) == 0)
        return;
    snprintf(view_.title, sizeof(view_.title), "%s", title);
    snprintf(view_.message, sizeof(view_.message), "%s", message);
    revision_++;
}

void CalibrationWizard::reset()
{
    gen_++;
    pendingStart_ = false;
    view_ = CalibrationView();
    stepTotal_ = 0;
    revision_++;
}

void CalibrationWizard::begin(const CalibrationAnswers &answers, uint32_t nowMs)
{
    answers_ = answers;
    uint32_t gen = ++gen_;
    pendingStart_ = false;
    view_ = CalibrationView();
    view_.active = true;
    view_.step = CalStep::SavingAnswers;

    stepTotal_ = 0;
    steps_[stepTotal_++] = CalStep::Accelerometer;
    if (!answers.autoPressure)
        steps_[stepTotal_++] = CalStep::ManualPressure;
    steps_[stepTotal_++] = CalStep::Pressure;
    if (answers.heightSensors)
    {
        steps_[stepTotal_++] = answers.autoHeight ? CalStep::AutoLimits : CalStep::ManualLimits;
        steps_[stepTotal_++] = CalStep::Height;
    }
    view_.stepCount = stepTotal_;
    setText("Saving", "Saving your answers to the manifold");
    revision_++;

    // Save the answers to the setup questions
    uint32_t pressureOnly = answers.heightSensors ? 0 : 1;
    s_.writeSetting(SET_CONTROL_MODE, (int32_t)pressureOnly, [this, answers, gen](bool ok) {
        if (gen != gen_)
            return; // cancelled meanwhile
        if (!ok)
        {
            view_.error = true;
            setText("Error", "No reply from the manifold");
            revision_++;
            return;
        }
        s_.writeSetting(SET_COMPRESSOR_COUNT, answers.twoCompressors ? 1 : 0, [this, gen](bool ok2) {
            if (gen != gen_)
                return;
            if (!ok2)
            {
                view_.error = true;
                setText("Error", "No reply from the manifold");
                revision_++;
                return;
            }
            // Start on the next tick so enter() gets a fresh timestamp.
            view_.step = CalStep::None;
            pendingStart_ = true;
        });
    });
    (void)nowMs;
}

void CalibrationWizard::enter(CalStep step, uint32_t nowMs)
{
    view_.step = step;
    view_.fault = false;
    view_.error = false;
    view_.canContinue = false;
    view_.showJog = step == CalStep::ManualPressure || step == CalStep::ManualLimits;
    view_.showPressures = step == CalStep::ManualPressure;
    view_.lowPressure = false;
    view_.stepIndex = 0;
    for (uint8_t i = 0; i < stepTotal_; i++)
        if (steps_[i] == step)
            view_.stepIndex = (uint8_t)(i + 1);
    enteredAt_ = nowMs;
    lastSub_ = 255;
    shownLowerPrompt_ = false;
    setText(calStepName(step), "Starting...");
    s_.calStart(modeFor(step));
    revision_++;
}

void CalibrationWizard::advance(CalStep next, uint32_t nowMs)
{
    // Send stop and the next start explicitly instead of relying on the status cadence.
    s_.calStop();
    if (next == CalStep::Done)
        finish();
    else
        enter(next, nowMs);
}

void CalibrationWizard::finish()
{
    view_.step = CalStep::Done;
    view_.finished = true;
    view_.fault = false;
    view_.canContinue = false;
    view_.showJog = false;
    view_.showPressures = false;
    view_.lowPressure = false;
    setText("Complete", "Calibration done, you're good to go");
    revision_++;
    // Re-read the records so the status reflects the manifold.
    s_.syncCalibration();
}

void CalibrationWizard::fault(const char *title, const char *message)
{
    s_.calStop();
    view_.fault = true;
    view_.canContinue = false;
    view_.lowPressure = false;
    setText(title, message);
    revision_++;
}

void CalibrationWizard::continueStep()
{
    // Decide from the ECU state, not view_.canContinue: the UI may be a frame behind, and the
    // previous step's pulse may still be in flight when the ECU reaches step 3 (moving down).
    if (!view_.active || view_.fault || (view_.step != CalStep::ManualPressure && view_.step != CalStep::ManualLimits))
        return;
    const State &st = s_.state();
    if (!st.statusValid || st.status.controlMode != modeFor(view_.step))
        return;
    uint8_t sub = st.status.modeStep;
    if (sub == 1 && s_.uiModeParam() != 2)
        s_.calPulse(2); // save upper
    else if (sub == 3 && s_.uiModeParam() != 4)
        s_.calPulse(4); // save lower
    else
        return;
    view_.canContinue = false;
    revision_++;
}

void CalibrationWizard::retry(uint32_t nowMs)
{
    if (!view_.active)
        return;
    if (view_.error)
    {
        begin(answers_, nowMs);
        return;
    }
    if (view_.fault && modeFor(view_.step) != 255)
        enter(view_.step, nowMs);
}

void CalibrationWizard::cancel()
{
    if (!view_.active)
        return;
    pendingStart_ = false;
    if (view_.step != CalStep::Done && view_.step != CalStep::None)
        s_.calStop();
    reset();
}

void CalibrationWizard::close()
{
    reset();
}

void CalibrationWizard::tick(uint32_t nowMs)
{
    if (!view_.active)
        return;
    if (pendingStart_)
    {
        pendingStart_ = false;
        enter(steps_[0], nowMs);
        return;
    }
    if (view_.fault || view_.error || view_.finished)
        return;
    uint8_t m = modeFor(view_.step);
    if (m == 255)
        return;

    const State &st = s_.state();
    if (st.phase != LinkPhase::Running)
        return;
    if (!st.statusValid || st.status.controlMode != m)
        return;

    uint8_t sub = st.status.modeStep;
    bool settled = nowMs - enteredAt_ >= SETTLE_MS;
    bool low = (st.io.outputs[0] || st.io.outputs[1]) && sub < 11;
    if (low != view_.lowPressure)
    {
        view_.lowPressure = low;
        revision_++;
    }

    switch (view_.step)
    {
    case CalStep::Accelerometer: // step byte shown as-is
        if (sub <= 2)
            setText("Checking ECU mounting", "Please wait");
        else if (sub == 3)
            setText("Finding baseline", "Please wait");
        else if (sub == 4 && settled)
            advance(answers_.autoPressure ? CalStep::Pressure : CalStep::ManualPressure, nowMs);
        else if (sub == 5 && settled)
            fault("Fault", "Calibration fault - sensor not present");
        break;

    case CalStep::ManualPressure: // manual-cal step byte
    case CalStep::ManualLimits:
    {
        bool pressure = view_.step == CalStep::ManualPressure;
        bool cont = false;
        switch (sub)
        {
        case 1: // moving up
            setText(pressure ? "Max pressure" : "Top of travel",
                    pressure ? "Use the up/down keys to set the maximum pressure sensor limit, then Continue"
                             : "Use the up/down keys to set the UPPER height sensor limit, then Continue");
            cont = true;
            break;
        case 2: // save upper
            setText("Saved upper", "Saved upper limit");
            break;
        case 3: // moving down
            setText(pressure ? "Min pressure" : "Bottom of travel",
                    pressure ? "Use the up/down keys to set the minimum pressure limit, then Continue"
                             : "Use the up/down keys to set the LOWER height sensor limit, then Continue");
            cont = true;
            break;
        case 4: // save lower
            setText("Saved lower", "Saved lower limit");
            break;
        case 5: // done
            if (settled)
                advance(pressure ? CalStep::Pressure : CalStep::Height, nowMs);
            return;
        default:
            break;
        }
        // Continue becomes available whenever the ECU (re)enters a GO_ state, but not while our
        // own pulse is still in flight.
        // Hide Continue only while the pulse for *this* GO_ state is in flight.
        bool pulsing = (sub == 1 && s_.uiModeParam() == 2) || (sub == 3 && s_.uiModeParam() == 4);
        bool want = cont && !pulsing;
        if (sub != lastSub_ || want != view_.canContinue)
        {
            view_.canContinue = want;
            revision_++;
        }
        break;
    }

    case CalStep::Pressure: // pressure-cal step byte
        if (sub <= 5)
            setText("Front axle", "Please wait");
        else if (sub <= 9)
            setText("Rear axle", "Please wait");
        else if (sub == 10 || sub == 13)
            setText("Saving", "Please wait");
        else if (sub == 11 && settled)
        {
            if (!answers_.heightSensors)
                advance(CalStep::Done, nowMs);
            else
                advance(answers_.autoHeight ? CalStep::AutoLimits : CalStep::ManualLimits, nowMs);
        }
        else if (sub == 12 && settled)
            fault("Fault", "Calibration fault - sensor not present");
        break;

    case CalStep::AutoLimits: // limits-cal step byte
        switch (sub)
        {
        case 0: setText("Starting", "Please wait"); break; // keep waiting rather than aborting
        case 1:
        case 3: setText("Lowering to find the bottom", "Please wait"); break;
        case 2:
        case 4: setText("Raising to find the top", "Please wait"); break;
        case 5: case 6: case 7: case 8: case 9: case 10:
            setText("Checking sensor wiring", "Please wait");
            break;
        case 11:
            if (settled)
                advance(CalStep::Height, nowMs);
            break;
        case 12: if (settled) fault("Sensor not present", "Calibration fault"); break;
        case 13: if (settled) fault("Sensor out of range", "Calibration fault"); break;
        case 14: if (settled) fault("Wire error", "Calibration fault"); break;
        case 15: if (settled) fault("Range error", "Calibration fault"); break;
        case 16: if (settled) fault("Timed out", "Calibration fault"); break;
        default: setText("Unexpected state", "The manifold reported an unknown calibration state"); break;
        }
        break;

    case CalStep::Height: // step byte shown as-is
        if (sub <= 7)
            setText("Learning valve response", "Please wait");
        else if (sub == 8 && settled)
            advance(CalStep::Done, nowMs);
        else if (sub == 9 && settled)
            fault("Fault", "Calibration fault - sensor not present");
        break;

    default:
        break;
    }
    lastSub_ = sub;
}

} // namespace mlink
