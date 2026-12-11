// Bluepad32 (BLE gamepads) -> manifold manual control / presets. Ported from OAS-Man
// OASMan_ESP32/src/bluetooth/bp32.cpp, but relayed: the pad talks to this controller, which turns
// its input into manifold commands through mlink::GamepadMapper + mlink::ManualArbiter.
//
// Pairing model: Bluepad32 keeps scanning so bonded BLE pads can reconnect, and its allow-list
// (uni_bt_allowlist, checked before it connects to anything) is enforced. "Pair new controller"
// lifts the allow-list for a while; the first pad that connects is added to it. The ESP32-S3 build
// is BLE only; the classic ESP32 DevKit build is dual mode, so classic pads use the same allow-list.
// Headless (DevKit) build: while no pad is paired and the manifold session runs, pairing stays
// open with no timeout until the first pad pairs.
#include "gamepads.h"

#include "mlink_gamepad.h"
#include "mlink_session.h"
#include "app/prefs.h"

#include <Bluepad32.h>
#include <Preferences.h>

extern "C" {
#include "bt/uni_bt_allowlist.h"
#include "btstack.h"
}

using namespace mlink;

namespace
{
constexpr int SLOTS = BP32_MAX_GAMEPADS;

struct Slot
{
    ControllerPtr ctl = nullptr;
    GamepadMapper mapper;
    bd_addr_t addr = {};
    char name[24] = "";
    // Serial diagnostics: what the pad asked for last, and why it was not applied.
    uint8_t lastUp = 0, lastDown = 0;
    const char *lastWhy = nullptr;
    uint32_t lastAxisLog = 0;
    // Drive lock feedback: buzz when a valve request starts while locked, and again while held.
    bool lockedReq = false;
    uint32_t lastLockBuzz = 0;
};

struct Known
{
    bd_addr_t addr;
    char name[24];
};

Slot slots[SLOTS];
Known known[MAX_GAMEPADS];
uint8_t knownCount = 0;
Preferences names; // MAC (12 hex chars) -> model name, for the settings list
uint32_t revision = 1;
uint16_t eventSeq = 0;
char eventText[48] = "";
uint32_t pairUntil = 0;
bool pairing = false;
bool autoPairing = false; // pairing opened for the first pad (headless): no timeout
bool loadedOnce = false;  // Bluepad32's saved allow-list has been read since boot
uint32_t now_ = 0;

void event(const char *fmt, const char *arg = "")
{
    snprintf(eventText, sizeof(eventText), fmt, arg);
    eventSeq++;
    revision++;
    log_i("Gamepad: %s", eventText);
}

void keyFor(const bd_addr_t a, char out[13])
{
    snprintf(out, 13, "%02x%02x%02x%02x%02x%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
}

int findKnown(const bd_addr_t a)
{
    for (int i = 0; i < knownCount; i++)
        if (bd_addr_cmp(known[i].addr, a) == 0)
            return i;
    return -1;
}

int connectedCount()
{
    int n = 0;
    for (const Slot &s : slots)
        if (s.ctl)
            n++;
    return n;
}

void rumble(ControllerPtr ctl, uint16_t ms)
{
    if (ctl)
        ctl->playDualRumble(0, ms, 0x80, 0x40);
}

/** Strong buzz: "refused", distinct from the gentle confirmation rumble. */
void buzzRefused(ControllerPtr ctl)
{
    if (ctl)
        ctl->playDualRumble(0, 400, 0xFF, 0xFF);
}

// Drive-lock buzz: one long rumble, refreshed before it runs out so it feels continuous, and
// cut with a zero-strength rumble (which replaces the running one) the moment the request ends.
constexpr uint16_t LOCK_BUZZ_MS = 2000;
constexpr uint32_t LOCK_BUZZ_REFRESH_MS = 1000;

void stopLockBuzz(Slot &s)
{
    if (s.lockedReq && s.ctl)
        s.ctl->playDualRumble(0, 10, 0, 0);
    s.lockedReq = false;
}

/** Drive lock blocks valves in the arbiter; tell the driver through the pad: buzz for as long as a
 *  valve is requested while locked. */
void lockFeedback(Slot &s, bool locked, const MapperOutput &out, uint32_t now)
{
    bool req = locked && (out.upMask | out.downMask);
    if (!req)
    {
        stopLockBuzz(s);
        return;
    }
    if (!s.lockedReq || now - s.lastLockBuzz >= LOCK_BUZZ_REFRESH_MS)
    {
        if (!s.lockedReq)
            log_i("%s: valve request blocked by drive lock", s.name);
        s.ctl->playDualRumble(0, LOCK_BUZZ_MS, 0xFF, 0xFF);
        s.lastLockBuzz = now;
    }
    s.lockedReq = true;
}

// ---------------------------------------------------------------- BTstack-thread operations

enum class BtOp : uint8_t { Load, Enforce, Allow, Add, Remove, RemoveAll };
struct PendingOp
{
    BtOp op;
    bd_addr_t addr;
};
constexpr int OPS = 16;
PendingOp ops[OPS];
int opCount = 0;
portMUX_TYPE opMux = portMUX_INITIALIZER_UNLOCKED;
btstack_context_callback_registration_t opReg;
volatile bool opScheduled = false;

// Results of BtOp::Load, handed back to the BLE task.
portMUX_TYPE loadMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool loadReady = false;
bd_addr_t loaded[MAX_GAMEPADS];
int loadedCount = 0;

void deleteBond(const bd_addr_t addr)
{
    for (int i = 0; i < le_device_db_max_count(); i++)
    {
        int type = BD_ADDR_TYPE_UNKNOWN;
        bd_addr_t a;
        le_device_db_info(i, &type, a, NULL);
        if (type != BD_ADDR_TYPE_UNKNOWN && bd_addr_cmp(a, addr) == 0)
            gap_delete_bonding((bd_addr_type_t)type, a);
    }
}

void runOps(void *)
{
    PendingOp local[OPS];
    int n;
    portENTER_CRITICAL(&opMux);
    n = opCount;
    memcpy(local, ops, sizeof(PendingOp) * n);
    opCount = 0;
    opScheduled = false;
    portEXIT_CRITICAL(&opMux);

    for (int i = 0; i < n; i++)
    {
        PendingOp &o = local[i];
        switch (o.op)
        {
        case BtOp::Load:
        {
            const bd_addr_t *all = nullptr;
            int total = 0;
            uni_bt_allowlist_get_all(&all, &total);
            portENTER_CRITICAL(&loadMux);
            loadedCount = 0;
            for (int k = 0; k < total && loadedCount < MAX_GAMEPADS; k++)
            {
                static const bd_addr_t zero = {0, 0, 0, 0, 0, 0};
                if (bd_addr_cmp(all[k], zero) != 0)
                    memcpy(loaded[loadedCount++], all[k], 6);
            }
            loadReady = true;
            portEXIT_CRITICAL(&loadMux);
            break;
        }
        case BtOp::Enforce:
            uni_bt_allowlist_set_enabled(true);
            break;
        case BtOp::Allow:
            uni_bt_allowlist_set_enabled(false);
            break;
        case BtOp::Add:
            uni_bt_allowlist_add_addr(o.addr);
            break;
        case BtOp::Remove:
            uni_bt_allowlist_remove_addr(o.addr);
            deleteBond(o.addr);
            break;
        case BtOp::RemoveAll:
            uni_bt_allowlist_remove_all();
            break;
        }
    }
}

void post(BtOp op, const bd_addr_t addr = nullptr)
{
    portENTER_CRITICAL(&opMux);
    if (opCount < OPS)
    {
        ops[opCount].op = op;
        if (addr)
            memcpy(ops[opCount].addr, addr, 6);
        opCount++;
    }
    bool schedule = !opScheduled;
    opScheduled = true;
    portEXIT_CRITICAL(&opMux);
    if (schedule)
    {
        opReg.callback = runOps;
        btstack_run_loop_execute_on_main_thread(&opReg);
    }
}

// ---------------------------------------------------------------- pairing

void stopPairing()
{
    if (!pairing)
        return;
    pairing = false;
    autoPairing = false;
    post(BtOp::Enforce);
    revision++;
}

void remember(const bd_addr_t addr, const char *name)
{
    if (findKnown(addr) >= 0)
        return;
    if (knownCount >= MAX_GAMEPADS)
        return;
    memcpy(known[knownCount].addr, addr, 6);
    strlcpy(known[knownCount].name, name, sizeof(known[knownCount].name));
    knownCount++;
    char key[13];
    keyFor(addr, key);
    names.putString(key, name);
    post(BtOp::Add, addr);
    revision++;
}

void forget(int idx)
{
    char key[13];
    keyFor(known[idx].addr, key);
    names.remove(key);
    for (int i = idx; i < knownCount - 1; i++)
        known[i] = known[i + 1];
    knownCount--;
    revision++;
}

// ---------------------------------------------------------------- Bluepad32 callbacks (from BP32.update)

void onConnected(ControllerPtr ctl)
{
    ControllerProperties p = ctl->getProperties();
    bd_addr_t addr;
    memcpy(addr, p.btaddr, 6);
    String model = ctl->getModelName();

    if (findKnown(addr) < 0)
    {
        if (!pairing || knownCount >= MAX_GAMEPADS)
        {
            event(knownCount >= MAX_GAMEPADS ? "Controller list full, remove one first" : "Unknown controller refused");
            ctl->disconnect();
            return;
        }
        remember(addr, model.c_str());
        stopPairing();
        event("Paired %s", model.c_str());
    }
    if (connectedCount() >= MAX_GAMEPAD_LINKS)
    {
        event("Too many controllers connected");
        ctl->disconnect();
        return;
    }
    for (Slot &s : slots)
    {
        if (s.ctl)
            continue;
        s.ctl = ctl;
        s.mapper.reset();
        s.lastUp = s.lastDown = 0;
        s.lastWhy = nullptr;
        s.lockedReq = false;
        memcpy(s.addr, addr, 6);
        strlcpy(s.name, model.c_str(), sizeof(s.name));
        rumble(ctl, 200);
        event("%s connected", s.name);
        return;
    }
    ctl->disconnect();
}

void onDisconnected(ControllerPtr ctl)
{
    for (int i = 0; i < SLOTS; i++)
    {
        if (slots[i].ctl != ctl)
            continue;
        slots[i].ctl = nullptr;
        event("%s disconnected", slots[i].name);
        return;
    }
}

/** Serial log of a pad's valve request when it changes, plus its sticks (at most 1/s) while moved. */
void logInput(Slot &s, const GamepadState &g, const MapperOutput &out, const char *why, uint32_t now)
{
    if (out.upMask != s.lastUp || out.downMask != s.lastDown || why != s.lastWhy)
    {
        log_i("%s: up 0x%x down 0x%x (sticks L %d,%d R %d,%d)%s%s", s.name, out.upMask, out.downMask, g.lx, g.ly,
              g.rx, g.ry, why ? " ignored: " : "", why ? why : "");
        s.lastUp = out.upMask;
        s.lastDown = out.downMask;
        s.lastWhy = why;
    }
    const int moved = 100;
    bool anyMoved = abs(g.lx) > moved || abs(g.ly) > moved || abs(g.rx) > moved || abs(g.ry) > moved;
    if (anyMoved && now - s.lastAxisLog >= 1000)
    {
        s.lastAxisLog = now;
        log_i("%s sticks L %d,%d R %d,%d (threshold %d)", s.name, g.lx, g.ly, g.rx, g.ry,
              GamepadMapper::STICK_THRESHOLD);
    }
}

Slot *slotFor(const bd_addr_t addr)
{
    for (Slot &s : slots)
        if (s.ctl && bd_addr_cmp(s.addr, addr) == 0)
            return &s;
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------- public API

void gamepadsSetup()
{
    names.begin("baggdpads", false);
    BP32.setup(&onConnected, &onDisconnected);
    BP32.enableVirtualDevice(false);
    BP32.enableBLEService(false);
    // BLE pads only reconnect while we scan, so scanning stays on; the allow-list keeps strangers out.
    BP32.enableNewBluetoothConnections(true);
    post(BtOp::Enforce);
    post(BtOp::Load);
}

void gamepadsStep(uint32_t now, const GamepadContext &ctx)
{
    now_ = now;

    // Allow-list loaded from Bluepad32's NVS: rebuild our list with the saved model names.
    if (loadReady)
    {
        portENTER_CRITICAL(&loadMux);
        int n = loadedCount;
        bd_addr_t copy[MAX_GAMEPADS];
        memcpy(copy, loaded, sizeof(bd_addr_t) * n);
        loadReady = false;
        portEXIT_CRITICAL(&loadMux);
        knownCount = 0;
        for (int i = 0; i < n; i++)
        {
            char key[13];
            keyFor(copy[i], key);
            memcpy(known[knownCount].addr, copy[i], 6);
            strlcpy(known[knownCount].name, names.getString(key, "Controller").c_str(), sizeof(known[0].name));
            knownCount++;
        }
        loadedOnce = true;
        revision++;
    }

    if (pairing && !autoPairing && (int32_t)(now - pairUntil) >= 0)
    {
        stopPairing();
        event("Pairing timed out");
    }

#ifdef BAGGD_HEADLESS
    // No screen: the first pad pairs without any procedure once the manifold is connected.
    // (After the timeout above, so an expired window with no pad reopens in the same step.)
    if (loadedOnce && knownCount == 0 && ctx.manifoldUp && !pairing)
    {
        pairing = true;
        autoPairing = true;
        post(BtOp::Allow);
        event("No controller paired yet, pairing open");
    }
    else if (autoPairing && !ctx.manifoldUp)
    {
        stopPairing();
        event("Manifold lost, pairing paused");
    }
#endif

    bool fresh = BP32.update(); // runs onConnected/onDisconnected on this task
    bool enabled = prefsGet().gamepadEnabled;

    for (int i = 0; i < SLOTS; i++)
    {
        Slot &s = slots[i];
        int source = ManualArbiter::SOURCE_GAMEPAD0 + i;
        if (!s.ctl || !s.ctl->isConnected())
        {
            ctx.arbiter->clear(source);
            continue;
        }
        if (!fresh || !s.ctl->hasData() || !s.ctl->isGamepad())
            continue;

        GamepadState g;
        g.lx = (int16_t)s.ctl->axisX();
        g.ly = (int16_t)s.ctl->axisY();
        g.rx = (int16_t)s.ctl->axisRX();
        g.ry = (int16_t)s.ctl->axisRY();
        g.buttons = s.ctl->buttons();
        g.dpad = s.ctl->dpad();
        g.misc = (uint8_t)s.ctl->miscButtons();
        g.brake = (int16_t)s.ctl->brake();
        g.throttle = (int16_t)s.ctl->throttle();

        bool wasArmed = s.mapper.armed();
        MapperOutput out = s.mapper.update(g);
        if (out.disconnect)
        {
            ctx.arbiter->clear(source);
            s.ctl->disconnect();
            continue;
        }
        if (out.armToggled)
        {
            rumble(s.ctl, wasArmed ? 120 : 300);
            event(s.mapper.armed() ? "%s armed" : "%s disarmed", s.name);
        }
        const char *why = !enabled            ? "gamepad control is off"
                          : ctx.blocked       ? "manifold session not in control"
                          : !s.mapper.armed() ? "pad disarmed (L1+R1)"
                                              : nullptr;
        logInput(s, g, out, why, now);
        if (why)
        {
            stopLockBuzz(s);
            ctx.arbiter->clear(source);
            continue;
        }
        ctx.arbiter->set(source, out.upMask, out.downMask);
        lockFeedback(s, ctx.driveLocked, out, now);
        if (out.preset >= 0)
        {
            char buf[8];
            snprintf(buf, sizeof(buf), "%d", out.preset + 1);
            if (ctx.presetsAllowed && ctx.session->recallPreset((uint8_t)out.preset))
            {
                rumble(s.ctl, 150);
                event("Preset %s (gamepad)", buf);
            }
            else
            {
                buzzRefused(s.ctl);
                event(ctx.driveLocked ? "Preset %s refused: vehicle moving" : "Preset %s refused", buf);
            }
        }
    }
}

void gamepadsCommand(const Command &c, uint32_t now)
{
    bd_addr_t addr = {};
    if (c.text[0])
        sscanf_bd_addr(c.text, addr);

    switch (c.cmd)
    {
    case Cmd::GamepadPair:
        if (c.value > 0)
        {
            pairing = true;
            autoPairing = false;
            pairUntil = now + (uint32_t)c.value * 1000;
            post(BtOp::Allow);
            revision++;
        }
        else
        {
            stopPairing();
        }
        break;
    case Cmd::GamepadDisconnect:
        if (Slot *s = slotFor(addr))
            s->ctl->disconnect();
        break;
    case Cmd::GamepadRemove:
    {
        if (Slot *s = slotFor(addr))
            s->ctl->disconnect();
        post(BtOp::Remove, addr);
        int idx = findKnown(addr);
        if (idx >= 0)
        {
            event("Removed %s", known[idx].name);
            forget(idx);
        }
        break;
    }
    case Cmd::GamepadDisconnectAll:
        for (Slot &s : slots)
            if (s.ctl)
                s.ctl->disconnect();
        break;
    case Cmd::GamepadForgetAll:
        for (Slot &s : slots)
            if (s.ctl)
                s.ctl->disconnect();
        BP32.forgetBluetoothKeys();
        post(BtOp::RemoveAll);
        // A Load queued at boot may still be ahead of RemoveAll and would hand back the old list;
        // reading it again after the wipe makes the last answer the empty one.
        post(BtOp::Load);
        names.clear();
        knownCount = 0;
        stopPairing();
        event("Forgot all controllers");
        break;
    default:
        break;
    }
}

void gamepadsFill(Snapshot &snap, uint32_t now)
{
    snap.gamepadCount = knownCount;
    for (int i = 0; i < knownCount; i++)
    {
        GamepadInfo &g = snap.gamepads[i];
        strlcpy(g.mac, bd_addr_to_str(known[i].addr), sizeof(g.mac));
        strlcpy(g.name, known[i].name, sizeof(g.name));
        Slot *s = slotFor(known[i].addr);
        g.connected = s != nullptr;
        g.armed = s && s->mapper.armed();
        g.battery = s ? s->ctl->battery() : 0;
    }
    if (!pairing)
        snap.pairingSecondsLeft = 0;
    else if (autoPairing)
        snap.pairingSecondsLeft = PAIRING_UNTIL_FOUND;
    else
        snap.pairingSecondsLeft = (uint16_t)(((int32_t)(pairUntil - now) + 999) / 1000);
    snap.eventSeq = eventSeq;
    strlcpy(snap.eventText, eventText, sizeof(snap.eventText));
}

uint32_t gamepadsRevision()
{
    return revision;
}
