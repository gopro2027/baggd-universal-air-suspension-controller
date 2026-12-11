// baggd controller, headless build for a plain ESP32 DevKit (WROOM/WROVER). No screen, no buttons:
// everything is driven by how many times the board is plugged in (each time unplugged within 5 s).
//
//   1  normal boot. Connects to the saved manifold, or pairs with the first 3P it finds and keeps
//      it until a reset. While no controller is paired yet, controller pairing stays open (once the
//      manifold is connected) until the first one pairs.
//   3  controller pairing mode for 60 s, to add another controller.
//   5  reset: forgets the manifold and every paired controller.
//
// Tasks:
//   Arduino loop (core 1)  plug-in counter, status LED, serial log: this file
//   "mlink" task (core 0)   BTstack link + mlink::Session + Bluepad32 gamepads: link/link_task.cpp
#include <Arduino.h>
#include <esp_system.h>

#include "app/bridge.h"
#include "app/prefs.h"
#include "boot_counter.h"
#include "link/link_task.h"
#include "status_led.h"

namespace
{
constexpr uint8_t PAIR_BOOTS = 3;
constexpr uint8_t RESET_BOOTS = 5;
constexpr uint16_t PAIR_SECONDS = 60;
constexpr uint32_t RESET_FLICKER_MS = 10000;

uint32_t resetFlickerUntil = 0;

void send(Cmd cmd, int32_t value = 0)
{
    Command c;
    c.cmd = cmd;
    c.value = value;
    bridgeSend(c);
}

const char *resetName(esp_reset_reason_t r)
{
    switch (r)
    {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "external pin";
    case ESP_RST_SW: return "software restart";
    case ESP_RST_PANIC: return "CRASH (panic)";
    case ESP_RST_INT_WDT: return "CRASH (interrupt watchdog)";
    case ESP_RST_TASK_WDT: return "CRASH (task watchdog)";
    case ESP_RST_WDT: return "CRASH (watchdog)";
    case ESP_RST_BROWNOUT: return "brownout (supply dipped)";
    case ESP_RST_DEEPSLEEP: return "deep sleep wake";
    default: return "other";
    }
}

const char *linkName(LinkState s)
{
    switch (s)
    {
    case LinkState::Starting: return "starting";
    case LinkState::Scanning: return "scanning";
    case LinkState::Connecting: return "connecting";
    case LinkState::Connected: return "connected";
    case LinkState::Backoff: return "backoff";
    }
    return "?";
}

const char *phaseName(mlink::LinkPhase p)
{
    switch (p)
    {
    case mlink::LinkPhase::Idle: return "idle";
    case mlink::LinkPhase::Connecting: return "CONNECT sent";
    case mlink::LinkPhase::Rejected: return "rejected (manifold not in pairing mode?)";
    case mlink::LinkPhase::NoReply: return "no reply to CONNECT";
#ifdef FLAVOR_DOWN
    case mlink::LinkPhase::Sync: return "connected, waiting for data";
#else
    case mlink::LinkPhase::Sync: return "authorised, waiting for control";
#endif
    case mlink::LinkPhase::Running: return "in control";
    }
    return "?";
}

/** Logs what changed in the snapshot, for testing over serial. */
void logChanges(const Snapshot &s)
{
    static char lastText[sizeof(s.linkText)] = "";
    static LinkState lastLink = LinkState::Starting;
    static mlink::LinkPhase lastPhase = mlink::LinkPhase::Idle;
    static uint16_t lastEvent = 0;
    static bool lastPairing = false;

    if (s.link != lastLink || strcmp(s.linkText, lastText) != 0)
    {
        log_i("Manifold: %s - %s%s%s", linkName(s.link), s.linkText, s.peer[0] ? " " : "", s.peer);
        lastLink = s.link;
        strlcpy(lastText, s.linkText, sizeof(lastText));
    }
    if (s.state.phase != lastPhase)
    {
        log_i("Session: %s", phaseName(s.state.phase));
        lastPhase = s.state.phase;
    }
    static bool lastCal = false, lastMoving = false;
    if (s.state.calibrationInProgress != lastCal)
    {
        lastCal = s.state.calibrationInProgress;
        if (lastCal)
            log_w("Manifold is in a calibration mode: waiting for it to finish before taking control");
    }
    bool moving = prefsGet().driveLock && s.state.accelValid && s.state.accel.isMoving == 1;
    if (moving != lastMoving)
    {
        lastMoving = moving;
        if (moving)
            log_w("Drive lock: manifold reports the vehicle moving, valves blocked");
        else
            log_i("Drive lock released");
    }
    if (s.eventSeq != lastEvent)
    {
        log_i("Controllers: %s", s.eventText);
        lastEvent = s.eventSeq;
    }
    bool pairing = s.pairingSecondsLeft > 0;
    if (pairing != lastPairing)
    {
        if (pairing && s.pairingSecondsLeft == PAIRING_UNTIL_FOUND)
            log_i("Controller pairing open until a controller pairs (%u paired)", s.gamepadCount);
        else if (pairing)
            log_i("Controller pairing open for %u s (%u paired)", s.pairingSecondsLeft, s.gamepadCount);
        else
            log_i("Controller pairing closed (%u paired)", s.gamepadCount);
        lastPairing = pairing;
    }
}
} // namespace

