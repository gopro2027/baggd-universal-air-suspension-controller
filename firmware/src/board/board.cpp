#include "board.h"

#include "device_lib_exports.h"
#include "link/link_task.h"

#include <esp_sleep.h>

static constexpr uint32_t SHUTDOWN_HOLD_MS = 2000;

static bool bootedFromKey = false;
static bool keyWasPressed = false; // the press that switched us on must not count as a press
static bool screenOffRequest = false;
static int batteryPercent = -1;
static bool charging = false;

// 1S Li-ion curve from the OAS-Man controller (waveshare.cpp)
static const float VOLTS[] = {4.20f, 4.10f, 4.00f, 3.90f, 3.85f, 3.80f, 3.75f, 3.70f, 3.65f, 3.60f, 3.50f, 3.40f, 3.30f};
static const float PERCENT[] = {100, 90, 80, 70, 60, 50, 42, 35, 28, 20, 10, 5, 0};

static float voltsToPercent(float v)
{
    const int n = sizeof(VOLTS) / sizeof(VOLTS[0]);
    if (v >= VOLTS[0])
        return 100;
    if (v <= VOLTS[n - 1])
        return 0;
    for (int i = 0; i < n - 1; i++)
        if (v <= VOLTS[i] && v > VOLTS[i + 1])
            return PERCENT[i] - (VOLTS[i] - v) / (VOLTS[i] - VOLTS[i + 1]) * (PERCENT[i] - PERCENT[i + 1]);
    return 0;
}

void boardInit()
{
    // Take over the power latch first, while the key is still held from switching on.
    power_key_setup();
    delay(10);
    bootedFromKey = power_key_pressed();
    keyWasPressed = bootedFromKey;
    if (bootedFromKey)
        power_latch_on();
    else
        power_latch_off(); // on USB: the board turns off by itself when unplugged

    Backlight_Init();
    Set_Backlight(0);
    I2C_Init();
    LCD_Init(); // also initialises the CST328/CST3530 touch controller
    Lvgl_Init();
    BAT_Init();
}

void boardSetBacklight(uint8_t percent)
{
    if (percent > 100)
        percent = 100;
    Set_Backlight(percent);
}

void boardShutdown()
{
    linkRequestReleaseAll();
    delay(150); // let the BLE task send the closing MANUAL_CONTROL
    Set_Backlight(0);
    while (power_key_pressed())
        delay(10); // don't wake straight back up on the same press
    power_latch_off();
    delay(300);
    // Still running: we are on USB power. Sleep until the key is pressed again.
    power_enable_wakeup_deepsleep();
    esp_deep_sleep_start();
}

void boardLoop()
{
    static uint32_t pressedAt = 0;
    static bool shutdownArmed = false;
    uint32_t now = millis();

    bool pressed = power_key_pressed();
    if (pressed && !keyWasPressed)
    {
        pressedAt = now;
        shutdownArmed = false;
    }
    if (pressed && !shutdownArmed && pressedAt && now - pressedAt >= SHUTDOWN_HOLD_MS)
    {
        shutdownArmed = true;
        Set_Backlight(0); // tell the user to let go
    }
    if (!pressed && keyWasPressed && pressedAt)
    {
        if (shutdownArmed)
            boardShutdown();
        else
            screenOffRequest = !screenOffRequest;
        pressedAt = 0;
    }
    keyWasPressed = pressed;

    static uint32_t lastBattery = 0;
    if (now - lastBattery > 2000 || batteryPercent < 0)
    {
        lastBattery = now;
        float v = BAT_Get_Volts();
        charging = v > 4.15f;
        float p = voltsToPercent(v);
        static float smoothed = -1;
        smoothed = smoothed < 0 ? p : smoothed + 0.05f * (p - smoothed);
        batteryPercent = (int)(smoothed + 0.5f);
    }
}

int boardBatteryPercent() { return batteryPercent; }
bool boardCharging() { return charging; }
bool boardScreenOffRequested() { return screenOffRequest; }
void boardClearScreenOffRequest() { screenOffRequest = false; }
