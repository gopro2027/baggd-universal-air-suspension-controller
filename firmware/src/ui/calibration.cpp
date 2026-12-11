// Calibration: the setup questions and the wizard steps, as a full-screen
// overlay. The wizard logic lives in mlink::CalibrationWizard on the BLE task; this only renders
// its view and forwards buttons.
#include "screens.h"
#include "ui_common.h"

#include "mlink_calibration.h"

using namespace mlink;

namespace
{
lv_obj_t *overlay;
// questions
lv_obj_t *qPanel;
lv_obj_t *gates[4];
lv_obj_t *ddCompressors, *ddPressure, *ddSensors, *ddHeight, *heightRow;
lv_obj_t *startBtn;
// wizard
lv_obj_t *wPanel;
lv_obj_t *wStep, *wTitle, *wMessage, *wSpinner, *wLow, *wPressures, *wJog;
lv_obj_t *btnContinue, *btnRetry, *btnCancel, *btnClose;
bool questionsOpen = false;
bool wasActive = false;
} // namespace

bool calibrationVisible() { return questionsOpen || g_snap.cal.active; }

static void refreshVisibility()
{
    bool show = calibrationVisible();
    setVisible(overlay, show);
    setVisible(qPanel, questionsOpen);
    setVisible(wPanel, !questionsOpen && g_snap.cal.active);
    if (show)
        lv_obj_move_foreground(overlay);
}

static void updateStartEnabled()
{
    bool all = true;
    for (lv_obj_t *g : gates)
        all = all && lv_obj_has_state(g, LV_STATE_CHECKED);
    if (all)
        lv_obj_clear_state(startBtn, LV_STATE_DISABLED);
    else
        lv_obj_add_state(startBtn, LV_STATE_DISABLED);
}

static lv_obj_t *questionRow(lv_obj_t *parent, const char *label, const char *options, int sel)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, SCREEN_W - 16, 40);
    lv_obj_t *l = makeLabel(r, label, &lv_font_montserrat_14);
    lv_obj_set_width(l, 120);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *dd = lv_dropdown_create(r);
    lv_dropdown_set_options(dd, options);
    lv_dropdown_set_selected(dd, sel);
    lv_obj_set_width(dd, 96);
    lv_obj_align(dd, LV_ALIGN_RIGHT_MID, 0, 0);
    return dd;
}

