// Host replacements for the FreeRTOS/NVS/board pieces, for the UI preview only.
// The UI and the link step run on one thread here, so no locking is needed.
#include <Arduino.h>

#include <deque>

#include "app/bridge.h"
#include "app/prefs.h"
#include "board/board.h"

// ---------------------------------------------------------------- bridge

static std::deque<Command> commands;
static std::deque<Result> results;
static Snapshot latest;
static uint16_t nextToken = 1;

void bridgeInit() {}

uint16_t bridgeSend(Command c, bool wantResult)
{
    c.token = wantResult ? nextToken++ : 0;
    commands.push_back(c);
    return c.token;
}

bool bridgeSnapshot(Snapshot &out, uint32_t &lastRevision)
{
    if (latest.revision == lastRevision)
        return false;
    out = latest;
    lastRevision = latest.revision;
    return true;
}

bool bridgePollResult(Result &out)
{
    if (results.empty())
        return false;
    out = results.front();
    results.pop_front();
    return true;
}

bool bridgeNextCommand(Command &out)
{
    if (commands.empty())
        return false;
    out = commands.front();
    commands.pop_front();
    return true;
}

void bridgePublish(const Snapshot &s)
{
    uint32_t rev = latest.revision + 1;
    latest = s;
    latest.revision = rev;
}

void bridgePostResult(uint16_t token, bool ok)
{
    if (token)
        results.push_back({token, ok});
}

// ---------------------------------------------------------------- prefs

static ControllerPrefs prefs = [] {
    ControllerPrefs p;
    strlcpy(p.clientId, "a1b2c3d4", sizeof(p.clientId));
    return p;
}();

void prefsBegin() {}
ControllerPrefs prefsGet() { return prefs; }
void prefsSetUnits(Units u) { prefs.units = u; }
void prefsSetBrightness(uint8_t pct) { prefs.brightness = pct; }
void prefsSetDimSeconds(uint16_t s) { prefs.dimSeconds = s; }
void prefsSetDriveLock(bool on) { prefs.driveLock = on; }
void prefsSetBootButton(bool on) { prefs.bootButton = on; }
void prefsSetGamepadEnabled(bool on) { prefs.gamepadEnabled = on; }
void prefsSetManifoldMac(const char *mac) { strlcpy(prefs.manifoldMac, mac ? mac : "", sizeof(prefs.manifoldMac)); }
void prefsRegenerateClientId() { strlcpy(prefs.clientId, "e5f6a7b8", sizeof(prefs.clientId)); }

// ---------------------------------------------------------------- board

void boardInit() {}
void boardSetBacklight(uint8_t) {}
void boardLoop() {}
int boardBatteryPercent() { return 76; }
bool boardCharging() { return false; }
bool boardScreenOffRequested() { return false; }
void boardClearScreenOffRequest() {}
void boardShutdown() {}

// ---------------------------------------------------------------- arduino

void delay(uint32_t) {}
void pinMode(int, int) {}
int digitalRead(int) { return HIGH; } // BOOT button released

// ---------------------------------------------------------------- gamepads (fake list for screenshots)

#include "gamepad/gamepads.h"

static GamepadInfo fakePads[MAX_GAMEPADS] = {
    {"00:11:22:33:44:01", "Xbox Wireless", true, true, 200},
    {"00:11:22:33:44:02", "Stadia Controller", false, false, 0},
};
static uint8_t fakeCount = 2;
static uint32_t fakeRev = 1, pairUntil = 0;
static uint16_t fakeSeq = 0;
static char fakeEvent[48] = "";

void gamepadsSetup() {}
void gamepadsStep(uint32_t, const GamepadContext &) {}
void gamepadsCommand(const Command &c, uint32_t now)
{
    fakeRev++;
    if (c.cmd == Cmd::GamepadPair)
        pairUntil = c.value ? now + (uint32_t)c.value * 1000 : 0;
    for (int i = 0; i < fakeCount; i++)
    {
        if (strcmp(fakePads[i].mac, c.text) != 0)
            continue;
        if (c.cmd == Cmd::GamepadDisconnect)
        {
            fakePads[i].connected = false;
            snprintf(fakeEvent, sizeof(fakeEvent), "%s disconnected", fakePads[i].name);
        }
        if (c.cmd == Cmd::GamepadRemove)
        {
            snprintf(fakeEvent, sizeof(fakeEvent), "Removed %s", fakePads[i].name);
            for (int k = i; k < fakeCount - 1; k++)
                fakePads[k] = fakePads[k + 1];
            fakeCount--;
        }
        fakeSeq++;
        break;
    }
}
void gamepadsFill(Snapshot &snap, uint32_t now)
{
    snap.gamepadCount = fakeCount;
    memcpy(snap.gamepads, fakePads, sizeof(fakePads));
    snap.pairingSecondsLeft = pairUntil > now ? (uint16_t)((pairUntil - now + 999) / 1000) : 0;
    snap.eventSeq = fakeSeq;
    strlcpy(snap.eventText, fakeEvent, sizeof(snap.eventText));
}
uint32_t gamepadsRevision() { return fakeRev + (pairUntil ? millis() / 1000 : 0); }
