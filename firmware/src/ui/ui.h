#pragma once

#include <Arduino.h>

void uiInit();
/** Call from loop() before lv_timer_handler(). */
void uiLoop(uint32_t nowMs);
void uiShowTab(int tab);
void uiWake();
