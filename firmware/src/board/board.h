// ws2p8 board services: display/touch/LVGL bring-up, backlight, power key and battery.
#pragma once

#include <Arduino.h>

void boardInit();
/** 0..100 */
void boardSetBacklight(uint8_t percent);
/** Call from loop(): power key handling and battery sampling. */
void boardLoop();
/** Battery percentage (-1 until the first sample) and charging guess. */
int boardBatteryPercent();
bool boardCharging();
/** True while the power key asked for the screen to be off. */
bool boardScreenOffRequested();
void boardClearScreenOffRequest();
/** Hold-to-shutdown: closes valves first, then cuts the power latch (or deep-sleeps on USB). */
void boardShutdown();
