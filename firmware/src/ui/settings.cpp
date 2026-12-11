// Settings: manifold settings (operation, display, compressor and setup),
// calibration, diagnostics, pairing and controller preferences.
// The DOWN flavor replaces the 3P manifold pages with its own (see buildDownManifold).
#include "screens.h"
#include "ui_common.h"

#include "mlink_session.h"
#include "board/board.h"

#include <vector>

using namespace mlink;

// Text that differs between the 3P and DOWN builds.
#ifdef FLAVOR_DOWN
#define MANIFOLD_TYPE "DOWN"
#define SYNC_TEXT "waiting for data"
#define SCAN_NOTE "Modules advertising the name DOWN appear here while the controller is searching."
#define NOT_AFFILIATED "Airtekk or the maker of the DOWN module"
#else
#define MANIFOLD_TYPE "3P"
#define SYNC_TEXT "syncing"
#define SCAN_NOTE "Manifolds advertising the Air Lift service appear here while the controller is searching."
#define NOT_AFFILIATED "Air Lift Company"
#endif

namespace
{
struct Page
{
    const char *title;
    lv_obj_t *root = nullptr;
    lv_obj_t *body = nullptr;
    std::vector<std::function<void()>> updaters;
    std::function<void()> onOpen;
    std::function<void()> onLeave;
};

lv_obj_t *menu;    // root list
Page *current = nullptr;
std::vector<Page *> pages;
Page *diagnosticsPage = nullptr;
lv_obj_t *contentParent;

constexpr int ROW_H = 40;
} // namespace

// ---------------------------------------------------------------- page framework

static void showPage(Page *p)
{
    if (current && current->onLeave)
        current->onLeave();
    current = p;
    setVisible(menu, p == nullptr);
    for (Page *q : pages)
        setVisible(q->root, q == p);
    if (p)
    {
        lv_obj_scroll_to_y(p->body, 0, LV_ANIM_OFF);
        if (p->onOpen)
            p->onOpen();
        for (auto &u : p->updaters)
            u();
    }
}

