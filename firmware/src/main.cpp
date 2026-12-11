// baggd wireless controller for the Waveshare ESP32-S3-Touch-LCD-2.8.
//
// Tasks:
//   Arduino loop (core 1)  LVGL UI: ui/, reads bridge snapshots, posts commands
//   "mlink" task (core 0)   BLE link + mlink::Session + CalibrationWizard: link/link_task.cpp
#include <Arduino.h>
#include <lvgl.h>

#include "app/bridge.h"
#include "app/prefs.h"
#include "board/board.h"
#include "link/link_task.h"
#include "ui/ui.h"

// LVGL's timer handler needs more than the default 8 KB loop stack (same as the OAS-Man controller).
SET_LOOP_TASK_STACK_SIZE(12 * 1024);

void setup()
{
    Serial.begin(115200);
    // Arduino 2.0.x sends log_i() & co. to UART0 only; this board's USB-C is the native
    // USB-Serial/JTAG (Serial with ARDUINO_USB_CDC_ON_BOOT=1), so route the logs there.
    Serial.setDebugOutput(true);
    boardInit();
    prefsBegin();
    bridgeInit();
    uiInit();
    linkTaskStart();
#ifdef MLINK_SIMULATOR
    log_i("baggd controller started (SIMULATOR build)");
#else
    log_i("baggd controller started");
#endif
}

void loop()
{
    uint32_t now = millis();
    boardLoop();
    uiLoop(now);
    // Sleep only until LVGL next needs to run, clamped so the BLE task always gets CPU time.
    uint32_t idle = lv_timer_handler();
    if (idle > 5)
        idle = 5;
    else if (idle < 1)
        idle = 1;
    vTaskDelay(pdMS_TO_TICKS(idle));
}
