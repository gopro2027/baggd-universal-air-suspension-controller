// Host UI preview: runs the real controller UI (src/ui) and BLE-task logic (src/link) against the
// simulated manifold, renders with LVGL into an offscreen 240x320 framebuffer, drives it with
// scripted touches and writes a screenshot per step.
//
//   pio run -e ui_preview
//   .pio/build/ui_preview/program.exe <out_dir>     then: python tools/ui_preview/to_png.py <out_dir>
#include <Arduino.h>
#include <lvgl.h>

#include <string>
#include <vector>

#include "link/link.h"
#include "link/link_task.h"
#include "ui/ui.h"

static uint32_t g_now = 0;
uint32_t millis() { return g_now; }

static uint16_t fb[240 * 320];
static lv_point_t touchPoint = {0, 0};
static bool touchDown = false;
static std::string outDir = ".";
static int shotIndex = 0;

static void flush(lv_display_t *disp, const lv_area_t *a, uint8_t *px)
{
    const uint16_t *src = (const uint16_t *)px;
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++)
            fb[y * 240 + x] = *src++;
    lv_display_flush_ready(disp);
}

static void readTouch(lv_indev_t *, lv_indev_data_t *data)
{
    data->point = touchPoint;
    data->state = touchDown ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/** Advance virtual time, running the BLE-task step and the UI loop like the firmware does. */
static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 5)
    {
        g_now += 5;
        lv_tick_inc(5);
        if (g_now % 10 == 0)
            linkStep(g_now);
        uiLoop(g_now);
        lv_timer_handler();
    }
}

