// Persistent controller settings (NVS via Arduino Preferences).
#pragma once

#include <Arduino.h>

enum class Units : uint8_t { Psi = 0, Bar = 1 };

struct ControllerPrefs
{
    Units units = Units::Psi;
    uint8_t brightness = 80;     // percent
    uint16_t dimSeconds = 60;    // 0 = never
    bool driveLock = true;       // refuse manual/preset control while the manifold reports moving
    bool bootButton = true;      // BOOT button shortcuts (double-press-hold = all up, long press = preset)
    bool gamepadEnabled = true;  // Bluepad32 gamepads drive the manifold
    char clientId[9] = "";       // 8 chars sent in CONNECT
    char manifoldMac[18] = "";   // remembered manifold, "" = pair with the first one found
};

void prefsBegin();
ControllerPrefs prefsGet();
void prefsSetUnits(Units u);
void prefsSetBrightness(uint8_t pct);
void prefsSetDimSeconds(uint16_t s);
void prefsSetDriveLock(bool on);
void prefsSetBootButton(bool on);
void prefsSetGamepadEnabled(bool on);
void prefsSetManifoldMac(const char *mac);
/** Generates and stores a new random client id. */
void prefsRegenerateClientId();
