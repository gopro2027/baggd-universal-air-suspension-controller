// Home: live corner pressures/heights and hold-to-run valve control.
#include "screens.h"
#include "ui_common.h"


#include "mlink_protocol.h"

using namespace mlink;

namespace
{
struct Tile
{
    lv_obj_t *panel;
    lv_obj_t *value;
    lv_obj_t *unit;
    lv_obj_t *sub;
    lv_obj_t *bar;
    lv_obj_t *barFill;
    lv_obj_t *target;
};
Tile tiles[4];
lv_obj_t *modeLabel;
lv_obj_t *offline;

constexpr int TILE_W = 113;
constexpr int TILE_H = 88;
constexpr int BAR_H = TILE_H - 14;
} // namespace

// ---------------------------------------------------------------- manual control

static uint8_t heldMask = 0;

bool manualPress(uint8_t mask, uint8_t dir, bool longPress)
{
    if (!longPress && !canControl())
        return false;
    uint8_t d = dir;
    if (longPress)
        d = dir == direction::UP ? direction::FULL_UP : direction::FULL_DOWN;
    // Refuse mixing raise and lower locally too, so the button doesn't light up.
    if (!longPress && heldMask && direction::isUp(g_snap.state.direction) != direction::isUp(dir) &&
        g_snap.state.direction != direction::NONE)
    {
        toast("Release the other button first", color::WARN);
        return false;
    }
    heldMask |= mask;
    sendSimple(Cmd::Manual, mask, d, 0, [d](bool ok) {
        if (!ok && d <= direction::DOWN)
            toast("Manifold refused the command", color::ERR);
    });
    return true;
}

void manualRelease(uint8_t mask)
{
    heldMask &= ~mask;
    sendSimple(Cmd::ManualRelease, mask);
}

void manualReleaseAll()
{
    heldMask = 0;
    sendSimple(Cmd::ReleaseAll);
}

// ---------------------------------------------------------------- layout

