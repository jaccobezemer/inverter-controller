// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "growatt_core.h"
#include "sdm_core.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define NEAR(a,b) (fabsf((a)-(b)) < 0.01f)

static void add_crc(uint8_t *b, size_t n) {
    uint16_t c = mb_crc16(b, n);
    b[n] = (uint8_t)c;
    b[n + 1] = (uint8_t)(c >> 8);
}

int main(void) {
    // --- request: 01 04 0B B8 (3000) 00 3F (63)
    uint8_t req[GW_REQ_LEN];
    gw_build_request(1, 3000, 63, req);
    CHECK(!memcmp(req, "\x01\x04\x0B\xB8\x00\x3F", 6));
    CHECK(mb_crc16(req, 6) == (req[6] | (req[7] << 8)));

    // --- responses
    uint8_t f[16] = {1, 4, 4, 0x12, 0x34, 0xAB, 0xCD};
    uint16_t r[GW_MAX_REGS];
    int exc;
    add_crc(f, 7);
    CHECK(gw_parse_response(f, 9, 1, 2, r, &exc) == GW_OK && r[0] == 0x1234 && r[1] == 0xABCD);
    CHECK(gw_parse_response(f, 8, 1, 2, r, &exc) == GW_SHORT);
    CHECK(gw_parse_response(f, 0, 1, 2, r, &exc) == GW_SHORT);
    CHECK(gw_parse_response(f, 9, 2, 2, r, &exc) == GW_UNEXPECTED);
    f[4] ^= 1;
    CHECK(gw_parse_response(f, 9, 1, 2, r, &exc) == GW_CRC);
    uint8_t e[5] = {1, 0x84, 2};
    add_crc(e, 3);
    CHECK(gw_parse_response(e, 5, 1, 2, r, &exc) == GW_EXCEPTION && exc == 2);

    // --- blocks fit the buffers
    const gw_block_t *b;
    for (int p = 0; p < 2; p++) {
        int n = gw_blocks((gw_proto_t)p, &b);
        CHECK(n <= GW_MAX_BLOCKS);
        for (int i = 0; i < n; i++) CHECK(b[i].count <= GW_MAX_REGS);
    }

    // --- RTU II: a[n] = register 3000 + n
    gw_values_t v;
    uint16_t a[GW_MAX_REGS] = {0};
    a[0] = 0x0101;
    a[1] = 1; a[2] = 0;                        // 65536 -> 6553.6 W: high word first
    a[3] = 3505; a[4] = 71; a[6] = 24885;
    a[7] = 2801; a[8] = 45; a[10] = 12604;
    a[24] = 36500; a[25] = 5001; a[26] = 2312; a[27] = 158;
    a[50] = 123; a[52] = 45678;
    a[47] = 1; a[48] = 6464;                   // 72000 half seconds = 10 h
    a[54] = 47000; a[56] = 81; a[58] = 30000; a[60] = 47; a[62] = 17000;
    gw_values_clear(&v);
    CHECK(isnan(v.temp_c) && isnan(v.ipm_c) && isnan(v.work_h) && isnan(v.epv_all_total_kwh) && v.fault == -1);
    gw_decode(GW_PROTO_RTU2, 0, a, &v);
    CHECK(v.status == 0x0101 && NEAR(v.pv_w, 6553.6f));
    CHECK(NEAR(v.pv_v[0], 350.5f) && NEAR(v.pv_a[0], 7.1f) && NEAR(v.pv_str_w[0], 2488.5f));
    CHECK(NEAR(v.pv_v[1], 280.1f) && NEAR(v.pv_a[1], 4.5f) && NEAR(v.pv_str_w[1], 1260.4f));
    CHECK(NEAR(v.ac_w, 3650) && NEAR(v.grid_hz, 50.01f) && NEAR(v.grid_v, 231.2f) && NEAR(v.grid_a, 15.8f));
    CHECK(NEAR(v.e_today_kwh, 12.3f) && NEAR(v.e_total_kwh, 4567.8f));
    CHECK(NEAR(v.work_h, 10) && NEAR(v.epv_all_total_kwh, 4700) && NEAR(v.epv_all_today_kwh, 12.8f));
    CHECK(NEAR(v.epv_today_kwh[0], 8.1f) && NEAR(v.epv_total_kwh[0], 3000));
    CHECK(NEAR(v.epv_today_kwh[1], 4.7f) && NEAR(v.epv_total_kwh[1], 1700));
    uint16_t t[16] = {0};
    t[0] = (uint16_t)-55; t[1] = 412; t[12] = 203; t[13] = 7;   // 3093, 3094, 3105, 3106
    gw_decode(GW_PROTO_RTU2, 1, t, &v);
    CHECK(NEAR(v.temp_c, -5.5f) && NEAR(v.ipm_c, 41.2f) && v.fault == 203 && v.warning == 7);

    // --- VPP: AC power is signed
    uint16_t g[26] = {0};
    int32_t m = -15000;
    g[0] = (uint16_t)((uint32_t)m >> 16); g[1] = (uint16_t)m; g[5] = 4998; g[6] = 2305;
    gw_values_clear(&v);
    gw_decode(GW_PROTO_VPP, 1, g, &v);
    CHECK(NEAR(v.ac_w, -1500) && NEAR(v.grid_hz, 49.98f));

    printf(fails ? "%d FOUT\n" : "alles goed\n", fails);
    return fails != 0;
}
