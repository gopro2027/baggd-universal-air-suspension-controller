// Byte-stream link to the manifold: the real NimBLE MLDP connection, or the in-process simulator.
// Only the BLE task (link_task.cpp) uses these.
#pragma once

#include <Arduino.h>

#include "app/bridge.h"

class Link
{
public:
    virtual ~Link() = default;
    virtual void begin() = 0;
    /** Drive scanning/connecting. Called every ~10 ms. */
    virtual void poll(uint32_t nowMs) = 0;
    virtual bool connected() const = 0;
    /** Write one chunk (<= 20 bytes) to the data characteristic. */
    virtual void write(const uint8_t *data, size_t len) = 0;
    /** True when nothing written is still waiting to go out (one write may be in flight). */
    virtual bool txIdle() const { return true; }
    /** Drain received bytes. Returns the number copied. */
    virtual size_t read(uint8_t *out, size_t max) = 0;
    /** Drop the connection; the link reconnects after a short backoff. */
    virtual void disconnect(uint32_t backoffMs) = 0;
    /** Connect to this MAC only (and remember it). */
    virtual void pair(const char *mac) = 0;
    /** Forget the remembered manifold and pair with the next one found. */
    virtual void forget() = 0;

    virtual LinkState state() const = 0;
    virtual const char *statusText() const = 0;
    virtual const char *peer() const = 0;
    virtual bool simulated() const { return false; }
    virtual uint8_t scanResults(ScanResult *out, uint8_t max) const
    {
        (void)out;
        (void)max;
        return 0;
    }
};

Link *createBleLink();
Link *createSimLink();