static Page *makePage(const char *title)
{
    Page *p = new Page();
    p->title = title;
    p->root = lv_obj_create(contentParent);
    lv_obj_remove_style_all(p->root);
    lv_obj_set_size(p->root, SCREEN_W, CONTENT_H);
    lv_obj_clear_flag(p->root, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *back = makeButton(p->root, LV_SYMBOL_LEFT, 40, 30);
    lv_obj_set_pos(back, 4, 3);
    onClick(back, [] { showPage(nullptr); });
    lv_obj_t *t = makeLabel(p->root, title, &lv_font_montserrat_16);
    lv_obj_set_pos(t, 52, 9);

    p->body = lv_obj_create(p->root);
    lv_obj_remove_style_all(p->body);
    lv_obj_set_size(p->body, SCREEN_W, CONTENT_H - 38);
    lv_obj_set_pos(p->body, 0, 38);
    lv_obj_set_flex_flow(p->body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(p->body, 6, 0);
    lv_obj_set_style_pad_row(p->body, 4, 0);
    lv_obj_set_style_pad_bottom(p->body, 8, 0);
    lv_obj_set_scroll_dir(p->body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(p->body, LV_SCROLLBAR_MODE_AUTO);
    setVisible(p->root, false);
    pages.push_back(p);
    return p;
}

static lv_obj_t *row(Page *p, int h = ROW_H)
{
    lv_obj_t *r = makePanel(p->body, SCREEN_W - 12, h);
    lv_obj_set_style_pad_hor(r, 8, 0);
    lv_obj_set_style_pad_ver(r, 4, 0);
    return r;
}

static void addHeader(Page *p, const char *text)
{
    lv_obj_t *l = makeLabel(p->body, text, &lv_font_montserrat_12, color::ACCENT);
    lv_obj_set_style_pad_top(l, 6, 0);
}

static void addNote(Page *p, const char *text)
{
    lv_obj_t *l = makeLabel(p->body, text, &lv_font_montserrat_12, color::MUTED);
    lv_obj_set_width(l, SCREEN_W - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
}

/** Label + right-aligned value label kept up to date by fn. */
static lv_obj_t *addInfo(Page *p, const char *label, std::function<void(char *, size_t)> fn, int h = 30)
{
    lv_obj_t *r = row(p, h);
    lv_obj_t *l = makeLabel(r, label, &lv_font_montserrat_14, color::MUTED);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *v = makeLabel(r, "--", &lv_font_montserrat_14);
    lv_obj_update_layout(l);
    lv_obj_set_width(v, SCREEN_W - 12 - 16 - lv_obj_get_width(l) - 6);
    lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    p->updaters.push_back([v, fn] {
        char buf[64];
        fn(buf, sizeof(buf));
        setText(v, buf);
    });
    return v;
}

/** Multi-line info block. */
static void addBlock(Page *p, std::function<void(char *, size_t)> fn)
{
    lv_obj_t *r = makePanel(p->body, SCREEN_W - 12, LV_SIZE_CONTENT);
    lv_obj_t *v = makeLabel(r, "", &lv_font_montserrat_12);
    lv_obj_set_width(v, SCREEN_W - 30);
    lv_label_set_long_mode(v, LV_LABEL_LONG_WRAP);
    p->updaters.push_back([v, fn] {
        char buf[320];
        fn(buf, sizeof(buf));
        setText(v, buf);
    });
}

static lv_obj_t *addButton(Page *p, const char *text, std::function<void()> fn, uint32_t bg = color::PANEL2)
{
    lv_obj_t *b = makeButton(p->body, text, SCREEN_W - 12, 36, bg);
    onClick(b, std::move(fn));
    return b;
}

/** On/off switch. get returns -1 while unknown. */
static void addSwitch(Page *p, const char *label, std::function<int()> get, std::function<void(bool)> set)
{
    lv_obj_t *r = row(p);
    lv_obj_t *l = makeLabel(r, label, &lv_font_montserrat_14);
    lv_obj_set_width(l, SCREEN_W - 90);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 50, 26);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
    auto *setFn = new std::function<void(bool)>(std::move(set));
    lv_obj_add_event_cb(
        sw,
        [](lv_event_t *e) {
            auto *fn = static_cast<std::function<void(bool)> *>(lv_event_get_user_data(e));
            (*fn)(lv_obj_has_state((lv_obj_t *)lv_event_get_target(e), LV_STATE_CHECKED));
        },
        LV_EVENT_VALUE_CHANGED, setFn);
    p->updaters.push_back([sw, get] {
        int v = get();
        if (v < 0)
            lv_obj_add_state(sw, LV_STATE_DISABLED);
        else
        {
            lv_obj_clear_state(sw, LV_STATE_DISABLED);
            if ((v != 0) != lv_obj_has_state(sw, LV_STATE_CHECKED))
            {
                if (v)
                    lv_obj_add_state(sw, LV_STATE_CHECKED);
                else
                    lv_obj_clear_state(sw, LV_STATE_CHECKED);
            }
        }
    });
}

/** Dropdown choice. get returns the selected index or -1 while unknown. */
static void addChoice(Page *p, const char *label, const char *options, std::function<int()> get, std::function<void(int)> set)
{
    lv_obj_t *r = row(p, 44);
    lv_obj_t *l = makeLabel(r, label, &lv_font_montserrat_14);
    lv_obj_set_width(l, 100);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *dd = lv_dropdown_create(r);
    lv_dropdown_set_options(dd, options);
    lv_obj_set_width(dd, 112);
    lv_obj_align(dd, LV_ALIGN_RIGHT_MID, 0, 0);
    auto *setFn = new std::function<void(int)>(std::move(set));
    lv_obj_add_event_cb(
        dd,
        [](lv_event_t *e) {
            auto *fn = static_cast<std::function<void(int)> *>(lv_event_get_user_data(e));
            (*fn)((int)lv_dropdown_get_selected((lv_obj_t *)lv_event_get_target(e)));
        },
        LV_EVENT_VALUE_CHANGED, setFn);
    p->updaters.push_back([dd, get] {
        if (lv_dropdown_is_open(dd))
            return;
        int v = get();
        if (v < 0)
        {
            lv_obj_add_state(dd, LV_STATE_DISABLED);
            return;
        }
        lv_obj_clear_state(dd, LV_STATE_DISABLED);
        if ((int)lv_dropdown_get_selected(dd) != v && v < (int)lv_dropdown_get_option_count(dd))
            lv_dropdown_set_selected(dd, v);
    });
}

/** Numeric stepper with a Set button. Values are in display units (converted by the caller). */
static void addStepper(Page *p, const char *label, int minV, int maxV, int step, const char *fmt, std::function<int()> get,
                       std::function<void(int)> set)
{
    struct St
    {
        int value = -1, minV, maxV, step;
        bool dirty = false;
        const char *fmt;
        lv_obj_t *val;
        std::function<void(int)> set;
    };
    auto *st = new St();
    st->minV = minV;
    st->maxV = maxV;
    st->step = step;
    st->fmt = fmt;
    st->set = std::move(set);

    lv_obj_t *r = row(p, 64);
    lv_obj_t *l = makeLabel(r, label, &lv_font_montserrat_14);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *minus = makeButton(r, LV_SYMBOL_MINUS, 40, 30);
    lv_obj_align(minus, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    st->val = makeLabel(r, "--", &lv_font_montserrat_16);
    lv_obj_align(st->val, LV_ALIGN_BOTTOM_LEFT, 50, -6);
    lv_obj_t *plus = makeButton(r, LV_SYMBOL_PLUS, 40, 30);
    lv_obj_align(plus, LV_ALIGN_BOTTOM_LEFT, 110, 0);
    lv_obj_t *setBtn = makeButton(r, "Set", 54, 30, color::ACCENT);
    lv_obj_align(setBtn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    auto render = [st] {
        char buf[24];
        if (st->value < 0)
            strcpy(buf, "--");
        else
            snprintf(buf, sizeof(buf), st->fmt, st->value);
        setText(st->val, buf);
        lv_obj_set_style_text_color(st->val, hex(st->dirty ? color::WARN : color::TEXT), 0);
    };
    onClick(minus, [st, render] {
        if (st->value < 0)
            return;
        st->value = st->value - st->step < st->minV ? st->minV : st->value - st->step;
        st->dirty = true;
        render();
    });
    onClick(plus, [st, render] {
        if (st->value < 0)
            return;
        st->value = st->value + st->step > st->maxV ? st->maxV : st->value + st->step;
        st->dirty = true;
        render();
    });
    onClick(setBtn, [st] {
        if (st->value >= 0 && st->dirty)
        {
            st->dirty = false;
            st->set(st->value);
        }
    });
    p->updaters.push_back([st, get, render] {
        if (!st->dirty)
            st->value = get();
        render();
    });
}

static bool requireLink()
{
    if (connectedRunning())
        return true;
    toast("Not connected to the manifold", color::ERR);
    return false;
}

#ifndef FLAVOR_DOWN
// ---------------------------------------------------------------- manifold setting helpers

static int setting(SettingId id) { return g_snap.state.settings[id]; }

static void writeSetting(SettingId id, int32_t value, const char *what)
{
    Command c;
    c.cmd = Cmd::WriteSetting;
    c.a = id;
    c.value = value;
    send(c, [what](bool ok) {
        char buf[48];
        snprintf(buf, sizeof(buf), ok ? "%s saved" : "Saving %s failed", what);
        toast(buf, ok ? color::UP : color::ERR, 1800);
    });
}

static void readGroup(SettingsGroup g)
{
    if (!connectedRunning())
        return;
    sendSimple(Cmd::ReadSettings, (uint8_t)g, 0, 0, [](bool ok) {
        if (!ok)
            toast("Could not read settings", color::ERR);
    });
}

// ---------------------------------------------------------------- pages

static void buildOperation()
{
    Page *p = makePage("Operation");
    p->onOpen = [] { readGroup(SettingsGroup::Operation); };
    addSwitch(p, "Rise on start", [] { return setting(SET_RISE_ON_START); },
              [](bool v) { if (requireLink()) writeSetting(SET_RISE_ON_START, v, "Rise on start"); });
    addNote(p, "Brings the vehicle to ride height at key on.");
    addSwitch(p, "Preset maintain", [] { return setting(SET_PRESET_MAINTAIN); },
              [](bool v) { if (requireLink()) writeSetting(SET_PRESET_MAINTAIN, v, "Preset maintain"); });
    addNote(p, "Keeps the selected preset height while driving.");
    addStepper(p, "Min driving height", 0, 100, 1, "%d %%",
               [] { int v = setting(SET_MIN_DRIVE_HEIGHT); return v < 0 ? -1 : v / 10; },
               [](int v) { if (requireLink()) writeSetting(SET_MIN_DRIVE_HEIGHT, v * 10, "Min driving height"); });
    addChoice(p, "Control mode", "Height\nPressure", [] { return setting(SET_CONTROL_MODE); },
              [](int v) {
                  if (!requireLink())
                      return;
                  confirm("Change control mode?",
                          v ? "The system will level by pressure only." : "The system will level using the height sensors.",
                          "Change", [v] { writeSetting(SET_CONTROL_MODE, v, "Control mode"); });
              });
    addSwitch(p, "Axle equalization", [] { return setting(SET_EQUALIZE); },
              [](bool v) { if (requireLink()) writeSetting(SET_EQUALIZE, v, "Equalization"); });
    addNote(p, "Pressure mode: equalize pressure across each axle. Height mode: anti cross-load.");
    addSwitch(p, "Show mode", [] {
        if (!g_snap.state.statusValid) return -1;
        return g_snap.state.status.demoMode ? 1 : 0; },
              [](bool v) { if (requireLink()) writeSetting(SET_SHOW_MODE, v, "Show mode"); });
}

static void buildDisplay()
{
    Page *p = makePage("Manifold display");
    p->onOpen = [] { readGroup(SettingsGroup::Display); };
    addNote(p, "Settings for the Air Lift wired controller/display.");
    addChoice(p, "Units", "PSI\nBAR", [] { return setting(SET_DISPLAY_UNITS); },
              [](int v) { if (requireLink()) writeSetting(SET_DISPLAY_UNITS, v, "Units"); });
    addChoice(p, "All-up button", "All up\nFront up\nPreset", [] { return setting(SET_ALL_UP_BUTTON); },
              [](int v) { if (requireLink()) writeSetting(SET_ALL_UP_BUTTON, v, "All-up button"); });
    addChoice(p, "All-down button", "All down\nFront down\nPreset\nAir out", [] { return setting(SET_ALL_DOWN_BUTTON); },
              [](int v) { if (requireLink()) writeSetting(SET_ALL_DOWN_BUTTON, v, "All-down button"); });
}

static int compressorForce = 0;

static void buildCompressor()
{
    Page *p = makePage("Compressor");
    p->onOpen = [] { readGroup(SettingsGroup::Compressor); };
    p->onLeave = [] {
        // SettingsCompressor: the manual on/off override only lasts while its dialog is open.
        if (compressorForce)
        {
            compressorForce = 0;
            sendSimple(Cmd::CompressorForce, 0);
        }
    };
    addChoice(p, "Manual control", "Automatic\nForce on\nForce off", [] { return compressorForce; },
              [](int v) {
                  if (!requireLink())
                      return;
                  compressorForce = v;
                  sendSimple(Cmd::CompressorForce, (uint8_t)v);
              });
    addNote(p, "Manual control returns to automatic when you leave this page.");
    addChoice(p, "Compressor", "Enabled\nDisabled", [] { return connectedRunning() ? g_snap.state.compressorDisabled : -1; },
              [](int v) { if (requireLink()) sendSimple(Cmd::CompressorDisable, (uint8_t)v); });
    addChoice(p, "Installed", "Single\nDual", [] { return setting(SET_COMPRESSOR_COUNT); },
              [](int v) { if (requireLink()) writeSetting(SET_COMPRESSOR_COUNT, v, "Compressor count"); });
    addStepper(p, "Max tank pressure", 150, 200, 1, "%d psi",
               [] { int v = setting(SET_MAX_TANK); return v < 0 ? -1 : v / 10; },
               [](int v) {
                   if (!requireLink())
                       return;
                   confirm("Caution", "Compressor damage is possible. Refer to the compressor manufacturer's specification.",
                           "Set", [v] { writeSetting(SET_MAX_TANK, v * 10, "Max tank pressure"); });
               });
    addChoice(p, "Duty cycle", "33%\n50%\n66%\n75%\n100%",
              [] { return dutyPresetFromValues(setting(SET_DUTY_OFF), setting(SET_DUTY_ON)); },
              [](int v) {
                  if (!requireLink())
                      return;
                  confirm("Caution", "Compressor damage is possible. Refer to the compressor manufacturer's specification.",
                          "Set", [v] {
                              sendSimple(Cmd::WriteDuty, (uint8_t)v, 0, 0, [](bool ok) {
                                  toast(ok ? "Duty cycle saved" : "Saving duty cycle failed", ok ? color::UP : color::ERR);
                              });
                          });
              });
}

static void buildSetup()
{
    Page *p = makePage("Setup");
    p->onOpen = [] { readGroup(SettingsGroup::Setup); };
    addChoice(p, "Preset buttons", "Double tap\nSingle tap", [] { return setting(SET_PRESET_MODE); },
              [](int v) { if (requireLink()) writeSetting(SET_PRESET_MODE, v, "Preset mode"); });
    addNote(p, "How the wired controller's preset buttons recall a preset.");
    addStepper(p, "Min battery voltage", 10, 15, 1, "%d V", [] { int v = setting(SET_MIN_BATTERY); return v < 0 ? -1 : v / 10; },
               [](int v) { if (requireLink()) writeSetting(SET_MIN_BATTERY, v * 10, "Min battery voltage"); });
    addNote(p, "Minimum voltage for compressor operation.");
    addHeader(p, "DANGER ZONE");
    addButton(
        p, LV_SYMBOL_WARNING " Factory reset",
        [] {
            if (!requireLink())
                return;
            confirm("Factory reset?", "Resets ALL settings and calibration to factory defaults.", "Continue", [] {
                confirm("Are you sure?", "The system will need to be calibrated again before presets work.", "Reset", [] {
                    toast("Resetting...", color::WARN, 6000);
                    sendSimple(Cmd::FactoryReset, 0, 0, 0, [](bool ok) {
                        toast(ok ? "Factory reset done. Run calibration." : "Factory reset failed", ok ? color::UP : color::ERR, 5000);
                        if (ok)
                            sendSimple(Cmd::SyncCalibration);
                    });
                });
            });
        },
        0x4A1E1E);
}

static void buildCalibration()
{
    Page *p = makePage("Calibration");
    p->onOpen = [] {
        if (connectedRunning())
            sendSimple(Cmd::SyncCalibration);
    };
    auto flag = [](uint32_t CalibrationFlags::*field) {
        return [field](char *b, size_t n) {
            const CalibrationFlags &c = g_snap.state.calibration;
            snprintf(b, n, "%s", !c.valid ? "--" : (c.*field == 1 ? LV_SYMBOL_OK " done" : LV_SYMBOL_CLOSE " needed"));
        };
    };
    addInfo(p, "Overall", [](char *b, size_t n) {
        const CalibrationFlags &c = g_snap.state.calibration;
        snprintf(b, n, "%s", !c.valid ? "--" : c.needsCalibration() ? "Needs calibration" : "Calibrated");
    });
    addInfo(p, "Accelerometer", flag(&CalibrationFlags::accel));
    addInfo(p, "Manifold mount", flag(&CalibrationFlags::accelMount));
    addInfo(p, "Pressure", flag(&CalibrationFlags::pressureAlg));
    addInfo(p, "Height limits", [](char *b, size_t n) {
        const CalibrationFlags &c = g_snap.state.calibration;
        snprintf(b, n, "%s", !c.valid ? "--" : c.pressureOnly ? "n/a" : c.heightLimit == 1 ? LV_SYMBOL_OK " done" : LV_SYMBOL_CLOSE " needed");
    });
    addInfo(p, "Height", [](char *b, size_t n) {
        const CalibrationFlags &c = g_snap.state.calibration;
        snprintf(b, n, "%s", !c.valid ? "--" : c.pressureOnly ? "n/a" : c.heightAlg == 1 ? LV_SYMBOL_OK " done" : LV_SYMBOL_CLOSE " needed");
    });
    addButton(p, LV_SYMBOL_SETTINGS " Run calibration wizard", [] {
        if (!requireLink())
            return;
        calibrationOpenQuestions();
    }, 0x163246);
    addNote(p, "Park on a level surface with the front wheels straight. The vehicle will raise and lower on its own during calibration.");
}

static const char *faultList(char *b, size_t n)
{
    const State &s = g_snap.state;
    if (!s.faultsValid)
    {
        snprintf(b, n, "No fault report yet");
        return b;
    }
    const EcuFaults &f = s.faults;
    b[0] = 0;
    auto add = [&](const char *t) {
        size_t l = strlen(b);
        snprintf(b + l, n - l, "%s%s", l ? "\n" : "", t);
    };
    static const char *corner[4] = {"LF", "RF", "LR", "RR"};
    char t[48];
    for (int c = 0; c < 4; c++)
    {
        if (f.heightSensorLimit >> c & 1) { snprintf(t, sizeof(t), "%s height sensor at limit", corner[c]); add(t); }
        if (f.heightSensorNotPresent >> c & 1) { snprintf(t, sizeof(t), "%s height sensor missing", corner[c]); add(t); }
        if (f.heightSensorRange >> c & 1) { snprintf(t, sizeof(t), "%s height sensor range", corner[c]); add(t); }
        if (f.pressureSensor >> c & 1) { snprintf(t, sizeof(t), "%s pressure sensor", corner[c]); add(t); }
        if (f.misc >> c & 1) { snprintf(t, sizeof(t), "%s leak detected", corner[c]); add(t); }
    }
    if (f.pressureSensor & 0x10) add("Tank pressure sensor");
    static const char *calNames[5] = {"Factory cal", "Height limit cal", "Pressure cal", "Height cal", "Accel cal"};
    for (int i = 0; i < 5; i++)
        if (f.calibration >> i & 1) { snprintf(t, sizeof(t), "%s missing", calNames[i]); add(t); }
    if (f.compressor & 1) add("Compressor freeze");
    if (f.compressor & 2) add("Compressor overrun");
    if (f.compressor & 4) add("Tank pressure low");
    if (f.power & 1) add("Invalid manifold mount");
    if (f.power & 2) add("High voltage");
    if (f.power & 4) add("Low voltage");
    if (f.power & 8) add("ECU over temperature");
    for (int i = 0; i < 6; i++)
        if (f.valve >> i & 1) { snprintf(t, sizeof(t), "Valve %d fault", i + 1); add(t); }
    if (f.misc & 0x10) add("Wireless module fault");
    if (f.misc & 0x20) add("Below minimum height");
    if (f.misc & 0x40) add("Version fault");
    if (!b[0])
        snprintf(b, n, LV_SYMBOL_OK " No faults");
    return b;
}

static bool adMode = false;

static void buildDiagnostics()
{
    Page *p = makePage("Diagnostics");
    diagnosticsPage = p;
    p->onLeave = [] {
        if (adMode)
        {
            adMode = false;
            sendSimple(Cmd::HeightAdMode, 0);
        }
    };
    addHeader(p, "FAULTS");
    addBlock(p, [](char *b, size_t n) { faultList(b, n); });
    addHeader(p, "ECU");
    addInfo(p, "Control mode", [](char *b, size_t n) {
        const State &s = g_snap.state;
        snprintf(b, n, "%s", s.statusValid ? modeName(s.status.controlMode) : "--");
    });
    addInfo(p, "Pri / sub mode", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.statusValid) snprintf(b, n, "%u / %u", s.status.activeMode, s.status.modeStep); else snprintf(b, n, "--");
    });
    addInfo(p, "Controller", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.statusValid) snprintf(b, n, "src %u%s", s.status.controlSource, s.haveControl ? " (this)" : ""); else snprintf(b, n, "--");
    });
    addInfo(p, "Vehicle", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (!s.accelValid) { snprintf(b, n, "--"); return; }
        snprintf(b, n, "%s%s", s.accel.isMoving == 1 ? "moving" : s.accel.isMoving == 0 ? "parked" : "?",
                 s.accel.isAccelerating == 1 ? ", accel" : "");
    });
    addInfo(p, "Accel x/y/z", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.accelValid) snprintf(b, n, "%u %u %u", s.accel.x, s.accel.y, s.accel.z); else snprintf(b, n, "--");
    });
    addInfo(p, "Outputs", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.ioValid) snprintf(b, n, "1:%s  2:%s", s.io.outputs[0] ? "on" : "off", s.io.outputs[1] ? "on" : "off"); else snprintf(b, n, "--");
    });
    addInfo(p, "5V / PCB / In1", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.analogValid) snprintf(b, n, "%u / %u / %u", s.analog.ext5vSense, s.analog.pcbTemperature, s.analog.input1); else snprintf(b, n, "--");
    });
    addHeader(p, "HEIGHT SENSORS (RAW A/D)");
    addSwitch(p, "Raw A/D stream", [] { return connectedRunning() ? (adMode ? 1 : 0) : -1; },
              [](bool v) {
                  adMode = v;
                  sendSimple(Cmd::HeightAdMode, v ? 1 : 0, 0, 0, [](bool ok) {
                      if (!ok) toast("Sensor tool not supported", color::ERR);
                  });
              });
    addInfo(p, "LF RF LR RR", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.heightAdValid) snprintf(b, n, "%u %u %u %u", s.heightAd[0], s.heightAd[1], s.heightAd[2], s.heightAd[3]); else snprintf(b, n, "--");
    });
    addInfo(p, "Inverted", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.sensorInvertedValid) snprintf(b, n, "%u %u %u %u", s.sensorInverted[0], s.sensorInverted[1], s.sensorInverted[2], s.sensorInverted[3]); else snprintf(b, n, "--");
    });
    addHeader(p, "LINK");
    addInfo(p, "Frames / errors", [](char *b, size_t n) {
        const State &s = g_snap.state;
        snprintf(b, n, "%lu / %lu", (unsigned long)s.framesRx, (unsigned long)s.parseErrors);
    });
    addInfo(p, "Request failures", [](char *b, size_t n) { snprintf(b, n, "%lu", (unsigned long)g_snap.state.requestFailures); });
}

