// In-process simulated manifold (*_sim envs): the full UI works with no hardware. Simulates the
// manifold of the build flavor (3P ECU, or the DOWN module).
#include "link.h"


#ifdef FLAVOR_DOWN
#include "down_simulator.h"
using SimManifold = down::Simulator;
using SimOptions = down::SimulatorOptions;
#else
#include "mlink_simulator.h"
using SimManifold = mlink::Simulator;
using SimOptions = mlink::SimulatorOptions;
#endif

#include <vector>

class SimLink : public Link
{
public:
    SimLink()
        : sim_([this](const uint8_t *d, size_t n) { rx_.insert(rx_.end(), d, d + n); }, options())
    {
    }

    void begin() override { connectAt_ = millis() + 1500; } // pretend to scan for a moment

    void poll(uint32_t now) override
    {
        if (!connected_ && (int32_t)(now - connectAt_) >= 0)
        {
            connected_ = true;
            rx_.clear();
        }
        if (connected_)
            sim_.tick(now);
    }

    bool connected() const override { return connected_; }

    void write(const uint8_t *data, size_t len) override
    {
        if (connected_)
            sim_.receive(data, len, millis());
    }

    size_t read(uint8_t *out, size_t max) override
    {
        size_t n = rx_.size() < max ? rx_.size() : max;
        if (n)
        {
            memcpy(out, rx_.data(), n);
            rx_.erase(rx_.begin(), rx_.begin() + n);
        }
        return n;
    }

    void disconnect(uint32_t backoffMs) override
    {
        connected_ = false;
        rx_.clear();
        connectAt_ = millis() + backoffMs;
    }

    void pair(const char *) override {}
    void forget() override { disconnect(1000); }

    LinkState state() const override { return connected_ ? LinkState::Connected : LinkState::Scanning; }
    const char *statusText() const override { return connected_ ? "Simulated manifold" : "Starting simulator"; }
    const char *peer() const override { return "SIMULATOR"; }
    bool simulated() const override { return true; }

private:
    static SimOptions options()
    {
        SimOptions o;
        return o;
    }

    SimManifold sim_;
    std::vector<uint8_t> rx_;
    bool connected_ = false;
    uint32_t connectAt_ = 0;
};

Link *createSimLink() { return new SimLink(); }
