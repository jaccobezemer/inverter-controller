// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Reads the Growatt inverter over a second RS485 bus (Modbus RTU master, own UART). Only reads:
// nothing is ever written to the inverter. Independent of the emulated meter on the first bus.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "growatt_core.h"

#define GROWATT_OFFLINE_MS 60000   // no valid answer for this long = inverter offline (e.g. at night)

typedef struct {
    gw_values_t v;                 // last good values
    bool seen;                     // at least one good read since the start
    bool online;                   // last good read less than GROWATT_OFFLINE_MS ago
    int64_t age_ms;                // of v, -1 = never
    uint32_t ok, failed;           // read rounds
    char error[64];                // why the last round (or a part of it) failed, "" = it was fine
} growatt_state_t;

// Starts the task. on_update (may be NULL) is called from that task after every round, also a failed one.
void growatt_start(gw_proto_t proto, int addr, int baud, int interval_s,
                   void (*on_update)(const growatt_state_t *s));

void growatt_get(growatt_state_t *s);