#endif // !FLAVOR_DOWN

#ifdef FLAVOR_DOWN
// ---------------------------------------------------------------- DOWN manifold pages

static void downResult(bool ok, const char *what)
{
    char buf[48];
    snprintf(buf, sizeof(buf), ok ? "%s sent" : "%s refused", what);
    toast(buf, ok ? color::UP : color::ERR, 1800);
}

static void sendDown(Cmd cmd, uint8_t a, uint8_t b, int32_t value, const char *what)
{
    if (!requireLink())
        return;
    sendSimple(cmd, a, b, value, [what](bool ok) { downResult(ok, what); });
}

static int downSetting(std::function<int(const down::Settings &)> fn)
{
    return connectedRunning() && g_snap.down.settingsValid ? fn(g_snap.down.settings) : -1;
}

/** Four tap-to-cycle digits and a Set button. */
static void addPinEntry(Page *p)
{
    static uint8_t digits[4] = {};
    lv_obj_t *r = row(p, 48);
    for (int i = 0; i < 4; i++)
    {
        lv_obj_t *b = makeButton(r, "0", 34, 36, color::PANEL);
        lv_obj_align(b, LV_ALIGN_LEFT_MID, i * 38, 0);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        onClick(b, [i, l] {
            digits[i] = (uint8_t)((digits[i] + 1) % 10);
            char t[2] = {(char)('0' + digits[i]), 0};
            setText(l, t);
        });
    }
    lv_obj_t *set = makeButton(r, "Set PIN", 62, 36, color::ACCENT);
    lv_obj_align(set, LV_ALIGN_RIGHT_MID, 0, 0);
    onClick(set, [] {
        if (!requireLink())
            return;
        static char text[64];
        int pin = digits[0] * 1000 + digits[1] * 100 + digits[2] * 10 + digits[3];
        if (pin == 0)
        {
            toast("0000 means no PIN: use Clear PIN", color::WARN);
            return;
        }
        snprintf(text, sizeof(text), "Store PIN %u%u%u%u on the manifold?", digits[0], digits[1], digits[2], digits[3]);
        confirm("Set PIN?", text, "Set", [pin] { sendDown(Cmd::DownSetPin, 0, 0, pin, "PIN"); });
    });
}

