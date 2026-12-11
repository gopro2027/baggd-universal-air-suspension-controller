// Counts quick plug-ins: every boot adds 1 to quick_boot_num in flash (NVS), and once the device
// has been up for 5 s it goes back to 0. Plugging in N times, each time unplugging within 5 s,
// therefore boots with count N.
#pragma once

#include <Arduino.h>

constexpr uint32_t QUICK_BOOT_WINDOW_MS = 5000;

/** Call first thing in setup(): returns this boot's quick_boot_num, or 0 when this boot was not a
 *  plug-in (crash, watchdog or brownout reboot). The increment itself already happened in a global
 *  constructor, before Bluetooth starts; this only falls back to it. */
uint8_t bootCounterBegin();
/** Call from loop(): clears quick_boot_num once millis() passes the window. */
void bootCounterLoop(uint32_t now);
/** Clears quick_boot_num now (after the reset procedure ran). */
void bootCounterClear();
