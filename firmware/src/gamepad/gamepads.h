// Bluepad32 gamepads relayed to the manifold. Everything here runs on the BLE task (link_task),
// next to the manifold session, so pad input, touch input and the session share one thread.
#pragma once

#include <Arduino.h>

#include "app/bridge.h"

namespace mlink
{
class ManualArbiter;
} // namespace mlink

struct GamepadContext
{
    ManifoldSession *session; // mlink::Session or down::Session, per build flavor
    mlink::ManualArbiter *arbiter;
    bool blocked;        // no pad valve control (calibration wizard open, not in control, disabled)
    bool presetsAllowed; // manifold running, calibrated, not moving
    bool manifoldUp;     // manifold session running (headless: first pad pairs automatically)
    bool driveLocked;    // drive lock: the manifold reports the vehicle moving, valves are blocked
};

void gamepadsSetup();
void gamepadsStep(uint32_t nowMs, const GamepadContext &ctx);
void gamepadsCommand(const Command &c, uint32_t nowMs);
void gamepadsFill(Snapshot &snap, uint32_t nowMs);
/** Bumps whenever the list, a connection, arming or the event text changes. */
uint32_t gamepadsRevision();