static void buildDownManifold()
{
    Page *p = makePage("DOWN manifold");
    addHeader(p, "LOW-LYING");
    addButton(p, LV_SYMBOL_DOWN " Lie down now", [] {
        if (!requireLink() || !canControl())
            return;
        confirm("Lie down now?", "The manifold lowers the car all the way.", "Lower", [] {
            sendDown(Cmd::DownLieDown, 0, 0, 0, "Lie down");
        });
    }, 0x3A2A1E);
    addSwitch(p, "Drop when ignition off", [] { return downSetting([](const down::Settings &s) { return (int)s.dropOnIgnitionOff(); }); },
              [](bool v) { sendDown(Cmd::DownSetDropOnOff, v ? 1 : 0, 0, 0, "Drop setting"); });

    addHeader(p, "IGNITION");
    addChoice(p, "Ignition on goes to", "Nothing\nPreset 1\nPreset 2\nPreset 3\nPreset 4\nPreset 5",
              [] {
                  return downSetting([](const down::Settings &s) {
                      uint8_t g = s.ignitionGear();
                      return s.ignitionEnabled() && g >= 1 && g <= 5 ? (int)g : 0;
                  });
              },
              [](int v) {
                  // "Nothing" keeps the stored gear and clears the enable flag.
                  uint8_t gear = v > 0 ? (uint8_t)v : (g_snap.down.settingsValid ? g_snap.down.settings.ignitionGear() : 1);
                  if (gear < 1 || gear > 5)
                      gear = 1;
                  sendDown(Cmd::DownSetIgnition, v > 0 ? 1 : 0, gear, 0, "Ignition setting");
              });

    addHeader(p, "PRESETS ENABLED");
    for (uint8_t g = 1; g <= 5; g++)
    {
        static const char *names[] = {"", "Preset 1", "Preset 2", "Preset 3", "Preset 4", "Preset 5"};
        addSwitch(p, names[g], [g] { return downSetting([g](const down::Settings &s) { return (int)s.gearEnabled(g); }); },
                  [g](bool v) { sendDown(Cmd::DownSetGearEnabled, g, v ? 1 : 0, 0, "Preset setting"); });
    }
    addNote(p, "Not yet checked on a real module: if a switch shows the opposite of what the manifold does, "
               "please report it.");

    addHeader(p, "PIN");
    addInfo(p, "PIN on manifold", [](char *b, size_t n) {
        const down::Extra &x = g_snap.down;
        snprintf(b, n, "%s", !connectedRunning() || !x.pinKnown ? "--" : x.pinSet ? "set" : "none");
    });
    addPinEntry(p);
    addButton(p, "Clear PIN", [] {
        if (!requireLink())
            return;
        confirm("Clear PIN?", "Removes the PIN stored on the manifold.", "Clear",
                [] { sendDown(Cmd::DownSetPin, 0, 0, 0, "PIN"); });
    });
    addNote(p, "The PIN is used by phone apps for this manifold; this controller does not need it.");
}

