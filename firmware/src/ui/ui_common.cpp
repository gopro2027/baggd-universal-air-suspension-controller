#include "ui_common.h"

#include <map>
#include <memory>

Snapshot g_snap;
ControllerPrefs g_prefs;

// ---------------------------------------------------------------- widgets

lv_obj_t *makePanel(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_bg_color(p, hex(color::PANEL), 0);
    lv_obj_set_style_border_color(p, hex(color::LINE), 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_radius(p, 10, 0);
    lv_obj_set_style_pad_all(p, 6, 0);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    return p;
}

lv_obj_t *makeLabel(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t textColor)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, hex(textColor), 0);
    return l;
}

lv_obj_t *makeButton(lv_obj_t *parent, const char *text, int w, int h, uint32_t bg, const lv_font_t *font)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, hex(bg), 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_color(b, hex(color::LINE), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, hex(color::TEXT), 0);
    lv_obj_center(l);
    return b;
}

namespace
{
struct ClickCb
{
    std::function<void()> fn;
};
struct HoldCb
{
    std::function<bool(bool)> press;
    std::function<void()> release;
    uint32_t activeColor;
    bool active = false;
};
} // namespace

void onClick(lv_obj_t *obj, std::function<void()> fn)
{
    auto *cb = new ClickCb{std::move(fn)}; // lives as long as the widget (UI is built once)
    lv_obj_add_event_cb(
        obj, [](lv_event_t *e) { static_cast<ClickCb *>(lv_event_get_user_data(e))->fn(); }, LV_EVENT_CLICKED, cb);
}

