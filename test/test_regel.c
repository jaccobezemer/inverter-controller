// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// gcc -Wall -Imain test/test_regel.c main/regel.c -lm -o test_regel && ./test_regel
#include <math.h>
#include <stdio.h>
#include "regel.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define NEAR(a,b) (fabsf((a)-(b)) < 0.01f)

static const regel_cfg_t C = {.max_charge_w = 2200, .margin_w = 50, .gain = 0.25f};
static regel_t r;
static int64_t t;

// n seconds with the same input; returns the last shown value
static float run(int n, bool ok, bool full, float soc, float charge, float net) {
    regel_sessy_t s = {.ok = ok, .full = full, .soc = soc, .charge_w = charge};
    float v = 0;
    while (n--) { t += 1000; v = regel_step(&r, &C, &s, net, t); }
    return v;
}

int main(void) {
    // no data: the real value, with margin and damping
    CHECK(NEAR(run(5, false, false, 0, 0, -450), -100) && r.state == REGEL_NODATA);
    // room: the inverter is free and sees import, also during a short export
    CHECK(NEAR(run(1, true, false, 0.5f, 1000, 0), 200) && r.state == REGEL_FREE);
    CHECK(NEAR(run(10, true, false, 0.5f, 1000, -900), 200) && r.state == REGEL_FREE);
    CHECK(NEAR(run(1, true, false, 0.5f, 1000, 700), 700));
    // at the maximum with export
    run(4, true, false, 0.5f, 2200, -500);
    CHECK(r.state == REGEL_MAX);
    // the target is an export of margin_w
    CHECK(NEAR(run(1, true, false, 0.5f, 2200, -50), 0));
    run(5, true, false, 0.5f, 1500, 0);
    CHECK(r.state == REGEL_MAX);
    run(8, true, false, 0.5f, 1500, 0);
    CHECK(r.state == REGEL_FREE);
    // the Sessy does not take it (e.g. switched off), until its charge power goes up
    run(18, true, false, 0.5f, 0, -800);
    CHECK(r.state == REGEL_NOTAKE);
    run(5, true, false, 0.5f, -300, 200);
    run(5, true, false, 0.5f, 0, -50);
    CHECK(r.state == REGEL_NOTAKE);
    run(1, true, false, 0.5f, 200, -50);
    CHECK(r.state == REGEL_FREE);
    // idle (car charging): at once the real value without margin; import leaves the inverter free
    regel_sessy_t idle = {.ok = true, .idle = true, .soc = 0.5f};
    CHECK(NEAR(regel_step(&r, &C, &idle, -400, t += 1000), -100) && r.state == REGEL_IDLE);
    CHECK(NEAR(regel_step(&r, &C, &idle, 2000, t += 1000), 500));
    run(1, true, false, 0.5f, 0, 0);
    CHECK(r.state == REGEL_FREE);
    // full: at once, and until the charge is clearly lower
    run(1, true, true, 1.0f, 0, 0);
    CHECK(r.state == REGEL_FULL);
    run(5, true, false, 0.98f, 0, 0);
    CHECK(r.state == REGEL_FULL);
    run(1, true, false, 0.96f, 0, 0);
    CHECK(r.state == REGEL_FREE);
    run(1, false, false, 0.96f, 0, 0);
    CHECK(r.state == REGEL_NODATA);
    printf(fails ? "%d FOUT\n" : "alles goed\n", fails);
    return fails != 0;
}
