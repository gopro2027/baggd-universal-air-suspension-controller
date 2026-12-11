#pragma once

#include <stdint.h>

class Link;

/** Creates the link (BLE, or simulator with -D MLINK_SIMULATOR) and starts the BLE task. */
void linkTaskStart();
/** Safety hook usable from any task: closes all valves on the next BLE task iteration. */
void linkRequestReleaseAll();

/** One iteration of the BLE task (also driven directly by the host UI preview). */
void linkSetup(Link *link);
void linkStep(uint32_t nowMs);
