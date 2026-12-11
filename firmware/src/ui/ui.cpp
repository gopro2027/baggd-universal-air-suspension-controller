#include "ui.h"

#include "board/board.h"
#include "screens.h"
#include "ui_common.h"

#include "mlink_protocol.h"

using namespace mlink;

namespace
{
lv_obj_t *statusBar;
lv_obj_t *sbLink, *sbMode, *sbTank, *sbComp, *sbFault, *sbBatt, *sbPads;
uint16_t lastEventSeq = 0;
lv_obj_t *tabs[3];
lv_obj_t *navButtons[3];
int activeTab = 0;
uint32_t lastRevision = 0;
uint32_t lastTouchMs = 0;
bool dimmed = false;
bool screenOff = false;
bool promptedCalibration = false;
lv_obj_t *calInProgress;
} // namespace

// ---------------------------------------------------------------- status bar

static void buildStatusBar(lv_obj_t *scr)
{
    statusBar = lv_obj_create(scr);
    lv_obj_remove_style_all(statusBar);
    lv_obj_set_size(statusBar, SCREEN_W, STATUS_H);
    lv_obj_set_style_bg_color(statusBar, hex(0x080B0F), 0);
    lv_obj_set_style_bg_opa(statusBar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(statusBar, 6, 0);

    sbLink = makeLabel(statusBar, SYMBOL_LINK, &lv_font_montserrat_12, color::MUTED);
    lv_obj_align(sbLink, LV_ALIGN_LEFT_MID, 0, 0);
    sbMode = makeLabel(statusBar, "", &lv_font_montserrat_12, color::ACCENT);
    lv_obj_align(sbMode, LV_ALIGN_LEFT_MID, 62, 0);
    sbTank = makeLabel(statusBar, "", &lv_font_montserrat_12);
    lv_obj_align(sbTank, LV_ALIGN_LEFT_MID, 92, 0);
    sbComp = makeLabel(statusBar, LV_SYMBOL_CHARGE, &lv_font_montserrat_12, color::WARN);
    lv_obj_align(sbComp, LV_ALIGN_RIGHT_MID, -40, 0);
    sbFault = makeLabel(statusBar, LV_SYMBOL_WARNING, &lv_font_montserrat_14, color::ERR);
    lv_obj_align(sbFault, LV_ALIGN_RIGHT_MID, -24, 0);
    lv_obj_add_flag(sbFault, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(sbFault, 10);
    onClick(sbFault, [] {
        uiShowTab(2);
        settingsOpenDiagnostics();
    });
    sbPads = makeLabel(statusBar, "", &lv_font_montserrat_12, color::UP);
    lv_obj_align(sbPads, LV_ALIGN_RIGHT_MID, -56, 0);
    setVisible(sbComp, false);
    setVisible(sbFault, false);
    sbBatt = makeLabel(statusBar, "", &lv_font_montserrat_12, color::MUTED);
    lv_obj_align(sbBatt, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void updateStatusBar()
{
    const State &s = g_snap.state;
    char buf[32];
    const char *linkText;
    uint32_t linkColor;
    if (g_snap.link != LinkState::Connected)
    {
        linkText = g_snap.link == LinkState::Connecting ? SYMBOL_LINK " Conn..." : SYMBOL_LINK " Search";
        linkColor = color::WARN;
    }
    else if (s.phase == LinkPhase::Running)
    {
        linkText = g_snap.simulated ? SYMBOL_LINK " SIM" : SYMBOL_LINK " ON";
        linkColor = color::UP;
    }
    else if (s.phase == LinkPhase::Rejected)
    {
        linkText = SYMBOL_LINK " Denied";
        linkColor = color::ERR;
    }
    else
    {
        linkText = SYMBOL_LINK " Sync";
        linkColor = color::WARN;
    }
    setText(sbLink, linkText);
    lv_obj_set_style_text_color(sbLink, hex(linkColor), 0);

    setText(sbMode, s.statusValid ? (s.pressureMode() ? "PRES" : "HGT") : "");
    if (s.analogValid)
    {
        char p[8];
        fmtPressure(p, sizeof(p), s.analog.tank);
        snprintf(buf, sizeof(buf), "Tank %s", p);
    }
    else
        buf[0] = 0;
    setText(sbTank, buf);
    setVisible(sbComp, s.ioValid && (s.io.outputs[0] || s.io.outputs[1]));
    setVisible(sbFault, s.faultsValid && s.faults.any());

    int pads = 0;
    for (int i = 0; i < g_snap.gamepadCount; i++)
        if (g_snap.gamepads[i].connected)
            pads++;
    if (pads)
    {
        snprintf(buf, sizeof(buf), LV_SYMBOL_KEYBOARD "%d", pads);
        setText(sbPads, buf);
    }
    setVisible(sbPads, pads > 0 || g_snap.pairingSecondsLeft > 0);
    if (!pads && g_snap.pairingSecondsLeft)
        setText(sbPads, LV_SYMBOL_KEYBOARD "?");
    lv_obj_set_style_text_color(sbPads, hex(g_snap.pairingSecondsLeft ? color::WARN : color::UP), 0);

    // Gamepad events (connected, preset fired, refused...) as toasts.
    if (g_snap.eventSeq != lastEventSeq)
    {
        if (lastEventSeq != 0 || g_snap.eventSeq == 1)
            toast(g_snap.eventText, color::ACCENT, 2000);
        lastEventSeq = g_snap.eventSeq;
    }

    int pct = boardBatteryPercent();
    if (pct >= 0)
    {
        const char *sym = pct > 80 ? LV_SYMBOL_BATTERY_FULL : pct > 55 ? LV_SYMBOL_BATTERY_3 : pct > 30 ? LV_SYMBOL_BATTERY_2
                          : pct > 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
        snprintf(buf, sizeof(buf), "%s%s", boardCharging() ? LV_SYMBOL_CHARGE : "", sym);
        setText(sbBatt, buf);
    }
}

// ---------------------------------------------------------------- tabs

void uiShowTab(int tab)
{
    if (tab != activeTab)
    {
        // Leaving a screen never leaves valves open.
        manualReleaseAll();
        if (activeTab == 1)
            presetsLeave();
        if (activeTab == 2)
            settingsLeave();
    }
    activeTab = tab;
    for (int i = 0; i < 3; i++)
    {
        setVisible(tabs[i], i == tab);
        lv_obj_set_style_text_color(lv_obj_get_child(navButtons[i], 0), hex(i == tab ? color::ACCENT : color::MUTED), 0);
        lv_obj_set_style_border_color(navButtons[i], hex(i == tab ? color::ACCENT : 0x080B0F), 0);
    }
}

static void buildNav(lv_obj_t *scr)
{
    lv_obj_t *nav = lv_obj_create(scr);
    lv_obj_remove_style_all(nav);
    lv_obj_set_size(nav, SCREEN_W, NAV_H);
    lv_obj_align(nav, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(nav, hex(0x080B0F), 0);
    lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, 0);
    static const char *labels[3] = {LV_SYMBOL_HOME " Home", LV_SYMBOL_LIST " Presets", LV_SYMBOL_SETTINGS " Settings"};
    for (int i = 0; i < 3; i++)
    {
        lv_obj_t *b = lv_button_create(nav);
        navButtons[i] = b;
        lv_obj_set_size(b, SCREEN_W / 3, NAV_H);
        lv_obj_set_pos(b, i * SCREEN_W / 3, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_radius(b, 0, 0);
        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_t *l = makeLabel(b, labels[i], &lv_font_montserrat_12, color::MUTED);
        lv_obj_center(l);
        onClick(b, [i] { uiShowTab(i); });
    }
}

// ---------------------------------------------------------------- prompts

static void buildCalInProgress(lv_obj_t *scr)
{
    calInProgress = makePanel(scr, SCREEN_W - 20, LV_SIZE_CONTENT);
    lv_obj_align(calInProgress, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_border_color(calInProgress, hex(color::WARN), 0);
    lv_obj_set_flex_flow(calInProgress, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(calInProgress, 8, 0);
    makeLabel(calInProgress, "Calibration in progress", &lv_font_montserrat_16, color::WARN);
    lv_obj_t *t = makeLabel(calInProgress, "The manifold is calibrating. Wait for it to finish, or take control to abort it.",
                            &lv_font_montserrat_12, color::MUTED);
    lv_obj_set_width(t, SCREEN_W - 40);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_t *b = makeButton(calInProgress, "Take control", SCREEN_W - 40, 36, color::ACCENT);
    onClick(b, [] {
        confirm("Take control?", "This aborts the calibration that is running.", "Abort it",
                [] { sendSimple(Cmd::TakeControl); });
    });
    setVisible(calInProgress, false);
}

static void updatePrompts()
{
    const State &s = g_snap.state;
    bool cip = g_snap.link == LinkState::Connected && s.phase == LinkPhase::Sync && s.calibrationInProgress;
    setVisible(calInProgress, cip);
    if (cip)
        lv_obj_move_foreground(calInProgress);

    // Offer the calibration wizard once per connection.
    if (!connectedRunning())
        promptedCalibration = false;
    else if (!promptedCalibration && s.calibration.valid && !calibrationVisible())
    {
        promptedCalibration = true;
        if (s.calibration.needsCalibration())
            confirm("Calibration needed", "Use the calibration wizard to calibrate your system. Continue?", "Calibrate",
                    [] { calibrationOpenQuestions(); }, "Later");
        if (s.versionMismatch)
            toast("Manifold firmware API is not the expected 1.3.x. Some features may not work.", color::WARN, 6000);
    }
}

// ---------------------------------------------------------------- BOOT button shortcuts

static void bootButtonLoop(uint32_t now)
{
    // From the OAS-Man controller: double-press-and-hold = all up while held; long press starts
    // preset selection, each further press steps the preset, and it loads after 1 s idle.
    static bool last = true;
    static uint32_t pressedAt = 0, releasedAt = 0, lastPressAt = 0, holdTime = 1000;
    static bool airUp = false, selecting = false;
    static int presetCount = 0;

    bool down = digitalRead(0) == LOW;
    if (!g_prefs.bootButton)
    {
        if (airUp)
        {
            airUp = false;
            manualRelease(CORNER_MASK_ALL);
        }
        last = !down;
        return;
    }
    if (down && last)
    {
        uiWake();
        pressedAt = now;
        if (selecting)
        {
            presetCount++;
            if (presetCount > 5)
            {
                selecting = false;
                toast("Preset selection cancelled", color::ERR);
            }
            else
            {
                char b[24];
                snprintf(b, sizeof(b), "Preset %d...", presetCount);
                toast(b, color::WARN, 1500);
            }
        }
        else if (holdTime < 500 && now - lastPressAt < 750)
        {
            airUp = manualPress(CORNER_MASK_ALL, direction::UP, false);
            if (airUp)
                toast("Airing up while held", color::UP);
        }
        lastPressAt = now;
    }
    else if (!down && !last)
    {
        releasedAt = now;
        holdTime = now - pressedAt;
        if (airUp)
        {
            airUp = false;
            manualRelease(CORNER_MASK_ALL);
            toast("Air up stopped", color::WARN);
        }
        else if (holdTime > 500 && !selecting)
        {
            selecting = true;
            presetCount = 0;
            toast("Select preset: press BOOT N times", color::WARN, 3000);
        }
    }
    if (selecting && !down && now - releasedAt > 1000 && presetCount > 0)
    {
        selecting = false;
        if (canControl())
        {
            int p = presetCount - 1;
            sendSimple(Cmd::RecallPreset, (uint8_t)p, 0, 0, [p](bool ok) {
                char b[32];
                snprintf(b, sizeof(b), ok ? "Preset %d loaded" : "Preset %d refused", p + 1);
                toast(b, ok ? color::UP : color::ERR);
            });
        }
    }
    else if (selecting && !down && now - releasedAt > 6000)
    {
        selecting = false;
    }
    last = !down;
}

// ---------------------------------------------------------------- lifecycle

void uiWake()
{
    lastTouchMs = millis();
    if (dimmed || screenOff)
    {
        dimmed = false;
        screenOff = false;
        boardClearScreenOffRequest();
        boardSetBacklight(g_prefs.brightness);
    }
}

void uiInit()
{
    g_prefs = prefsGet();
    pinMode(0, INPUT);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, hex(color::BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    buildStatusBar(scr);
    for (int i = 0; i < 3; i++)
    {
        tabs[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(tabs[i]);
        lv_obj_set_size(tabs[i], SCREEN_W, CONTENT_H);
        lv_obj_set_pos(tabs[i], 0, STATUS_H);
        lv_obj_clear_flag(tabs[i], LV_OBJ_FLAG_SCROLLABLE);
    }
    homeCreate(tabs[0]);
    presetsCreate(tabs[1]);
    settingsCreate(tabs[2]);
    buildNav(scr);
    buildCalInProgress(scr);
    calibrationInit();
    uiShowTab(0);

    boardSetBacklight(g_prefs.brightness);
    lastTouchMs = millis();
}

void uiLoop(uint32_t now)
{
    pumpResults();

    // Touch activity keeps the screen awake.
    lv_indev_t *indev = lv_indev_get_next(nullptr);
    if (indev && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED)
    {
        if (dimmed || screenOff)
        {
            uiWake();
            lv_indev_wait_release(indev); // the waking touch does nothing else
        }
        lastTouchMs = now;
    }
    if (boardScreenOffRequested() && !screenOff)
    {
        screenOff = true;
        manualReleaseAll();
        boardSetBacklight(0);
    }
    else if (!boardScreenOffRequested() && screenOff)
    {
        uiWake();
    }
    if (!dimmed && !screenOff && g_prefs.dimSeconds && now - lastTouchMs > g_prefs.dimSeconds * 1000UL &&
        !calibrationVisible())
    {
        dimmed = true;
        manualReleaseAll();
        boardSetBacklight(3);
    }

    bootButtonLoop(now);

    static uint32_t lastUi = 0;
    if (now - lastUi < 50)
        return;
    lastUi = now;

    bool fresh = bridgeSnapshot(g_snap, lastRevision);
    static uint32_t lastSlow = 0;
    bool slow = now - lastSlow > 1000;
    if (!fresh && !slow)
        return;
    if (slow)
        lastSlow = now;

    updateStatusBar();
    switch (activeTab)
    {
    case 0: homeUpdate(); break;
    case 1: presetsUpdate(); break;
    case 2: settingsUpdate(); break;
    }
    calibrationUpdate();
    updatePrompts();
}
