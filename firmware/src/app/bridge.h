// Thread boundary between the BLE task (owns the manifold session) and the LVGL loop (owns the UI).
// LVGL is single-threaded: the UI only reads snapshots and posts commands; it never calls BLE.
#pragma once

#include <Arduino.h>

#include "down_session.h"
#include "mlink_calibration.h"
#include "mlink_session.h"

enum class LinkState : uint8_t
{
    Starting,
    Scanning,
    Connecting,
    Connected,  // GATT up, manifold session running (see session phase)
    Backoff,    // waiting before the next attempt
};

constexpr int MAX_SCAN_RESULTS = 8;

struct ScanResult
{
    char mac[18];
    char name[24];
    int8_t rssi;
};

constexpr int MAX_GAMEPADS = 4;     // Bluepad32 allow-list size (CONFIG_BLUEPAD32_MAX_ALLOWLIST)
constexpr int MAX_GAMEPAD_LINKS = 3; // connected at once: leaves BLE activities for scan + manifold
/** Snapshot::pairingSecondsLeft while pairing stays open until a pad pairs (headless first pad). */
constexpr uint16_t PAIRING_UNTIL_FOUND = 0xFFFF;

struct GamepadInfo
{
    char mac[18];
    char name[24];
    bool connected;
    bool armed;
    uint8_t battery; // 0-255 as Bluepad32 reports it, 0 = unknown
};

struct Snapshot
{
    mlink::State state;          // both flavors publish their live state in this shape
    mlink::CalibrationView cal;  // 3P only
    down::Extra down;            // DOWN only: PIN, settings record, which gears are known
    LinkState link = LinkState::Starting;
    char linkText[48] = "";
    char peer[18] = "";
    bool simulated = false;
    uint8_t scanCount = 0;
    ScanResult scan[MAX_SCAN_RESULTS] = {};
    uint8_t gamepadCount = 0;
    GamepadInfo gamepads[MAX_GAMEPADS] = {};
    uint16_t pairingSecondsLeft = 0; // > 0 while "Pair new controller" is open
    uint16_t eventSeq = 0;           // bumps when eventText changes (UI shows it as a toast)
    char eventText[48] = "";
    uint32_t revision = 0;
};

enum class Cmd : uint8_t
{
    RecallPreset,      // a = preset
    Manual,            // a = corner mask, b = direction
    ManualRelease,     // a = corner mask
    ReleaseAll,
    SavePreset,        // a = preset, b = 1 pressure / 0 height, values[4]
    ReadSettings,      // a = SettingsGroup
    WriteSetting,      // a = SettingId, value
    WriteDuty,         // a = duty preset index
    CompressorDisable, // a = 0/1
    CompressorForce,   // a = 0 auto, 1 on, 2 off
    HeightAdMode,      // a = 0/1 (variable 144)
    FactoryReset,
    TakeControl,       // abort a calibration that was running when we connected
    SyncCalibration,
    CalBegin,          // answers
    CalContinue,
    CalRetry,
    CalCancel,
    CalClose,
    Pair,              // text = MAC to pair with
    ForgetManifold,
    Reconnect,
    GamepadPair,       // value = seconds to accept a new controller (0 = stop)
    GamepadDisconnect, // text = MAC
    GamepadRemove,     // text = MAC: disconnect, forget its bond, drop from the allow-list
    GamepadDisconnectAll,
    GamepadForgetAll,
    // DOWN flavor only (refused on the 3P)
    DownLieDown,
    DownSetIgnition,   // a = enabled 0/1, b = gear 1-5
    DownSetGearEnabled,// a = gear 1-5, b = on 0/1
    DownSetDropOnOff,  // a = on 0/1
    DownSetPin,        // value = 0-9999, 0 clears the PIN
};

// The manifold protocol is picked at build time: -D FLAVOR_DOWN for DOWN modules, else Air Lift 3P.
#ifdef FLAVOR_DOWN
using ManifoldSession = down::Session;
#else
using ManifoldSession = mlink::Session;
#endif

/** Groups of manifold settings read together when a settings page opens. */
enum class SettingsGroup : uint8_t { Operation, Display, Compressor, Setup };

struct Command
{
    Cmd cmd;
    uint8_t a = 0, b = 0;
    int32_t value = 0;
    uint16_t values[4] = {};
    mlink::CalibrationAnswers answers;
    char text[18] = "";
    uint16_t token = 0; // echoed in the Result, 0 = no result wanted
};

struct Result
{
    uint16_t token;
    bool ok;
};

void bridgeInit();

// ---- UI side (LVGL task)
/** Queue a command; returns its token (non-zero) when wantResult, else 0. */
uint16_t bridgeSend(Command c, bool wantResult = false);
/** Copies the latest snapshot if its revision differs from lastRevision. */
bool bridgeSnapshot(Snapshot &out, uint32_t &lastRevision);
bool bridgePollResult(Result &out);

// ---- BLE task side
bool bridgeNextCommand(Command &out);
void bridgePublish(const Snapshot &s);
void bridgePostResult(uint16_t token, bool ok);
