// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Reads the state of the Sessy battery over its local API (HTTP, GET /api/v1/power/status and
// /api/v1/power/active_strategy, and the maximum power from /api/v1/system/settings, which is not in
// the official API description). Only reads: nothing is ever changed in the Sessy.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SESSY_STALE_MS 20000       // older data does not count any more

typedef struct {
    bool seen;                     // at least one good answer since the start
    bool fresh;                    // last good answer less than SESSY_STALE_MS ago
    int64_t age_ms;                // of the values, -1 = never
    float soc;                     // state of charge, 0..1
    float charge_w;                // positive = charging, negative = discharging
    bool full;                     // system state "battery full", or charged to 99.5 %
    bool idle;                     // strategy IDLE: the Sessy does nothing
    char strategy[24];             // strategy without the prefix, e.g. "NOM", "" = not known yet
    float max_w;                   // maximum power set in the Sessy, 0 = not known
    char state[40];                // system state without the prefix, e.g. "RUNNING_SAFE"
    char addr[64];                 // address in use, "" = not found yet
    bool found;                    // addr was found with mDNS, not filled in
    uint32_t ok, failed;
    char error[64];                // why the last request failed, "" = it was fine
} sessy_state_t;

// Starts the task; it only asks while *enabled is not 0. The strings must stay valid.
// With an empty host the battery is searched with mDNS (mdns_init() must have been called), and
// searched again when it stops answering, for instance after it got another IP address.
// Calling it again does nothing.
void sessy_start(const char *host, const char *user, const char *pass, const int32_t *enabled);

void sessy_get(sessy_state_t *s);