static void holdEvent(lv_event_t *e)
{
    auto *cb = static_cast<HoldCb *>(lv_event_get_user_data(e));
    lv_obj_t *btn = (lv_obj_t *)lv_event_get_target(e);
    switch (lv_event_get_code(e))
    {
    case LV_EVENT_PRESSED:
        cb->active = cb->press(false);
        if (cb->active)
        {
            lv_obj_set_style_bg_color(btn, hex(cb->activeColor), 0);
            lv_obj_set_style_bg_opa(btn, LV_OPA_60, 0);
        }
        break;
    case LV_EVENT_LONG_PRESSED:
        // Switch to FULL_UP/FULL_DOWN when the finger keeps moving / is held.
        if (cb->active)
            cb->press(true);
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (cb->active)
        {
            cb->active = false;
            cb->release();
        }
        lv_obj_set_style_bg_color(btn, hex(color::PANEL2), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        break;
    default:
        break;
    }
}

lv_obj_t *makeHoldButton(lv_obj_t *parent, const char *symbol, int w, int h, uint32_t activeColor,
                         std::function<bool(bool)> onPress, std::function<void()> onRelease)
{
    lv_obj_t *b = makeButton(parent, symbol, w, h);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    lv_obj_set_style_text_color(l, hex(activeColor), 0);
    auto *cb = new HoldCb{std::move(onPress), std::move(onRelease), activeColor};
    lv_obj_add_event_cb(b, holdEvent, LV_EVENT_ALL, cb);
    return b;
}

void setVisible(lv_obj_t *obj, bool visible)
{
    if (!obj)
        return;
    if (visible)
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

void setText(lv_obj_t *label, const char *text)
{
    if (!label)
        return;
    const char *cur = lv_label_get_text(label);
    if (cur && strcmp(cur, text) == 0)
        return;
    lv_label_set_text(label, text);
}

// ---------------------------------------------------------------- dialogs

static lv_obj_t *toastObj;
static lv_obj_t *toastLabel;
static lv_timer_t *toastTimer;

void toast(const char *text, uint32_t c, uint32_t ms)
{
    if (!toastObj)
    {
        toastObj = lv_obj_create(lv_layer_top());
        lv_obj_set_size(toastObj, SCREEN_W - 24, LV_SIZE_CONTENT);
        lv_obj_align(toastObj, LV_ALIGN_BOTTOM_MID, 0, -NAV_H - 6);
        lv_obj_set_style_bg_color(toastObj, hex(color::PANEL2), 0);
        lv_obj_set_style_radius(toastObj, 10, 0);
        lv_obj_set_style_pad_all(toastObj, 8, 0);
        lv_obj_clear_flag(toastObj, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(toastObj, LV_OBJ_FLAG_CLICKABLE);
        toastLabel = makeLabel(toastObj, "", &lv_font_montserrat_14);
        lv_obj_set_width(toastLabel, lv_pct(100));
        lv_label_set_long_mode(toastLabel, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(toastLabel, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_label_set_text(toastLabel, text);
    lv_obj_set_style_border_color(toastObj, hex(c), 0);
    lv_obj_set_style_border_width(toastObj, 2, 0);
    setVisible(toastObj, true);
    lv_obj_move_foreground(toastObj);
    if (toastTimer)
        lv_timer_delete(toastTimer);
    toastTimer = lv_timer_create(
        [](lv_timer_t *) {
            setVisible(toastObj, false);
            toastTimer = nullptr;
        },
        ms, nullptr);
    lv_timer_set_repeat_count(toastTimer, 1);
}

namespace
{
struct DialogCb
{
    std::function<void()> yes, no;
    lv_obj_t *box;
};
} // namespace

void confirm(const char *title, const char *text, const char *yes, std::function<void()> onYes, const char *no,
             std::function<void()> onNo)
{
    lv_obj_t *box = lv_msgbox_create(nullptr); // modal
    lv_obj_set_width(box, SCREEN_W - 20);
    lv_msgbox_add_title(box, title);
    lv_msgbox_add_text(box, text);
    auto *cb = new DialogCb{std::move(onYes), std::move(onNo), box};
    if (no)
    {
        lv_obj_t *bn = lv_msgbox_add_footer_button(box, no);
        lv_obj_add_event_cb(
            bn,
            [](lv_event_t *e) {
                auto *d = static_cast<DialogCb *>(lv_event_get_user_data(e));
                auto fn = d->no;
                lv_msgbox_close_async(d->box);
                delete d;
                if (fn)
                    fn();
            },
            LV_EVENT_CLICKED, cb);
    }
    lv_obj_t *by = lv_msgbox_add_footer_button(box, yes);
    lv_obj_set_style_bg_color(by, hex(color::ACCENT), 0);
    lv_obj_add_event_cb(
        by,
        [](lv_event_t *e) {
            auto *d = static_cast<DialogCb *>(lv_event_get_user_data(e));
            auto fn = d->yes;
            lv_msgbox_close_async(d->box);
            delete d;
            if (fn)
                fn();
        },
        LV_EVENT_CLICKED, cb);
    lv_obj_center(box);
}

namespace
{
struct SheetCb
{
    std::function<void(int)> pick;
    lv_obj_t *box;
    int index;
};
} // namespace

void actionSheet(const char *title, const char *text, const char *const *labels, int count,
                 std::function<void(int)> onPick)
{
    lv_obj_t *box = lv_msgbox_create(nullptr);
    lv_obj_set_width(box, SCREEN_W - 20);
    lv_msgbox_add_title(box, title);
    lv_msgbox_add_close_button(box);
    lv_msgbox_add_text(box, text);
    auto shared = std::make_shared<std::function<void(int)>>(std::move(onPick));
    for (int i = 0; i < count && i < 3; i++)
    {
        lv_obj_t *b = lv_msgbox_add_footer_button(box, labels[i]);
        if (i == 0)
            lv_obj_set_style_bg_color(b, hex(color::ACCENT), 0);
        auto *cb = new SheetCb{*shared, box, i};
        lv_obj_add_event_cb(
            b,
            [](lv_event_t *e) {
                auto *d = static_cast<SheetCb *>(lv_event_get_user_data(e));
                auto fn = d->pick;
                int idx = d->index;
                lv_msgbox_close_async(d->box);
                if (fn)
                    fn(idx);
            },
            LV_EVENT_CLICKED, cb);
        // Free the callback data with the button.
        lv_obj_add_event_cb(
            b, [](lv_event_t *e) { delete static_cast<SheetCb *>(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, cb);
    }
    lv_obj_center(box);
}

void alertBox(const char *title, const char *text)
{
    confirm(title, text, "OK", nullptr, nullptr);
}

// ---------------------------------------------------------------- commands

static std::map<uint16_t, std::function<void(bool)>> pending;

void send(Command c, std::function<void(bool)> done)
{
    uint16_t token = bridgeSend(c, done != nullptr);
    if (done)
    {
        if (token)
            pending[token] = std::move(done);
        else
            done(false); // queue full
    }
}

void sendSimple(Cmd cmd, uint8_t a, uint8_t b, int32_t value, std::function<void(bool)> done)
{
    Command c;
    c.cmd = cmd;
    c.a = a;
    c.b = b;
    c.value = value;
    send(c, std::move(done));
}

void pumpResults()
{
    Result r;
    while (bridgePollResult(r))
    {
        auto it = pending.find(r.token);
        if (it == pending.end())
            continue;
        auto fn = std::move(it->second);
        pending.erase(it);
        fn(r.ok);
    }
}

bool connectedRunning()
{
    return g_snap.link == LinkState::Connected && g_snap.state.phase == mlink::LinkPhase::Running;
}

bool canControl()
{
    if (!connectedRunning())
    {
        toast("Not connected to the manifold", color::ERR);
        return false;
    }
    if (g_prefs.driveLock && g_snap.state.accelValid && g_snap.state.accel.isMoving == 1)
    {
        toast("Disabled while driving", color::ERR);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- formatting

void fmtPressure(char *out, size_t n, uint16_t raw)
{
    int psi = raw / 10; // round to whole psi first
    if (g_prefs.units == Units::Bar)
        snprintf(out, n, "%.1f", psi * 0.0689475729);
    else
        snprintf(out, n, "%d", psi);
}

const char *unitLabel() { return g_prefs.units == Units::Bar ? "bar" : "psi"; }

void fmtHeight(char *out, size_t n, uint16_t raw)
{
    snprintf(out, n, "%d%%", (raw + 5) / 10);
}
