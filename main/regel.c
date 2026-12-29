// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "regel.h"

#include <math.h>

#define SHOW_FREE_W   200.0f   // import shown at least while the inverter is free
#define EXPORT_W      50.0f    // export above the margin that counts as "too much"
#define NEAR_MAX_W    100.0f   // this close to the maximum = at the maximum
#define BELOW_MAX_W   300.0f   // this far below it = there is room again
#define GROWTH_W      150.0f   // charge power went up this much: the Sessy does take it
#define FULL_OFF_SOC  0.97f    // no longer full below this
#define T_MAX_MS      2000     // at the maximum and exporting
#define T_ROOM_MS     10000    // room again
#define T_NOTAKE_MS   15000    // time for the Sessy to react to a surplus
#define T_IMPORT_MS   60000    // no surplus any more

static bool held(regel_t *r, bool cond, int64_t now_ms, int64_t ms)
{
    if (!cond) {
        r->timing = false;
        return false;
    }
    if (!r->timing) {
        r->timing = true;
        r->since_ms = now_ms;
    }
    return now_ms - r->since_ms >= ms;
}

static void go(regel_t *r, regel_state_t st, float charge_w)
{
    if (r->state == st) return;
    r->state = st;
    r->timing = false;
    r->ref_w = charge_w > 0.0f ? charge_w : 0.0f;
}

static void decide(regel_t *r, const regel_cfg_t *c, const regel_sessy_t *s, float net_w, int64_t now)
{
    const float ch = s->charge_w;
    const bool at_max = ch >= c->max_charge_w - NEAR_MAX_W;
    if (!s->ok) {
        go(r, REGEL_NODATA, 0.0f);
        return;
    }
    if (s->full) r->full = true;
    else if (s->soc < FULL_OFF_SOC) r->full = false;
    if (s->idle) {
        go(r, REGEL_IDLE, 0.0f);
        return;
    }
    if (r->full) {
        go(r, REGEL_FULL, ch);
        return;
    }
    switch (r->state) {
    case REGEL_FREE: {
        const bool exporting = net_w < -(c->margin_w + EXPORT_W);
        // One timer: it runs as long as there is export, also when the maximum is reached meanwhile.
        const bool long_enough = held(r, exporting, now, at_max ? T_MAX_MS : T_NOTAKE_MS);
        if (long_enough) go(r, at_max ? REGEL_MAX : REGEL_NOTAKE, ch);
        break;
    }
    case REGEL_MAX:
        if (held(r, ch < c->max_charge_w - BELOW_MAX_W, now, T_ROOM_MS)) go(r, REGEL_FREE, ch);
        break;
    case REGEL_NOTAKE:
        if (ch < r->ref_w) r->ref_w = ch > 0.0f ? ch : 0.0f;
        if (at_max) go(r, REGEL_MAX, ch);
        else if (ch >= r->ref_w + GROWTH_W || held(r, net_w > 100.0f, now, T_IMPORT_MS)) go(r, REGEL_FREE, ch);
        break;
    default:                                   // was full, idle or without data
        go(r, REGEL_FREE, ch);
        break;
    }
}

float regel_step(regel_t *r, const regel_cfg_t *c, const regel_sessy_t *s, float net_w, int64_t now_ms)
{
    if (isnan(net_w)) return net_w;
    decide(r, c, s, net_w, now_ms);
    if (r->state == REGEL_FREE) return net_w > SHOW_FREE_W ? net_w : SHOW_FREE_W;
    // In IDLE the Sessy does not regulate, so no margin is needed to keep them apart.
    return (net_w + (r->state == REGEL_IDLE ? 0.0f : c->margin_w)) * c->gain;
}