static void buildDownDiagnostics()
{
    Page *p = makePage("Diagnostics");
    diagnosticsPage = p;
    addHeader(p, "LIVE");
    addInfo(p, "LF RF LR RR (psi)", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.pressureValid)
            snprintf(b, n, "%u %u %u %u", s.pressure[LF] / 10, s.pressure[RF] / 10, s.pressure[LR] / 10, s.pressure[RR] / 10);
        else
            snprintf(b, n, "--");
    });
    addInfo(p, "Tank (psi)", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (s.analogValid) snprintf(b, n, "%u", s.analog.tank / 10); else snprintf(b, n, "--");
    });
    addInfo(p, "Active preset", [](char *b, size_t n) {
        const State &s = g_snap.state;
        if (!s.statusValid) snprintf(b, n, "--");
        else if (s.status.controlMode == mode::PRESSURE_PRESET) snprintf(b, n, "%u", s.status.modeParam + 1);
        else snprintf(b, n, "none");
    });
    addHeader(p, "SETTINGS RECORD");
    addInfo(p, "Raw bytes", [](char *b, size_t n) {
        const down::Extra &x = g_snap.down;
        if (x.settingsValid)
            snprintf(b, n, "%02X %02X %02X %02X", x.settings.d[0], x.settings.d[1], x.settings.d[2], x.settings.d[3]);
        else
            snprintf(b, n, "--");
    });
    addInfo(p, "Presets read", [](char *b, size_t n) {
        const down::Extra &x = g_snap.down;
        int k = 0;
        for (bool v : x.presetKnown)
            k += v;
        snprintf(b, n, "%d of 5", k);
    });
    addHeader(p, "LINK");
    addInfo(p, "Frames / errors", [](char *b, size_t n) {
        const State &s = g_snap.state;
        snprintf(b, n, "%lu / %lu", (unsigned long)s.framesRx, (unsigned long)s.parseErrors);
    });
    addInfo(p, "Failed saves", [](char *b, size_t n) { snprintf(b, n, "%lu", (unsigned long)g_snap.state.requestFailures); });
}
#endif // FLAVOR_DOWN