void setup()
{
    Serial.begin(115200);
    // Record the plug-in before anything else: the user may unplug again within a second.
    uint8_t boots = bootCounterBegin();
    statusLedBegin();
    log_i("baggd DevKit controller%s, quick plug-in #%u",
#ifdef MLINK_SIMULATOR
          " (SIMULATOR build)",
#else
          "",
#endif
          boots);
    esp_reset_reason_t why = esp_reset_reason();
    if (boots == 0)
        log_w("Reset reason: %s - not counted as a plug-in", resetName(why));
    else
        log_i("Reset reason: %s", resetName(why));

    prefsBegin();
    bool reset = boots >= RESET_BOOTS;
    if (reset)
    {
        log_w("Plugged in %u times: forgetting the manifold and all controllers", boots);
        prefsSetManifoldMac(""); // before the link starts, so it never connects to the old one
        bootCounterClear();
        resetFlickerUntil = millis() + RESET_FLICKER_MS;
    }
    else if (prefsGet().manifoldMac[0])
    {
        log_i("Saved manifold %s", prefsGet().manifoldMac);
    }
    else
    {
        log_i("No saved manifold: pairing with the first one found");
    }

    bridgeInit();
    linkTaskStart();

    if (reset)
    {
        send(Cmd::GamepadForgetAll);
    }
    else if (boots == PAIR_BOOTS)
    {
        log_i("Plugged in %u times: controller pairing for %u s", boots, PAIR_SECONDS);
        send(Cmd::GamepadPair, PAIR_SECONDS);
    }
}

void loop()
{
    static Snapshot snap; // ~1.3 KB: keep it off the loop stack
    static uint32_t rev = 0xFFFFFFFF;
    uint32_t now = millis();

    bootCounterLoop(now);
    if (bridgeSnapshot(snap, rev))
        logChanges(snap);

    LedMode mode;
    if ((int32_t)(now - resetFlickerUntil) < 0)
        mode = LedMode::Reset;
    else if (snap.pairingSecondsLeft > 0)
        mode = LedMode::Pairing;
    else if (snap.link == LinkState::Connected && snap.state.phase == mlink::LinkPhase::Running)
        mode = LedMode::Connected;
    else
        mode = LedMode::Searching;
    if (mode != statusLedMode())
    {
        statusLedSet(mode);
        log_i("LED: %s", statusLedName(mode));
    }
    statusLedLoop(now);

    vTaskDelay(pdMS_TO_TICKS(10));
}