static void shot(const char *name)
{
    lv_refr_now(nullptr);
    char path[512];
    snprintf(path, sizeof(path), "%s/%02d_%s.ppm", outDir.c_str(), ++shotIndex, name);
    FILE *f = fopen(path, "wb");
    if (!f)
    {
        printf("cannot write %s\n", path);
        return;
    }
    fprintf(f, "P6\n240 320\n255\n");
    for (int i = 0; i < 240 * 320; i++)
    {
        uint16_t c = fb[i];
        uint8_t rgb[3] = {(uint8_t)(((c >> 11) & 0x1F) * 255 / 31), (uint8_t)(((c >> 5) & 0x3F) * 255 / 63),
                          (uint8_t)((c & 0x1F) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("shot %s\n", path);
}

// ---------------------------------------------------------------- widget lookup

static const char *objText(lv_obj_t *o)
{
    if (lv_obj_check_type(o, &lv_label_class))
        return lv_label_get_text(o);
    if (lv_obj_check_type(o, &lv_checkbox_class))
        return lv_checkbox_get_text(o);
    return nullptr;
}

static void collect(lv_obj_t *o, const char *text, std::vector<lv_obj_t *> &out)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        return;
    const char *t = objText(o);
    if (t && strstr(t, text))
        out.push_back(o);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
        collect(lv_obj_get_child(o, i), text, out);
}

static bool visibleChain(lv_obj_t *o)
{
    for (; o; o = lv_obj_get_parent(o))
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
            return false;
    return true;
}

/** Text with leading LVGL symbol glyphs and spaces stripped, for exact matching. */
static std::string plain(const char *t)
{
    std::string s(t);
    size_t i = 0;
    while (i < s.size() && ((unsigned char)s[i] >= 0x80 || s[i] == ' '))
        i++;
    return s.substr(i);
}

/** nth visible object whose text contains `text` (exact matches first), top layer first. */
static lv_obj_t *find(const char *text, int nth = 0)
{
    std::vector<lv_obj_t *> all;
    collect(lv_layer_top(), text, all);
    collect(lv_screen_active(), text, all);
    std::vector<lv_obj_t *> exact, vis;
    for (auto *o : all)
        if (visibleChain(o))
        {
            if (plain(objText(o)) == text)
                exact.push_back(o);
            vis.push_back(o);
        }
    if (!exact.empty() && nth < (int)exact.size())
        return exact[nth];
    if (nth < (int)vis.size())
        return vis[nth];
    printf("!! widget not found: '%s' #%d\n", text, nth);
    return nullptr;
}

static lv_point_t centerOf(lv_obj_t *o)
{
    while (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE))
        o = lv_obj_get_parent(o);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

static void pressAt(lv_point_t p, uint32_t holdMs)
{
    touchPoint = p;
    touchDown = true;
    run(holdMs);
    touchDown = false;
    run(150);
}

static bool tap(const char *text, int nth = 0)
{
    lv_obj_t *o = find(text, nth);
    if (!o)
        return false;
    lv_obj_scroll_to_view_recursive(o, LV_ANIM_OFF);
    run(20);
    pressAt(centerOf(o), 80);
    return true;
}

static void tapXY(int x, int y) { pressAt({x, y}, 80); }

/** Press and hold, taking a screenshot in the middle. */
static void holdAndShoot(const char *text, int nth, uint32_t ms, const char *name)
{
    lv_obj_t *o = find(text, nth);
    if (!o)
        return;
    touchPoint = centerOf(o);
    touchDown = true;
    run(ms);
    shot(name);
    touchDown = false;
    run(200);
}

static void settingsPage(const char *entry, const char *name)
{
    tap(entry);
    run(1500);
    shot(name);
    tap(LV_SYMBOL_LEFT);
}

static bool waitFor(const char *text, uint32_t timeoutMs)
{
    for (uint32_t t = 0; t < timeoutMs; t += 100)
    {
        std::vector<lv_obj_t *> all;
        collect(lv_layer_top(), text, all);
        collect(lv_screen_active(), text, all);
        for (auto *o : all)
            if (visibleChain(o))
                return true;
        run(100);
    }
    printf("!! timed out waiting for '%s'\n", text);
    return false;
}

// ---------------------------------------------------------------- scenario

/** The simulator, but reporting itself as a real link, so `--clean` shots look like a real device. */
class CleanLink : public Link
{
public:
    explicit CleanLink(Link *inner) : in_(inner) {}
    void begin() override { in_->begin(); }
    void poll(uint32_t nowMs) override { in_->poll(nowMs); }
    bool connected() const override { return in_->connected(); }
    void write(const uint8_t *d, size_t n) override { in_->write(d, n); }
    size_t read(uint8_t *out, size_t max) override { return in_->read(out, max); }
    void disconnect(uint32_t backoffMs) override { in_->disconnect(backoffMs); }
    void pair(const char *mac) override { in_->pair(mac); }
    void forget() override { in_->forget(); }
    LinkState state() const override { return in_->state(); }
    const char *statusText() const override { return in_->connected() ? "Connected" : "Searching"; }
    const char *peer() const override { return "Manifold"; }

private:
    Link *in_;
};

int main(int argc, char **argv)
{
    bool clean = false;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--clean") == 0)
            clean = true;
        else
            outDir = argv[i];
    }
    setvbuf(stdout, nullptr, _IONBF, 0);

    lv_init();
    lv_display_t *disp = lv_display_create(240, 320);
    static uint8_t buf[240 * 40 * 2];
    lv_display_set_buffers(disp, buf, nullptr, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, readTouch);

    uiInit();
    linkSetup(clean ? new CleanLink(createSimLink()) : createSimLink());

    run(600);
    shot("searching");
    run(4000);
    shot("home");

    holdAndShoot(LV_SYMBOL_UP, 0, 1500, "home_hold_lf_up");
    run(500);
    holdAndShoot(LV_SYMBOL_DOWN, 5, 1200, "home_hold_rear_down"); // REAR group down
    run(800);

    tap("Presets");
    run(500);
    shot("presets");
    tap("2", 0);
    run(300);
    shot("presets_recall_toast");
    run(5000);
    tap("Home");
    run(300);
    shot("home_after_preset2");

    tap("Presets");
    tap("Save current ride");
    run(200);
    shot("presets_save_mode");
    tap("3", 0);
    run(200);
    shot("presets_save_confirm");
    tap("Save", 0);
    run(2500);
    shot("presets_saved");

    tap("Settings");
    run(300);
    shot("settings_menu");
#ifdef FLAVOR_DOWN
    // DOWN flavor: its own manifold page instead of the 3P settings and calibration.
    settingsPage("Diagnostics", "settings_diagnostics");
    settingsPage("Manifold", "settings_manifold");
    settingsPage("Controller", "settings_controller");
    settingsPage("About", "settings_about");
    tap("DOWN manifold");
    run(1500);
    shot("down_manifold");
    lv_obj_t *sw = find("Preset 5") ? lv_obj_get_child(lv_obj_get_parent(find("Preset 5")), 1) : nullptr;
    if (sw)
    {
        lv_obj_scroll_to_view_recursive(sw, LV_ANIM_OFF);
        run(50);
        pressAt(centerOf(sw), 80); // disable preset 5 (settings write + read back)
        run(1500);
        shot("down_preset5_off");
    }
    lv_obj_scroll_to_y(lv_obj_get_parent(lv_obj_get_parent(find("Clear PIN"))), 600, LV_ANIM_OFF);
    run(200);
    shot("down_manifold_pin");
    tap("Lie down now");
    run(300);
    shot("down_lie_down_confirm");
    tap("Lower", 0);
    run(3000);
    tap(LV_SYMBOL_LEFT);
    tap("Home");
    run(500);
    shot("home_final");
    printf("done\n");
    return 0;
#endif
    settingsPage("Operation", "settings_operation");
    settingsPage("Manifold display", "settings_display");
    settingsPage("Compressor", "settings_compressor");
    settingsPage("Setup", "settings_setup");
    settingsPage("Diagnostics", "settings_diagnostics");
    settingsPage("Manifold", "settings_manifold");
    settingsPage("Controller", "settings_controller");
    settingsPage("About", "settings_about");

    // Game controllers (fake Bluepad32 list from host_services.cpp)
    tap("Game controllers");
    run(600);
    shot("gamepads");
    tap("Pair new controller");
    run(2200);
    shot("gamepads_pairing");
    tap("Pairing...");
    run(400);
    tap("Xbox Wireless");
    run(300);
    shot("gamepads_row_dialog");
    tap("Disconnect");
    run(800);
    shot("gamepads_disconnected");
    tap("Stadia Controller");
    run(300);
    tap("Remove");
    run(300);
    shot("gamepads_remove_confirm");
    tap("Remove", 0);
    run(800);
    shot("gamepads_removed");
    lv_obj_scroll_to_y(lv_obj_get_parent(find("Disconnect all")), 400, LV_ANIM_OFF);
    run(200);
    shot("gamepads_controls_help");
    tap(LV_SYMBOL_LEFT);

    // Calibration wizard, manual pressure + manual height limits (exercises every screen type)
    tap("Calibration");
    run(1200);
    shot("settings_calibration");
    tap("Run calibration wizard");
    run(300);
    shot("cal_questions");
    tap("level surface");
    tap("Front wheels");
    tap("obstructions");
    tap("Manifold is mounted");
    // Pressure calibration -> Manual
    lv_obj_t *ddP = find("Pressure calibration");
    if (ddP)
    {
        lv_obj_t *dd = lv_obj_get_child(lv_obj_get_parent(ddP), 1);
        lv_dropdown_set_selected(dd, 1);
    }
    lv_obj_t *ddH = find("Height calibration");
    if (ddH)
    {
        lv_obj_t *dd = lv_obj_get_child(lv_obj_get_parent(ddH), 1);
        lv_dropdown_set_selected(dd, 1);
    }
    run(200);
    shot("cal_questions_filled");
    lv_obj_scroll_to_y(lv_obj_get_parent(lv_obj_get_parent(find("Height calibration"))), 400, LV_ANIM_OFF);
    run(100);
    tap("Start");
    run(1200);
    shot("cal_accelerometer");
    waitFor("Max pressure", 15000);
    run(300);
    shot("cal_manual_pressure_top");
    holdAndShoot(LV_SYMBOL_UP, 0, 800, "cal_manual_pressure_jog");
    tap("Continue");
    waitFor("Min pressure", 8000);
    run(300);
    shot("cal_manual_pressure_bottom");
    tap("Continue");
    waitFor("Calibrating", 8000);
    run(300);
    shot("cal_pressure");
    waitFor("Top of travel", 30000);
    run(300);
    shot("cal_manual_height_top");
    tap("Continue");
    waitFor("Bottom of travel", 8000);
    tap("Continue");
    waitFor("Learning valve response", 8000);
    run(300);
    shot("cal_height");
    waitFor("System is ready", 15000);
    run(300);
    shot("cal_done");
    tap("Close");
    run(1500);
    shot("settings_calibration_after");

    tap("Home");
    run(500);
    shot("home_final");
    printf("done\n");
    return 0;
}