static void buildManifoldLink()
{
    Page *p = makePage("Manifold");
    addInfo(p, "Status", [](char *b, size_t n) { snprintf(b, n, "%s", g_snap.linkText); });
    addInfo(p, "Address", [](char *b, size_t n) { snprintf(b, n, "%s", g_snap.peer[0] ? g_snap.peer : "--"); });
    addInfo(p, "Saved", [](char *b, size_t n) { snprintf(b, n, "%s", g_prefs.manifoldMac[0] ? g_prefs.manifoldMac : "(none)"); });
    addInfo(p, "Session", [](char *b, size_t n) {
        static const char *names[] = {"idle", "connecting", "rejected", "no reply", SYNC_TEXT, "in control"};
        snprintf(b, n, "%s", names[(int)g_snap.state.phase]);
    });
    addButton(p, LV_SYMBOL_REFRESH " Reconnect", [] { sendSimple(Cmd::Reconnect); });
    addButton(p, LV_SYMBOL_TRASH " Forget manifold", [] {
        confirm("Forget manifold?", "The controller will pair with the next manifold it finds.", "Forget", [] {
            sendSimple(Cmd::ForgetManifold);
            prefsSetManifoldMac("");
            g_prefs = prefsGet();
        });
    });
    addHeader(p, "MANIFOLDS FOUND");
    // A fixed pool of rows, filled from the latest scan.
    for (int i = 0; i < MAX_SCAN_RESULTS; i++)
    {
        lv_obj_t *b = makeButton(p->body, "", SCREEN_W - 12, 34);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        onClick(b, [i] {
            if (i >= g_snap.scanCount)
                return;
            static char mac[18];
            strlcpy(mac, g_snap.scan[i].mac, sizeof(mac));
            confirm("Pair with this manifold?", mac, "Pair", [] {
                Command c;
                c.cmd = Cmd::Pair;
                strlcpy(c.text, mac, sizeof(c.text));
                send(c);
                prefsSetManifoldMac(mac);
                g_prefs = prefsGet();
            });
        });
        p->updaters.push_back([b, l, i] {
            bool show = i < g_snap.scanCount;
            setVisible(b, show);
            if (show)
            {
                char t[64];
                snprintf(t, sizeof(t), "%s  %s  %ddBm", g_snap.scan[i].name, g_snap.scan[i].mac, g_snap.scan[i].rssi);
                setText(l, t);
            }
        });
    }
    addNote(p, SCAN_NOTE);
}

