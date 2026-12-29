// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Decides what net power the inverter gets to see, so that the Sessy battery and the inverter do not
// both regulate the grid connection to zero at the same time:
//   - the Sessy can still take the surplus: show some import, the inverter delivers all it can
//   - the Sessy is full, at its maximum or does not take it: show the real value, the inverter curtails
//   - the Sessy is switched to IDLE (e.g. by SessyPilot while the car charges): show the real value
//   - no data from the Sessy: show the real value (the safe side)
// While curtailing, a small export margin remains. The Sessy keeps seeing a surplus and stays at its
// maximum, instead of reducing its charge power together with the inverter.
// Portable C, no ESP-IDF dependencies (unit-testable on a PC).
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    REGEL_NODATA = 0,      // curtail: no (recent) data from the Sessy
    REGEL_FREE,            // the inverter is free, the Sessy regulates
    REGEL_FULL,            // curtail: the battery is full
    REGEL_MAX,             // curtail: the Sessy charges at its maximum
    REGEL_NOTAKE,          // curtail: export goes on although the Sessy seems to have room
    REGEL_IDLE,            // curtail: the Sessy is switched off (strategy IDLE), it does not regulate
} regel_state_t;

typedef struct {
    float max_charge_w;    // highest charge power of the Sessy
    float margin_w;        // export that remains while curtailing
    float gain;            // part of the deviation shown to the inverter while curtailing, 0..1
} regel_cfg_t;

typedef struct {
    bool ok;               // recent data
    bool full;             // reports a full battery
    bool idle;             // strategy IDLE
    float soc;             // 0..1
    float charge_w;        // positive = charging
} regel_sessy_t;

typedef struct {           // all zero = start
    regel_state_t state;
    bool full;             // full, until the charge has dropped clearly
    bool timing;           // since_ms is valid
    int64_t since_ms;      // the condition for a change has held since then
    float ref_w;           // REGEL_NOTAKE: lowest charge power since the start of that state
} regel_t;

// Call for every P1 value. net_w: real net power (positive = import). Returns the net power to show.
float regel_step(regel_t *r, const regel_cfg_t *c, const regel_sessy_t *s, float net_w, int64_t now_ms);
