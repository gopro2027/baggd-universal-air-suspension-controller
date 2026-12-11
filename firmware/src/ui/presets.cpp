// Presets: recall the manifold's 5 height/pressure presets, or save the current ride into one.
#include "screens.h"
#include "ui_common.h"

#include "mlink_protocol.h"

using namespace mlink;

namespace
{
lv_obj_t *title;
lv_obj_t *buttons[5];
lv_obj_t *nums[5];
lv_obj_t *values[5];
lv_obj_t *saveBtn;
lv_obj_t *saveLabel;
lv_obj_t *hint;
bool saveMode = false;
bool busy = false;
} // namespace

static void setSaveMode(bool on)
{
    saveMode = on;
    setText(saveLabel, on ? "Cancel" : LV_SYMBOL_SAVE " Save current ride");
    setText(hint, "");
    setText(title, on ? "Tap the preset to overwrite" : "Presets");
    lv_obj_set_style_text_color(title, hex(on ? color::WARN : color::MUTED), 0);
}

/** DOWN: a preset can only be used once the manifold has reported what it holds. */
static bool presetKnown(int i)
{
#ifdef FLAVOR_DOWN
    return g_snap.down.presetKnown[i];
#else
    (void)i;
    return true;
#endif
}

static bool calibrationBlocks()
{
    const State &s = g_snap.state;
    if (s.calibration.valid && s.calibration.needsCalibration())
    {
        toast("Calibrate the system first", color::ERR);
        return true;
    }
    return false;
}

static void onPreset(int i)
{
    if (busy)
        return;
    if (!canControl() || calibrationBlocks())
        return;
    const State &s = g_snap.state;
    bool pressure = s.pressureMode();

    if (!saveMode)
    {
        if (!presetKnown(i))
        {
            toast("Preset not read from the manifold yet", color::ERR);
            return;
        }
        auto recall = [i] {
            sendSimple(Cmd::RecallPreset, (uint8_t)i, 0, 0, [i](bool ok) {
                char buf[32];
                snprintf(buf, sizeof(buf), ok ? "Preset %d" : "Preset %d refused", i + 1);
                toast(buf, ok ? color::UP : color::ERR, 1500);
            });
        };
        recall();
        return;
    }

    const uint16_t *cur = pressure ? s.pressure : s.height;
    if (!(pressure ? s.pressureValid : s.heightValid))
    {
        toast("No live values yet", color::ERR);
        return;
    }
    static char text[96];
    char a[8], b[8], c[8], d[8];
    if (pressure)
    {
        fmtPressure(a, 8, cur[0]);
        fmtPressure(b, 8, cur[1]);
        fmtPressure(c, 8, cur[2]);
        fmtPressure(d, 8, cur[3]);
    }
    else
    {
        fmtHeight(a, 8, cur[0]);
        fmtHeight(b, 8, cur[1]);
        fmtHeight(c, 8, cur[2]);
        fmtHeight(d, 8, cur[3]);
    }
    snprintf(text, sizeof(text), "LF %s  RF %s\nLR %s  RR %s", a, b, c, d);
    static char t[32];
    snprintf(t, sizeof(t), "Save to preset %d?", i + 1);
#ifdef FLAVOR_DOWN
    {
        size_t used = strlen(text);
        snprintf(text + used, sizeof(text) - used, "\nOverwrites the preset stored on the manifold.");
    }
#endif
    Command cmd;
    cmd.cmd = Cmd::SavePreset;
    cmd.a = (uint8_t)i;
    cmd.b = pressure ? 1 : 0;
    memcpy(cmd.values, cur, sizeof(cmd.values));
    confirm(t, text, "Save", [cmd] {
        busy = true;
        setText(hint, "Saving...");
        send(cmd, [](bool ok) {
            busy = false;
            setSaveMode(false);
            toast(ok ? "Preset saved" : "Saving the preset failed", ok ? color::UP : color::ERR);
        });
    });
}

void presetsCreate(lv_obj_t *parent)
{
    title = makeLabel(parent, "Presets", &lv_font_montserrat_14, color::MUTED);
    lv_obj_set_pos(title, 10, 4);

    for (int i = 0; i < 5; i++)
    {
        lv_obj_t *b = lv_button_create(parent);
        buttons[i] = b;
        lv_obj_set_size(b, SCREEN_W - 16, 34);
        lv_obj_set_pos(b, 8, 22 + i * 38);
        lv_obj_set_style_bg_color(b, hex(color::PANEL2), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_border_color(b, hex(color::LINE), 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_pad_hor(b, 10, 0);
        char n[4];
        snprintf(n, sizeof(n), "%d", i + 1);
        nums[i] = makeLabel(b, n, &lv_font_montserrat_20);
        lv_obj_align(nums[i], LV_ALIGN_LEFT_MID, 0, 0);
        values[i] = makeLabel(b, "--", &lv_font_montserrat_14, color::MUTED);
        lv_obj_align(values[i], LV_ALIGN_RIGHT_MID, 0, 0);
        onClick(b, [i] { onPreset(i); });
    }

    saveBtn = makeButton(parent, "", SCREEN_W - 16, 30);
    lv_obj_set_pos(saveBtn, 8, 22 + 5 * 38 + 2);
    saveLabel = lv_obj_get_child(saveBtn, 0);
    onClick(saveBtn, [] {
        if (busy)
            return;
        if (!saveMode && (!canControl() || calibrationBlocks()))
            return;
        setSaveMode(!saveMode);
    });
    hint = makeLabel(parent, "", &lv_font_montserrat_12, color::WARN);
    lv_obj_align(hint, LV_ALIGN_TOP_RIGHT, -10, 5);
    setSaveMode(false);
}

void presetsLeave()
{
    if (!busy)
        setSaveMode(false);
}

void presetsUpdate()
{
    const State &s = g_snap.state;
    bool pressure = s.pressureMode();
    if (!saveMode)
        setText(title, pressure ? "Pressure presets" : "Height presets");
    const Presets &p = pressure ? s.pressurePresets : s.heightPresets;
    int active = -1;
    if (s.statusValid && (s.status.controlMode == mode::HEIGHT_PRESET || s.status.controlMode == mode::PRESSURE_PRESET))
        active = s.status.modeParam;

    for (int i = 0; i < 5; i++)
    {
        char buf[40];
        if (!p.valid || !presetKnown(i))
            strcpy(buf, connectedRunning() ? "loading..." : "--");
        else if (pressure)
        {
            char f[8], r[8];
            fmtPressure(f, 8, (p.v[i][0] + p.v[i][1]) / 2);
            fmtPressure(r, 8, (p.v[i][2] + p.v[i][3]) / 2);
            snprintf(buf, sizeof(buf), "F %s  R %s %s", f, r, unitLabel());
        }
        else
        {
            char f[8], r[8];
            fmtHeight(f, 8, (p.v[i][0] + p.v[i][1]) / 2);
            fmtHeight(r, 8, (p.v[i][2] + p.v[i][3]) / 2);
            snprintf(buf, sizeof(buf), "F %s  R %s", f, r);
        }
        setText(values[i], buf);
        bool on = i == active && !saveMode;
        lv_obj_set_style_border_color(buttons[i], hex(saveMode ? color::WARN : on ? color::ACCENT : color::LINE), 0);
        lv_obj_set_style_border_width(buttons[i], on || saveMode ? 2 : 1, 0);
        lv_obj_set_style_bg_color(buttons[i], hex(on ? 0x163246 : color::PANEL2), 0);
    }
}