static void buildController()
{
    Page *p = makePage("Controller");
    addChoice(p, "Units", "PSI\nBAR", [] { return (int)g_prefs.units; },
              [](int v) {
                  prefsSetUnits((Units)v);
                  g_prefs = prefsGet();
              });
    // Brightness slider
    {
        lv_obj_t *r = row(p, 52);
        lv_obj_t *l = makeLabel(r, "Brightness", &lv_font_montserrat_14);
        lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_t *s = lv_slider_create(r);
        lv_slider_set_range(s, 5, 100);
        lv_obj_set_width(s, SCREEN_W - 50);
        lv_obj_align(s, LV_ALIGN_BOTTOM_MID, 0, -4);
        lv_slider_set_value(s, g_prefs.brightness, LV_ANIM_OFF);
        lv_obj_add_event_cb(
            s,
            [](lv_event_t *e) {
                lv_obj_t *sl = (lv_obj_t *)lv_event_get_target(e);
                uint8_t v = (uint8_t)lv_slider_get_value(sl);
                boardSetBacklight(v);
                if (lv_event_get_code(e) == LV_EVENT_RELEASED)
                {
                    prefsSetBrightness(v);
                    g_prefs = prefsGet();
                }
            },
            LV_EVENT_ALL, nullptr);
    }
    addChoice(p, "Dim screen", "Never\n30 s\n1 min\n2 min\n5 min",
              [] {
                  switch (g_prefs.dimSeconds) { case 0: return 0; case 30: return 1; case 60: return 2; case 120: return 3; default: return 4; }
              },
              [](int v) {
                  static const uint16_t secs[] = {0, 30, 60, 120, 300};
                  prefsSetDimSeconds(secs[v]);
                  g_prefs = prefsGet();
              });
    addSwitch(p, "Lock while driving", [] { return g_prefs.driveLock ? 1 : 0; },
              [](bool v) {
                  prefsSetDriveLock(v);
                  g_prefs = prefsGet();
              });
    addNote(p, "Refuses valve and preset control while the manifold reports the vehicle moving.");
    addSwitch(p, "BOOT button shortcuts", [] { return g_prefs.bootButton ? 1 : 0; },
              [](bool v) {
                  prefsSetBootButton(v);
                  g_prefs = prefsGet();
              });
    addNote(p, "Double-press and hold: all up. Long press: pick a preset (press again to step), loads after 1 s.");
#ifndef FLAVOR_DOWN // the DOWN module has no client authorisation
    addInfo(p, "Client ID", [](char *b, size_t n) { snprintf(b, n, "%s", g_prefs.clientId); });
    addButton(p, "New client ID", [] {
        confirm("New client ID?", "The manifold may need to authorise this controller again.", "Change", [] {
            prefsRegenerateClientId();
            g_prefs = prefsGet();
            sendSimple(Cmd::Reconnect);
        });
    });
#endif
}

static void buildAbout()
{
    Page *p = makePage("About");
    addInfo(p, "Manifold type", [](char *b, size_t n) { snprintf(b, n, "%s", MANIFOLD_TYPE); });
#ifndef FLAVOR_DOWN
    addInfo(p, "Serial", [](char *b, size_t n) { snprintf(b, n, "%s", g_snap.state.identityValid ? g_snap.state.serial : "--"); });
    addInfo(p, "MAC suffix", [](char *b, size_t n) { snprintf(b, n, "%s", g_snap.state.identityValid ? g_snap.state.macSuffix : "--"); });
    addInfo(p, "ECU firmware", [](char *b, size_t n) { snprintf(b, n, "%s", g_snap.state.versionsValid ? g_snap.state.ecuVersion : "--"); });
    addInfo(p, "ECU API", [](char *b, size_t n) {
        const State &s = g_snap.state;
        snprintf(b, n, "%s%s", s.versionsValid ? s.ecuApiVersion : "--", s.versionMismatch ? " " LV_SYMBOL_WARNING : "");
    });
    addInfo(p, "Display firmware", [](char *b, size_t n) { snprintf(b, n, "%s", g_snap.state.versionsValid ? g_snap.state.displayVersion : "--"); });
    addInfo(p, "Display API", [](char *b, size_t n) { snprintf(b, n, "%s", g_snap.state.versionsValid ? g_snap.state.displayApiVersion : "--"); });
#endif
    addInfo(p, "Controller battery", [](char *b, size_t n) {
        int pct = boardBatteryPercent();
        if (pct < 0) snprintf(b, n, "--"); else snprintf(b, n, "%d%%%s", pct, boardCharging() ? " (charging)" : "");
    });
    addBlock(p, [](char *b, size_t n) {
        snprintf(b, n, "%s", g_snap.simulated ? "SIMULATOR BUILD: not connected to a real manifold."
                                              : "baggd wireless controller. Unofficial: not affiliated with or endorsed by "
                                                NOT_AFFILIATED ". Use at your own risk.");
    });
}


// ---------------------------------------------------------------- game controllers (Bluepad32)

static void sendPadCommand(Cmd cmd, const char *mac)
{
    Command c;
    c.cmd = cmd;
    strlcpy(c.text, mac, sizeof(c.text));
    send(c);
}

static void padDetails(const GamepadInfo &g, char *b, size_t n)
{
    if (!g.connected)
    {
        snprintf(b, n, "%s\n%s  -  not connected", g.name, g.mac);
        return;
    }
    char batt[12] = "";
    if (g.battery)
        snprintf(batt, sizeof(batt), "  %d%%", g.battery * 100 / 255);
    snprintf(b, n, "%s\n" LV_SYMBOL_OK " connected%s  -  %s", g.name, batt, g.armed ? "armed" : "DISARMED");
}

