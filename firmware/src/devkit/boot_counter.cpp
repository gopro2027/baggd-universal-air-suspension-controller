#include "boot_counter.h"

#include <Preferences.h>
#include <esp32/rom/rtc.h>
#include <nvs.h>
#include <nvs_flash.h>

static constexpr const char *NS = "devkit";
static constexpr const char *KEY = "quick_boot_num";

static Preferences nvs;
static bool cleared = false;
static uint8_t earlyCount = 0; // 0 = the early hook did not record this boot

// Only a power-on reset is a plug-in. The EN button also reads as power-on on the ESP32, which is
// fine. A crash, watchdog or brownout reboot must not count, or repeated crashes would add up to
// the reset count and wipe the pairings.
static bool isPlugIn()
{
    return rtc_get_reset_reason(0) == POWERON_RESET;
}

// Record the plug-in as early as possible. Bluepad32's app_main brings up BTstack before the
// Arduino setup() runs (~1 s after power-on), so a user unplugging quickly would not be counted
// if we waited for setup(). Global constructors run right after the flash driver is up.
static void __attribute__((constructor)) recordPlugIn()
{
    if (!isPlugIn())
        return;
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK)
        return; // setup() will try again through Preferences (Arduino formats a broken NVS)
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    uint8_t n = 0;
    nvs_get_u8(h, KEY, &n);
    if (n < 255)
        n++;
    if (nvs_set_u8(h, KEY, n) == ESP_OK && nvs_commit(h) == ESP_OK)
        earlyCount = n;
    nvs_close(h);
}

uint8_t bootCounterBegin()
{
    nvs.begin(NS, false);
    if (earlyCount)
        return earlyCount;
    if (!isPlugIn())
        return 0;
    uint8_t n = nvs.getUChar(KEY, 0);
    if (n < 255)
        n++;
    nvs.putUChar(KEY, n);
    return n;
}

void bootCounterClear()
{
    if (cleared)
        return;
    cleared = true;
    nvs.putUChar(KEY, 0);
}

void bootCounterLoop(uint32_t now)
{
    if (!cleared && now > QUICK_BOOT_WINDOW_MS)
    {
        bootCounterClear();
        log_i("Plug-in counter cleared (up for %u s)", (unsigned)(QUICK_BOOT_WINDOW_MS / 1000));
    }
}