static void buildQuestions()
{
    qPanel = lv_obj_create(overlay);
    lv_obj_remove_style_all(qPanel);
    lv_obj_set_size(qPanel, SCREEN_W, SCREEN_H);
    lv_obj_set_flex_flow(qPanel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(qPanel, 8, 0);
    lv_obj_set_style_pad_row(qPanel, 4, 0);
    lv_obj_set_scroll_dir(qPanel, LV_DIR_VER);

    makeLabel(qPanel, "Calibration", &lv_font_montserrat_20);
    lv_obj_t *n = makeLabel(qPanel, "Confirm before starting:", &lv_font_montserrat_12, color::MUTED);
    (void)n;
    static const char *gateText[4] = {"On a level surface", "Front wheels straight", "No obstructions",
                                      "Manifold is mounted"};
    for (int i = 0; i < 4; i++)
    {
        gates[i] = lv_checkbox_create(qPanel);
        lv_checkbox_set_text(gates[i], gateText[i]);
        lv_obj_set_width(gates[i], SCREEN_W - 16);
        lv_obj_set_style_text_color(gates[i], hex(color::TEXT), 0);
        lv_obj_set_style_text_font(gates[i], &lv_font_montserrat_14, 0);
        lv_obj_add_event_cb(gates[i], [](lv_event_t *) { updateStartEnabled(); }, LV_EVENT_VALUE_CHANGED, nullptr);
    }
    ddCompressors = questionRow(qPanel, "Compressors", "One\nTwo", 0);
    ddPressure = questionRow(qPanel, "Pressure calibration", "Auto\nManual", 0);
    ddSensors = questionRow(qPanel, "Height sensors fitted", "Yes\nNo", 0);
    ddHeight = questionRow(qPanel, "Height calibration", "Auto\nManual", 0);
    heightRow = lv_obj_get_parent(ddHeight);
    lv_obj_add_event_cb(
        ddSensors, [](lv_event_t *) { setVisible(heightRow, lv_dropdown_get_selected(ddSensors) == 0); },
        LV_EVENT_VALUE_CHANGED, nullptr);

    lv_obj_t *btns = lv_obj_create(qPanel);
    lv_obj_remove_style_all(btns);
    lv_obj_set_size(btns, SCREEN_W - 16, 44);
    lv_obj_t *cancel = makeButton(btns, "Cancel", 100, 40);
    lv_obj_align(cancel, LV_ALIGN_LEFT_MID, 0, 0);
    onClick(cancel, [] {
        questionsOpen = false;
        refreshVisibility();
    });
    startBtn = makeButton(btns, "Start", 100, 40, color::ACCENT);
    lv_obj_align(startBtn, LV_ALIGN_RIGHT_MID, 0, 0);
    onClick(startBtn, [] {
        if (!canControl())
            return;
        Command c;
        c.cmd = Cmd::CalBegin;
        c.answers.twoCompressors = lv_dropdown_get_selected(ddCompressors) == 1;
        c.answers.autoPressure = lv_dropdown_get_selected(ddPressure) == 0;
        c.answers.heightSensors = lv_dropdown_get_selected(ddSensors) == 0;
        c.answers.autoHeight = lv_dropdown_get_selected(ddHeight) == 0;
        send(c);
        questionsOpen = false;
        wasActive = true; // the snapshot may take a moment to show the wizard as active
        refreshVisibility();
        setVisible(wPanel, true);
        setVisible(overlay, true);
    });
}

static void buildWizard()
{
    wPanel = lv_obj_create(overlay);
    lv_obj_remove_style_all(wPanel);
    lv_obj_set_size(wPanel, SCREEN_W, SCREEN_H);
    lv_obj_set_style_pad_all(wPanel, 8, 0);
    lv_obj_clear_flag(wPanel, LV_OBJ_FLAG_SCROLLABLE);

    wStep = makeLabel(wPanel, "Calibration", &lv_font_montserrat_12, color::MUTED);
    lv_obj_set_pos(wStep, 0, 0);
    wTitle = makeLabel(wPanel, "", &lv_font_montserrat_20);
    lv_obj_set_width(wTitle, SCREEN_W - 16);
    lv_label_set_long_mode(wTitle, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(wTitle, 0, 18);
    wMessage = makeLabel(wPanel, "", &lv_font_montserrat_14, color::MUTED);
    lv_obj_set_width(wMessage, SCREEN_W - 16);
    lv_label_set_long_mode(wMessage, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(wMessage, 0, 48);

    wSpinner = lv_spinner_create(wPanel);
    lv_obj_set_size(wSpinner, 56, 56);
    lv_obj_align(wSpinner, LV_ALIGN_CENTER, 0, 10);

    wLow = makeLabel(wPanel, LV_SYMBOL_WARNING " Tank low, compressor filling", &lv_font_montserrat_12, color::WARN);
    lv_obj_set_width(wLow, SCREEN_W - 16);
    lv_label_set_long_mode(wLow, LV_LABEL_LONG_WRAP);
    lv_obj_align(wLow, LV_ALIGN_BOTTOM_LEFT, 0, -48);

    wPressures = makeLabel(wPanel, "", &lv_font_montserrat_14);
    lv_obj_set_pos(wPressures, 0, 104);

    // Jog grid: LF RF / LR RR, each with up/down hold buttons
    wJog = lv_obj_create(wPanel);
    lv_obj_remove_style_all(wJog);
    lv_obj_set_size(wJog, SCREEN_W - 16, 120);
    lv_obj_set_pos(wJog, 0, 124);
    static const char *names[4] = {"LF", "RF", "LR", "RR"};
    for (int c = 0; c < 4; c++)
    {
        int x = (c % 2) * 114, y = (c / 2) * 60;
        lv_obj_t *l = makeLabel(wJog, names[c], &lv_font_montserrat_14, color::MUTED);
        lv_obj_set_pos(l, x, y + 16);
        uint8_t mask = 1 << c;
        lv_obj_t *up = makeHoldButton(
            wJog, LV_SYMBOL_UP, 38, 52, color::UP, [mask](bool lp) { return manualPress(mask, direction::UP, lp); },
            [mask] { manualRelease(mask); });
        lv_obj_set_pos(up, x + 28, y);
        lv_obj_t *down = makeHoldButton(
            wJog, LV_SYMBOL_DOWN, 38, 52, color::DOWN, [mask](bool lp) { return manualPress(mask, direction::DOWN, lp); },
            [mask] { manualRelease(mask); });
        lv_obj_set_pos(down, x + 70, y);
    }

    btnCancel = makeButton(wPanel, "Cancel", 100, 40);
    lv_obj_align(btnCancel, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    onClick(btnCancel, [] {
        confirm("Cancel calibration?", "The system will stay uncalibrated.", "Stop", [] {
            manualReleaseAll();
            sendSimple(Cmd::CalCancel);
        }, "Continue");
    });
    btnContinue = makeButton(wPanel, "Continue", 110, 40, color::ACCENT);
    lv_obj_align(btnContinue, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    onClick(btnContinue, [] {
        manualReleaseAll();
        sendSimple(Cmd::CalContinue);
    });
    btnRetry = makeButton(wPanel, "Retry", 110, 40, color::WARN);
    lv_obj_align(btnRetry, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(btnRetry, 0), hex(0x111111), 0);
    onClick(btnRetry, [] { sendSimple(Cmd::CalRetry); });
    btnClose = makeButton(wPanel, "Close", SCREEN_W - 16, 40, color::ACCENT);
    lv_obj_align(btnClose, LV_ALIGN_BOTTOM_MID, 0, 0);
    onClick(btnClose, [] {
        sendSimple(Cmd::CalClose);
        wasActive = false;
        setVisible(overlay, false);
    });
}

void calibrationInit()
{
    overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(overlay);
    lv_obj_set_size(overlay, SCREEN_W, SCREEN_H);
    lv_obj_set_style_bg_color(overlay, hex(color::BG), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE); // swallow touches meant for the screen below
    buildQuestions();
    buildWizard();
    setVisible(overlay, false);
}

void calibrationOpenQuestions()
{
    if (g_snap.cal.active)
    {
        refreshVisibility();
        return;
    }
    for (lv_obj_t *g : gates)
        lv_obj_clear_state(g, LV_STATE_CHECKED);
    // Prefill from what the manifold already knows.
    const State &s = g_snap.state;
    if (s.settings[SET_COMPRESSOR_COUNT] >= 0)
        lv_dropdown_set_selected(ddCompressors, s.settings[SET_COMPRESSOR_COUNT] ? 1 : 0);
    if (s.calibration.valid)
        lv_dropdown_set_selected(ddSensors, s.calibration.pressureOnly ? 1 : 0);
    setVisible(heightRow, lv_dropdown_get_selected(ddSensors) == 0);
    updateStartEnabled();
    lv_obj_scroll_to_y(qPanel, 0, LV_ANIM_OFF);
    questionsOpen = true;
    refreshVisibility();
}

void calibrationUpdate()
{
    const CalibrationView &v = g_snap.cal;
    if (wasActive && !v.active && !questionsOpen && lv_obj_has_flag(overlay, LV_OBJ_FLAG_HIDDEN) == false &&
        !v.finished)
    {
        // The wizard was reset under us (link lost / cancelled).
        if (g_snap.link != LinkState::Connected)
            toast("Calibration stopped: manifold disconnected", color::ERR, 4000);
        wasActive = false;
    }
    if (v.active)
        wasActive = true;
    refreshVisibility();
    if (!v.active)
        return;

    char buf[96];
    if (v.stepIndex)
        snprintf(buf, sizeof(buf), "CALIBRATION  -  STEP %u OF %u  -  %s", v.stepIndex, v.stepCount, calStepName(v.step));
    else
        snprintf(buf, sizeof(buf), "CALIBRATION");
    setText(wStep, buf);
    setText(wTitle, v.title);
    setText(wMessage, v.message);
    lv_obj_set_style_text_color(wTitle, hex(v.fault || v.error ? color::ERR : v.finished ? color::UP : color::TEXT), 0);

    bool running = !v.fault && !v.error && !v.finished && !v.showJog;
    setVisible(wSpinner, running);
    setVisible(wLow, v.lowPressure);
    setVisible(wJog, v.showJog && !v.fault);
    setVisible(wPressures, v.showPressures && !v.fault);
    if (v.showPressures)
    {
        const State &s = g_snap.state;
        char a[8], b[8], c[8], d[8];
        fmtPressure(a, 8, s.pressureFiltered[0]);
        fmtPressure(b, 8, s.pressureFiltered[1]);
        fmtPressure(c, 8, s.pressureFiltered[2]);
        fmtPressure(d, 8, s.pressureFiltered[3]);
        snprintf(buf, sizeof(buf), "%s %s  %s %s  (%s)", a, b, c, d, unitLabel());
        setText(wPressures, buf);
    }
    setVisible(btnContinue, v.canContinue && !v.fault);
    setVisible(btnRetry, v.fault || v.error);
    setVisible(btnCancel, !v.finished);
    setVisible(btnClose, v.finished);
}
