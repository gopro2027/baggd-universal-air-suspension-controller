// Shared UI plumbing: theme, widget helpers, toasts/dialogs, command helpers, formatting.
// Everything here runs on the LVGL (Arduino loop) task only.
#pragma once

#include <Arduino.h>
#include <lvgl.h>

#include <functional>

#include "app/bridge.h"
#include "app/prefs.h"

// ---------------------------------------------------------------- layout (240x320 portrait)

constexpr int SCREEN_W = 240;
constexpr int SCREEN_H = 320;
constexpr int STATUS_H = 22;
constexpr int NAV_H = 44;
constexpr int CONTENT_H = SCREEN_H - STATUS_H - NAV_H;

// ---------------------------------------------------------------- theme

namespace color
{
constexpr uint32_t BG = 0x0E1116;
constexpr uint32_t PANEL = 0x171C23;
constexpr uint32_t PANEL2 = 0x1F2630;
constexpr uint32_t LINE = 0x2B3440;
constexpr uint32_t TEXT = 0xE8EDF3;
constexpr uint32_t MUTED = 0x8B96A5;
constexpr uint32_t ACCENT = 0x3FB6FF;
constexpr uint32_t UP = 0x3DDC97;
constexpr uint32_t DOWN = 0xFF8A4C;
constexpr uint32_t WARN = 0xF5C451;
constexpr uint32_t ERR = 0xFF6B6B;
} // namespace color

inline lv_color_t hex(uint32_t c) { return lv_color_hex(c); }

/** Manifold-link glyph: a generic wireless-signal icon (no radio brand names or logos on screen). */
#define SYMBOL_LINK LV_SYMBOL_WIFI

// ---------------------------------------------------------------- state shared by screens

/** The UI's copy of the latest BLE-task snapshot (refreshed by uiLoop). */
extern Snapshot g_snap;
/** Cached controller prefs (refreshed when changed through the Controller page). */
extern ControllerPrefs g_prefs;

// ---------------------------------------------------------------- widgets

lv_obj_t *makePanel(lv_obj_t *parent, int w, int h);
lv_obj_t *makeLabel(lv_obj_t *parent, const char *text, const lv_font_t *font = &lv_font_montserrat_14,
                    uint32_t textColor = color::TEXT);
lv_obj_t *makeButton(lv_obj_t *parent, const char *text, int w, int h, uint32_t bg = color::PANEL2,
                     const lv_font_t *font = &lv_font_montserrat_14);
void onClick(lv_obj_t *obj, std::function<void()> fn);
/** Press-and-hold valve button: onPress returns false to refuse; onRelease on release/lost. */
lv_obj_t *makeHoldButton(lv_obj_t *parent, const char *symbol, int w, int h, uint32_t activeColor,
                         std::function<bool(bool longPress)> onPress, std::function<void()> onRelease);
void setVisible(lv_obj_t *obj, bool visible);
void setText(lv_obj_t *label, const char *text); // only touches LVGL when the text changed

// ---------------------------------------------------------------- dialogs

void toast(const char *text, uint32_t c = color::ACCENT, uint32_t ms = 2500);
void confirm(const char *title, const char *text, const char *yes, std::function<void()> onYes,
             const char *no = "Cancel", std::function<void()> onNo = nullptr);
void alertBox(const char *title, const char *text);
/** Dialog with up to 3 action buttons plus a close (X) button; onPick gets the button index. */
void actionSheet(const char *title, const char *text, const char *const *labels, int count,
                 std::function<void(int)> onPick);

// ---------------------------------------------------------------- commands

/** Send a command; if done is set it is called on the UI task with the result. */
void send(Command c, std::function<void(bool ok)> done = nullptr);
void sendSimple(Cmd cmd, uint8_t a = 0, uint8_t b = 0, int32_t value = 0, std::function<void(bool)> done = nullptr);
/** Dispatches pending results; called from uiLoop. */
void pumpResults();
/** True if valves/presets may be operated; otherwise shows why and returns false. */
bool canControl();

// ---------------------------------------------------------------- formatting

/** raw 0.1 psi -> "145" or "10.0" depending on units. */
void fmtPressure(char *out, size_t n, uint16_t raw);
const char *unitLabel();
/** raw 0.1 % -> "48%" */
void fmtHeight(char *out, size_t n, uint16_t raw);
bool connectedRunning();
