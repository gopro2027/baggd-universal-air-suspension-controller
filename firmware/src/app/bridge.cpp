#include "bridge.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

static QueueHandle_t commands;
static QueueHandle_t results;
static SemaphoreHandle_t snapLock;
static Snapshot *latest; // in PSRAM-friendly heap; ~1 KB
static uint16_t nextToken = 1;

void bridgeInit()
{
    commands = xQueueCreate(32, sizeof(Command));
    results = xQueueCreate(16, sizeof(Result));
    snapLock = xSemaphoreCreateMutex();
    latest = new Snapshot();
}

uint16_t bridgeSend(Command c, bool wantResult)
{
    c.token = 0;
    if (wantResult)
    {
        c.token = nextToken++;
        if (nextToken == 0)
            nextToken = 1;
    }
    // Releases must never be dropped: block briefly instead of failing.
    TickType_t wait = (c.cmd == Cmd::ManualRelease || c.cmd == Cmd::ReleaseAll || c.cmd == Cmd::CalCancel)
                          ? pdMS_TO_TICKS(200)
                          : 0;
    if (xQueueSend(commands, &c, wait) != pdTRUE)
        return 0;
    return c.token;
}

bool bridgeSnapshot(Snapshot &out, uint32_t &lastRevision)
{
    bool fresh = false;
    xSemaphoreTake(snapLock, portMAX_DELAY);
    if (latest->revision != lastRevision)
    {
        out = *latest;
        lastRevision = latest->revision;
        fresh = true;
    }
    xSemaphoreGive(snapLock);
    return fresh;
}

bool bridgePollResult(Result &out)
{
    return xQueueReceive(results, &out, 0) == pdTRUE;
}

bool bridgeNextCommand(Command &out)
{
    return xQueueReceive(commands, &out, 0) == pdTRUE;
}

void bridgePublish(const Snapshot &s)
{
    xSemaphoreTake(snapLock, portMAX_DELAY);
    uint32_t rev = latest->revision + 1;
    *latest = s;
    latest->revision = rev;
    xSemaphoreGive(snapLock);
}

void bridgePostResult(uint16_t token, bool ok)
{
    if (!token)
        return;
    Result r{token, ok};
    xQueueSend(results, &r, 0);
}