static void buildGamepads()
{
    Page *p = makePage("Game controllers");
    addSwitch(p, "Gamepad control", [] { return g_prefs.gamepadEnabled ? 1 : 0; },
              [](bool v) {
                  prefsSetGamepadEnabled(v);
                  g_prefs = prefsGet();
              });

    // Pair / stop pairing, with a live countdown.
    lv_obj_t *pairBtn = addButton(p, "", [] {
        if (g_snap.pairingSecondsLeft)
        {
            sendSimple(Cmd::GamepadPair, 0, 0, 0);
            return;
        }
        if (g_snap.gamepadCount >= MAX_GAMEPADS)
        {
            toast("Controller list is full. Remove one first.", color::ERR);
            return;
        }
        sendSimple(Cmd::GamepadPair, 0, 0, 60);
        toast("Put the controller in pairing mode now", color::ACCENT, 4000);
    }, 0x163246);
    lv_obj_t *pairLabel = lv_obj_get_child(pairBtn, 0);
    p->updaters.push_back([pairBtn, pairLabel] {
        char t[48];
        if (g_snap.pairingSecondsLeft)
            snprintf(t, sizeof(t), LV_SYMBOL_STOP " Pairing... %u s (tap to stop)", g_snap.pairingSecondsLeft);
        else
            snprintf(t, sizeof(t), LV_SYMBOL_PLUS " Pair new controller");
        setText(pairLabel, t);
        lv_obj_set_style_bg_color(pairBtn, hex(g_snap.pairingSecondsLeft ? 0x4A3A10 : 0x163246), 0);
    });

    addHeader(p, "PAIRED CONTROLLERS");
    lv_obj_t *empty = makeLabel(p->body, "No controllers paired yet.", &lv_font_montserrat_12, color::MUTED);
    p->updaters.push_back([empty] { setVisible(empty, g_snap.gamepadCount == 0); });
    for (int i = 0; i < MAX_GAMEPADS; i++)
    {
        lv_obj_t *b = makeButton(p->body, "", SCREEN_W - 12, 46);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_set_width(l, SCREEN_W - 32);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_12, 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        onClick(b, [i] {
            if (i >= g_snap.gamepadCount)
                return;
            static GamepadInfo g;
            g = g_snap.gamepads[i];
            static char text[96];
            padDetails(g, text, sizeof(text));
            if (g.connected)
            {
                static const char *labels[] = {"Disconnect", "Remove"};
                actionSheet(g.name, text, labels, 2, [](int pick) {
                    if (pick == 0)
                        sendPadCommand(Cmd::GamepadDisconnect, g.mac);
                    else
                        confirm("Remove controller?", "It must be paired again before it can reconnect.", "Remove",
                                [] { sendPadCommand(Cmd::GamepadRemove, g.mac); });
                });
            }
            else
            {
                static const char *labels[] = {"Remove"};
                actionSheet(g.name, text, labels, 1, [](int) {
                    confirm("Remove controller?", "It must be paired again before it can reconnect.", "Remove",
                            [] { sendPadCommand(Cmd::GamepadRemove, g.mac); });
                });
            }
        });
        p->updaters.push_back([b, l, i] {
            bool show = i < g_snap.gamepadCount;
            setVisible(b, show);
            if (!show)
                return;
            const GamepadInfo &g = g_snap.gamepads[i];
            char t[96];
            padDetails(g, t, sizeof(t));
            setText(l, t);
            lv_obj_set_style_border_color(b, hex(g.connected ? (g.armed ? color::UP : color::WARN) : color::LINE), 0);
        });
    }
    addButton(p, LV_SYMBOL_CLOSE " Disconnect all", [] { sendSimple(Cmd::GamepadDisconnectAll); });
    addButton(p, LV_SYMBOL_TRASH " Forget all controllers", [] {
        confirm("Forget all controllers?", "Every controller must be paired again.", "Forget",
                [] { sendSimple(Cmd::GamepadForgetAll); });
    });
    addHeader(p, "CONTROLS");
    addNote(p, "Left stick: left/right = driver side up/down, up/down = front up/down.\n"
               "Right stick: right/left = passenger side up/down, up/down = rear up/down.\n"
               "Hold B: left stick works the rear/passenger side (single-stick pads).\n"
               "L1 + R1: arm / disarm.   Home button: disconnect.\n"
               "Hold R2 + D-pad down/left/up/right = presets 1-4, R2 + Y = preset 5.");
    addNote(p, "Low-energy wireless gamepads only: Xbox Series X|S / One with current firmware, "
               "Stadia, Steam, Switch 2 Pro / Joy-Con. PlayStation, Wii, 8BitDo and Switch Pro "
               "controllers can't connect. Up to 4 paired, 3 connected at once.");
}

// ---------------------------------------------------------------- root menu

void settingsCreate(lv_obj_t *parent)
{
    contentParent = parent;
    menu = lv_obj_create(parent);
    lv_obj_remove_style_all(menu);
    lv_obj_set_size(menu, SCREEN_W, CONTENT_H);
    lv_obj_set_flex_flow(menu, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(menu, 6, 0);
    lv_obj_set_style_pad_row(menu, 4, 0);
    lv_obj_set_scroll_dir(menu, LV_DIR_VER);

    struct Entry
    {
        const char *icon;
        int page;
    };
#ifdef FLAVOR_DOWN
    buildDownManifold();
    buildDownDiagnostics();
    buildManifoldLink();
    buildGamepads();
    buildController();
    buildAbout();
    static const Entry entries[] = {{LV_SYMBOL_SETTINGS, 0}, {LV_SYMBOL_WARNING, 1}, {SYMBOL_LINK, 2},
                                    {LV_SYMBOL_KEYBOARD, 3}, {LV_SYMBOL_HOME, 4},    {LV_SYMBOL_LIST, 5}};
#else
    buildOperation();
    buildDisplay();
    buildCompressor();
    buildSetup();
    buildCalibration();
    buildDiagnostics();
    buildManifoldLink();
    buildGamepads();
    buildController();
    buildAbout();
    static const Entry entries[] = {
        {LV_SYMBOL_SHUFFLE, 0}, {LV_SYMBOL_IMAGE, 1}, {LV_SYMBOL_CHARGE, 2}, {LV_SYMBOL_SETTINGS, 3},
        {LV_SYMBOL_EDIT, 4},    {LV_SYMBOL_WARNING, 5}, {SYMBOL_LINK, 6}, {LV_SYMBOL_KEYBOARD, 7},
        {LV_SYMBOL_HOME, 8},    {LV_SYMBOL_LIST, 9}};
#endif
    for (const Entry &e : entries)
    {
        Page *pg = pages[e.page];
        char text[48];
        snprintf(text, sizeof(text), "%s   %s", e.icon, pg->title);
        lv_obj_t *b = makeButton(menu, text, SCREEN_W - 12, 34);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
        onClick(b, [pg] { showPage(pg); });
    }
}

void settingsUpdate()
{
    if (current)
        for (auto &u : current->updaters)
            u();
}

void settingsLeave()
{
    showPage(nullptr);
}

void settingsOpenDiagnostics()
{
    showPage(diagnosticsPage);
}