static void makeTile(lv_obj_t *parent, int idx, const char *name, int x, int y)
{
    Tile &t = tiles[idx];
    t.panel = makePanel(parent, TILE_W, TILE_H);
    lv_obj_set_pos(t.panel, x, y);
    lv_obj_set_style_pad_all(t.panel, 5, 0);

    // level bar on the left
    t.bar = lv_obj_create(t.panel);
    lv_obj_remove_style_all(t.bar);
    lv_obj_set_size(t.bar, 6, BAR_H);
    lv_obj_set_pos(t.bar, 0, 1);
    lv_obj_set_style_bg_color(t.bar, hex(0x0B0F14), 0);
    lv_obj_set_style_bg_opa(t.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(t.bar, 3, 0);
    t.barFill = lv_obj_create(t.bar);
    lv_obj_remove_style_all(t.barFill);
    lv_obj_set_size(t.barFill, 6, 0);
    lv_obj_align(t.barFill, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(t.barFill, hex(color::ACCENT), 0);
    lv_obj_set_style_bg_opa(t.barFill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(t.barFill, 3, 0);
    t.target = lv_obj_create(t.panel);
    lv_obj_remove_style_all(t.target);
    lv_obj_set_size(t.target, 10, 2);
    lv_obj_set_style_bg_color(t.target, hex(color::WARN), 0);
    lv_obj_set_style_bg_opa(t.target, LV_OPA_COVER, 0);
    setVisible(t.target, false);

    lv_obj_t *n = makeLabel(t.panel, name, &lv_font_montserrat_12, color::MUTED);
    lv_obj_set_pos(n, 12, 0);
    t.value = makeLabel(t.panel, "--", &lv_font_montserrat_28);
    lv_obj_set_pos(t.value, 12, 16);
    t.unit = makeLabel(t.panel, "psi", &lv_font_montserrat_12, color::MUTED);
    lv_obj_set_pos(t.unit, 12, 48);
    t.sub = makeLabel(t.panel, "", &lv_font_montserrat_12, color::MUTED);
    lv_obj_set_width(t.sub, TILE_W - 10 - 12 - 42);
    lv_label_set_long_mode(t.sub, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(t.sub, 12, 62);

    uint8_t mask = 1 << idx;
    lv_obj_t *up = makeHoldButton(
        t.panel, LV_SYMBOL_UP, 40, 38, color::UP, [mask](bool lp) { return manualPress(mask, direction::UP, lp); },
        [mask] { manualRelease(mask); });
    lv_obj_align(up, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_t *down = makeHoldButton(
        t.panel, LV_SYMBOL_DOWN, 40, 38, color::DOWN, [mask](bool lp) { return manualPress(mask, direction::DOWN, lp); },
        [mask] { manualRelease(mask); });
    lv_obj_align(down, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

static void makeGroup(lv_obj_t *parent, const char *name, uint8_t mask, int x, int y)
{
    lv_obj_t *p = makePanel(parent, 74, 62);
    lv_obj_set_pos(p, x, y);
    lv_obj_set_style_pad_all(p, 4, 0);
    lv_obj_t *l = makeLabel(p, name, &lv_font_montserrat_12, color::MUTED);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, -2);
    lv_obj_t *up = makeHoldButton(
        p, LV_SYMBOL_UP, 31, 38, color::UP, [mask](bool lp) { return manualPress(mask, direction::UP, lp); },
        [mask] { manualRelease(mask); });
    lv_obj_align(up, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_t *down = makeHoldButton(
        p, LV_SYMBOL_DOWN, 31, 38, color::DOWN, [mask](bool lp) { return manualPress(mask, direction::DOWN, lp); },
        [mask] { manualRelease(mask); });
    lv_obj_align(down, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

void homeCreate(lv_obj_t *parent)
{
    const int x0 = 5, x1 = 5 + TILE_W + 4;
    makeTile(parent, LF, "LF", x0, 4);
    makeTile(parent, RF, "RF", x1, 4);
    makeTile(parent, LR, "LR", x0, 4 + TILE_H + 4);
    makeTile(parent, RR, "RR", x1, 4 + TILE_H + 4);

    int gy = 4 + 2 * (TILE_H + 4);
    makeGroup(parent, "FRONT", CORNER_MASK_FRONT, 5, gy);
    makeGroup(parent, "REAR", CORNER_MASK_REAR, 83, gy);
    makeGroup(parent, "ALL", CORNER_MASK_ALL, 161, gy);

    modeLabel = makeLabel(parent, "", &lv_font_montserrat_10, color::MUTED);
    lv_obj_align(modeLabel, LV_ALIGN_BOTTOM_MID, 0, 0);
    setVisible(modeLabel, false);

    offline = makeLabel(parent, "", &lv_font_montserrat_14, color::WARN);
    lv_obj_set_width(offline, SCREEN_W - 20);
    lv_label_set_long_mode(offline, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(offline, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(offline, hex(color::PANEL2), 0);
    lv_obj_set_style_bg_opa(offline, LV_OPA_90, 0);
    lv_obj_set_style_pad_all(offline, 8, 0);
    lv_obj_set_style_radius(offline, 8, 0);
    lv_obj_align(offline, LV_ALIGN_CENTER, 0, 0);
}

// ---------------------------------------------------------------- update

static int levelPx(uint16_t v, uint16_t full)
{
    long px = (long)v * BAR_H / full;
    return px < 0 ? 0 : px > BAR_H ? BAR_H : (int)px;
}

void homeUpdate()
{
    const State &s = g_snap.state;
    bool pressureMode = s.pressureMode();
    char buf[24];

    for (int c = 0; c < 4; c++)
    {
        Tile &t = tiles[c];
        if (s.pressureValid)
            fmtPressure(buf, sizeof(buf), s.pressureFiltered[c] ? s.pressureFiltered[c] : s.pressure[c]);
        else
            strcpy(buf, "--");
        setText(t.value, buf);
        setText(t.unit, unitLabel());
        if (s.heightValid && !pressureMode)
        {
            char h[8];
            fmtHeight(h, sizeof(h), s.height[c]);
            snprintf(buf, sizeof(buf), "Ht %s", h);
        }
        else if (s.heightValid && s.height[c])
        {
            char h[8];
            fmtHeight(h, sizeof(h), s.height[c]);
            snprintf(buf, sizeof(buf), "Ht %s", h);
        }
        else
            buf[0] = 0;
        setText(t.sub, buf);

        // Bar shows the controlled quantity: height (0-1000) or pressure (0-150 psi).
        uint16_t full = pressureMode ? 1500 : 1000;
        uint16_t level = pressureMode ? s.pressure[c] : s.height[c];
        bool valid = pressureMode ? s.pressureValid : s.heightValid;
        lv_obj_set_height(t.barFill, valid ? levelPx(level, full) : 0);
        bool tv = pressureMode ? s.targetPressureValid : s.targetHeightValid;
        uint16_t target = pressureMode ? s.targetPressure[c] : s.targetHeight[c];
        setVisible(t.target, tv);
        if (tv)
            lv_obj_set_pos(t.target, -2, 1 + BAR_H - levelPx(target, full) - 1);

        bool open = (s.springs >> c) & 1;
        lv_obj_set_style_border_color(
            t.panel, hex(open ? (direction::isUp(s.direction) ? color::UP : color::DOWN) : color::LINE), 0);
    }

    // Connection overlay
    const char *msg = nullptr;
    static char text[80];
    if (g_snap.link != LinkState::Connected)
    {
        snprintf(text, sizeof(text), SYMBOL_LINK " %s", g_snap.linkText);
        msg = text;
    }
    else
    {
        switch (s.phase)
        {
        case LinkPhase::Connecting: msg = "Connecting to manifold..."; break;
        case LinkPhase::Rejected: msg = "Manifold rejected this controller. It may need to be put in pairing mode."; break;
        case LinkPhase::NoReply: msg = "Manifold did not answer. Retrying..."; break;
        case LinkPhase::Sync:
#ifdef FLAVOR_DOWN
            msg = "Waiting for manifold data...";
#else
            msg = s.calibrationInProgress ? nullptr : "Taking control...";
#endif
            break;
        default: break;
        }
    }
    setVisible(offline, msg != nullptr);
    if (msg)
    {
        setText(offline, msg);
        lv_obj_move_foreground(offline);
    }
}
