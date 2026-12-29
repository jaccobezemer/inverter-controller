// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "dsmr.h"
#include "sdm_core.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define NEAR(a,b) (fabsf((a)-(b)) < 0.01f)

static float be_float(const uint8_t *p) {
    union { float f; uint32_t u; } c;
    c.u = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    return c.f;
}

static size_t make_telegram(char *out, const char *body) {
    // body: everything from '/' up to and including '!'
    size_t n = strlen(body);
    memcpy(out, body, n);
    uint16_t crc = dsmr_crc16((const uint8_t *)body, n);
    n += (size_t)sprintf(out + n, "%04X\r\n", crc);
    return n;
}

int main(void) {
    // --- CRC check values (independent reference values)
    CHECK(dsmr_crc16((const uint8_t *)"123456789", 9) == 0xBB3D);   // CRC-16/ARC
    CHECK(mb_crc16((const uint8_t *)"123456789", 9) == 0x4B37);     // CRC-16/MODBUS
    const uint8_t rd[] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x02};
    uint16_t c = mb_crc16(rd, 6);
    CHECK((c & 0xFF) == 0x71 && (c >> 8) == 0xCB);                    // well-known SDM read frame

    // --- DSMR 5 telegram: exporting 1.5 kW net (L1 export 2.5 kW, L2/L3 import 0.5 kW each)
    const char *body =
        "/ISK5\\2M550T-1012\r\n\r\n"
        "1-3:0.2.8(50)\r\n"
        "0-0:1.0.0(261201120000W)\r\n"
        "1-0:1.8.1(001234.567*kWh)\r\n"
        "1-0:1.8.2(002000.433*kWh)\r\n"
        "1-0:2.8.1(000500.000*kWh)\r\n"
        "1-0:2.8.2(000700.250*kWh)\r\n"
        "1-0:1.7.0(01.000*kW)\r\n"
        "1-0:2.7.0(02.500*kW)\r\n"
        "1-0:32.7.0(231.0*V)\r\n"
        "1-0:52.7.0(229.0*V)\r\n"
        "1-0:72.7.0(230.0*V)\r\n"
        "1-0:31.7.0(011*A)\r\n"
        "1-0:51.7.0(002*A)\r\n"
        "1-0:71.7.0(002*A)\r\n"
        "1-0:21.7.0(00.000*kW)\r\n"
        "1-0:41.7.0(00.500*kW)\r\n"
        "1-0:61.7.0(00.500*kW)\r\n"
        "1-0:22.7.0(02.500*kW)\r\n"
        "1-0:42.7.0(00.000*kW)\r\n"
        "1-0:62.7.0(00.000*kW)\r\n"
        "!";
    char tg[2048];
    size_t n = make_telegram(tg, body);
    dsmr_values_t d;
    CHECK(dsmr_parse(tg, n, true, &d) == DSMR_OK);
    CHECK(d.crc_present && d.crc_ok);
    CHECK(NEAR(d.p_import_w, 1000.0f));
    CHECK(NEAR(d.p_export_w, 2500.0f));
    CHECK(NEAR(dsmr_net_power_w(&d), -1500.0f));
    CHECK(NEAR(dsmr_net_power_phase_w(&d, 0), -2500.0f));
    CHECK(NEAR(dsmr_net_power_phase_w(&d, 1), 500.0f));
    CHECK(NEAR(d.u_l_v[0], 231.0f) && NEAR(d.u_l_v[2], 230.0f));
    CHECK(NEAR(d.e_import_kwh, 3235.0f));
    CHECK(NEAR(d.e_export_kwh, 1200.25f));

    // corrupted telegram -> CRC error
    char bad[2048];
    memcpy(bad, tg, n);
    bad[60] ^= 0x01;
    CHECK(dsmr_parse(bad, n, true, &d) == DSMR_ERR_CRC);
    // no CRC + require_crc -> rejected; without require -> accepted
    CHECK(dsmr_parse(body, strlen(body), true, &d) == DSMR_ERR_CRC);
    CHECK(dsmr_parse(body, strlen(body), false, &d) == DSMR_OK);

    // --- SDM single-phase model
    dsmr_parse(tg, n, true, &d);
    sdm_config_t cfg = {.model = SDM_MODEL_SINGLE, .invert_sign = false, .offset_w = 0, .slave_addr = 1, .serial = 12345678};
    sdm_values_t v;
    CHECK(sdm_values_from_dsmr(&d, &cfg, &v));
    CHECK(NEAR(v.p[0], -1500.0f));
    CHECK(NEAR(v.p_total, -1500.0f));
    CHECK(NEAR(v.u[0], 230.0f));

    // Modbus: read active power 0x000C, 2 regs, slave 1
    uint8_t req[8] = {0x01, 0x04, 0x00, 0x0C, 0x00, 0x02};
    uint16_t rc = mb_crc16(req, 6); req[6] = rc & 0xFF; req[7] = rc >> 8;
    uint8_t resp[256]; size_t rl; mb_info_t info;
    CHECK(mb_handle_request(req, 8, &cfg, &v, resp, sizeof resp, &rl, &info) == MB_RESPOND);
    CHECK(rl == 9 && resp[0] == 1 && resp[1] == 4 && resp[2] == 4);
    CHECK(NEAR(be_float(resp + 3), -1500.0f));
    uint16_t rc2 = mb_crc16(resp, rl - 2);
    CHECK(resp[rl - 2] == (rc2 & 0xFF) && resp[rl - 1] == (rc2 >> 8));
    CHECK(!info.unknown_regs);

    // block read 0x0000..0x004B (76 regs) like many inverters do
    uint8_t req2[8] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x4C};
    rc = mb_crc16(req2, 6); req2[6] = rc & 0xFF; req2[7] = rc >> 8;
    CHECK(mb_handle_request(req2, 8, &cfg, &v, resp, sizeof resp, &rl, &info) == MB_RESPOND);
    CHECK(rl == 3 + 152 + 2);
    CHECK(NEAR(be_float(resp + 3 + 2 * 0x0C), -1500.0f));
    CHECK(NEAR(be_float(resp + 3 + 2 * 0x46), 50.0f));
    CHECK(NEAR(be_float(resp + 3 + 2 * 0x48), 3235.0f));
    CHECK(info.unknown_regs);   // gaps (e.g. 0x002C) are answered with 0 and reported

    // wrong slave / bad CRC / stale -> ignore
    req[0] = 2; rc = mb_crc16(req, 6); req[6] = rc & 0xFF; req[7] = rc >> 8;
    CHECK(mb_handle_request(req, 8, &cfg, &v, resp, sizeof resp, &rl, &info) == MB_IGNORE && info.wrong_addr);
    req[0] = 1; rc = mb_crc16(req, 6); req[6] = rc & 0xFF; req[7] = (rc >> 8) ^ 1;
    CHECK(mb_handle_request(req, 8, &cfg, &v, resp, sizeof resp, &rl, &info) == MB_IGNORE && info.crc_error);
    req[7] = rc >> 8;
    CHECK(mb_handle_request(req, 8, &cfg, NULL, resp, sizeof resp, &rl, &info) == MB_IGNORE);

    // holding register serial 0xFC00
    uint8_t req3[8] = {0x01, 0x03, 0xFC, 0x00, 0x00, 0x02};
    rc = mb_crc16(req3, 6); req3[6] = rc & 0xFF; req3[7] = rc >> 8;
    CHECK(mb_handle_request(req3, 8, &cfg, &v, resp, sizeof resp, &rl, &info) == MB_RESPOND);
    uint32_t ser = ((uint32_t)resp[3] << 24) | ((uint32_t)resp[4] << 16) | ((uint32_t)resp[5] << 8) | resp[6];
    CHECK(ser == 12345678);

    // unsupported function -> exception 01
    uint8_t req4[8] = {0x01, 0x06, 0x00, 0x14, 0x00, 0x01};
    rc = mb_crc16(req4, 6); req4[6] = rc & 0xFF; req4[7] = rc >> 8;
    CHECK(mb_handle_request(req4, 8, &cfg, &v, resp, sizeof resp, &rl, &info) == MB_RESPOND);
    CHECK(rl == 5 && resp[1] == 0x86 && resp[2] == 0x01);

    // invert + offset
    cfg.invert_sign = true; cfg.offset_w = 50;
    sdm_values_from_dsmr(&d, &cfg, &v);
    CHECK(NEAR(v.p_total, 1450.0f));   // (-1500 + 50) * -1

    // three-phase model
    cfg.invert_sign = false; cfg.offset_w = 0; cfg.model = SDM_MODEL_THREE;
    sdm_values_from_dsmr(&d, &cfg, &v);
    CHECK(NEAR(v.p[0], -2500.0f) && NEAR(v.p[1], 500.0f) && NEAR(v.p[2], 500.0f));
    CHECK(NEAR(v.p_total, -1500.0f));
    CHECK(NEAR(v.i[0], 11.0f));

    printf(fails ? "%d FAILURES\n" : "ALL TESTS PASSED\n", fails);
    return fails != 0;
}
