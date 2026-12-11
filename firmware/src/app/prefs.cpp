#include "prefs.h"


#include <Preferences.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

static Preferences nvs;
// Each flavor remembers its own manifold, so a 3P address is never dialled by a DOWN build.
#ifdef FLAVOR_DOWN
static const char *const MAC_KEY = "mac_down";
#else
static const char *const MAC_KEY = "mac";
#endif
static ControllerPrefs cache;
static SemaphoreHandle_t lock;

static void makeClientId(char out[9])
{
    static const char hex[] = "0123456789abcdef";
    uint32_t r = esp_random();
    for (int i = 0; i < 8; i++)
        out[i] = hex[(r >> (i * 4)) & 0xF];
    out[8] = 0;
}

void prefsBegin()
{
    lock = xSemaphoreCreateMutex();
    nvs.begin("baggd", false);
    cache.units = (Units)nvs.getUChar("units", 0);
    cache.brightness = nvs.getUChar("bright", 80);
    cache.dimSeconds = nvs.getUShort("dim", 60);
    cache.driveLock = nvs.getBool("drivelock", true);
    cache.bootButton = nvs.getBool("bootbtn", true);
    cache.gamepadEnabled = nvs.getBool("gamepads", true);
    String id = nvs.getString("clientid", "");
    if (id.length() == 8)
    {
        strlcpy(cache.clientId, id.c_str(), sizeof(cache.clientId));
    }
    else
    {
        makeClientId(cache.clientId);
        nvs.putString("clientid", cache.clientId);
    }
    strlcpy(cache.manifoldMac, nvs.getString(MAC_KEY, "").c_str(), sizeof(cache.manifoldMac));
}

ControllerPrefs prefsGet()
{
    xSemaphoreTake(lock, portMAX_DELAY);
    ControllerPrefs p = cache;
    xSemaphoreGive(lock);
    return p;
}

template <typename F>
static void update(F f)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    f();
    xSemaphoreGive(lock);
}

void prefsSetUnits(Units u)
{
    update([&] { cache.units = u; nvs.putUChar("units", (uint8_t)u); });
}
void prefsSetBrightness(uint8_t pct)
{
    update([&] { cache.brightness = pct; nvs.putUChar("bright", pct); });
}
void prefsSetDimSeconds(uint16_t s)
{
    update([&] { cache.dimSeconds = s; nvs.putUShort("dim", s); });
}
void prefsSetDriveLock(bool on)
{
    update([&] { cache.driveLock = on; nvs.putBool("drivelock", on); });
}
void prefsSetBootButton(bool on)
{
    update([&] { cache.bootButton = on; nvs.putBool("bootbtn", on); });
}
void prefsSetGamepadEnabled(bool on)
{
    update([&] { cache.gamepadEnabled = on; nvs.putBool("gamepads", on); });
}
void prefsSetManifoldMac(const char *mac)
{
    update([&] {
        strlcpy(cache.manifoldMac, mac ? mac : "", sizeof(cache.manifoldMac));
        nvs.putString(MAC_KEY, cache.manifoldMac);
    });
}
void prefsRegenerateClientId()
{
    update([&] {
        makeClientId(cache.clientId);
        nvs.putString("clientid", cache.clientId);
    });
}
