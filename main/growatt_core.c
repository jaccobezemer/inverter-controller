// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "growatt_core.h"

#include <math.h>

#include "sdm_core.h"

static const gw_block_t RTU2[] = {{3000, 63}, {3093, 16}};
static const gw_block_t VPP[] = {{31000, 14}, {31100, 26}, {31058, 4}};

int gw_blocks(gw_proto_t proto, const gw_block_t **blocks)
{
    if (proto == GW_PROTO_VPP) {
        *blocks = VPP;
        return (int)(sizeof(VPP) / sizeof(VPP[0]));
    }
    *blocks = RTU2;
    return (int)(sizeof(RTU2) / sizeof(RTU2[0]));
}

void gw_values_clear(gw_values_t *v)
{
    v->status = 0;
    v->fault = v->warning = -1;
    v->pv_w = v->ac_w = v->grid_v = v->grid_a = v->grid_hz = NAN;
    v->e_today_kwh = v->e_total_kwh = v->temp_c = v->ipm_c = v->work_h = NAN;
    v->epv_all_today_kwh = v->epv_all_total_kwh = NAN;
    for (int i = 0; i < 2; i++) {
        v->pv_v[i] = v->pv_a[i] = v->pv_str_w[i] = NAN;
        v->epv_today_kwh[i] = v->epv_total_kwh[i] = NAN;
    }
}

// 32-bit values: high word first
static uint32_t u32(const uint16_t *r) { return ((uint32_t)r[0] << 16) | r[1]; }
static float u32_01(const uint16_t *r) { return (float)(u32(r) / 10.0); }
static float s32_01(const uint16_t *r) { return (float)((int32_t)u32(r) / 10.0); }
static float u16_01(uint16_t r) { return (float)r / 10.0f; }
static float s16_01(uint16_t r) { return (float)(int16_t)r / 10.0f; }

static void decode_rtu2(int block, const uint16_t *regs, gw_values_t *v)
{
    if (block == 0) {
        const uint16_t *r = regs;            // r[n] = register 3000 + n
        v->status = r[0];
        v->pv_w = u32_01(&r[1]);
        for (int i = 0; i < 2; i++) {
            v->pv_v[i] = u16_01(r[3 + 4 * i]);
            v->pv_a[i] = u16_01(r[4 + 4 * i]);
            v->pv_str_w[i] = u32_01(&r[5 + 4 * i]);
        }
        v->ac_w = u32_01(&r[23]);
        v->grid_hz = (float)r[25] / 100.0f;
        v->grid_v = u16_01(r[26]);
        v->grid_a = u16_01(r[27]);
        v->work_h = (float)(u32(&r[47]) / 7200.0);   // counts half seconds
        v->e_today_kwh = u32_01(&r[49]);
        v->e_total_kwh = u32_01(&r[51]);
        v->epv_all_total_kwh = u32_01(&r[53]);
        for (int i = 0; i < 2; i++) {
            v->epv_today_kwh[i] = u32_01(&r[55 + 4 * i]);
            v->epv_total_kwh[i] = u32_01(&r[57 + 4 * i]);
        }
        v->epv_all_today_kwh = v->epv_today_kwh[0] + v->epv_today_kwh[1];
    } else if (block == 1) {
        v->temp_c = s16_01(regs[0]);         // 3093
        v->ipm_c = s16_01(regs[1]);          // 3094
        v->fault = regs[3105 - 3093];
        v->warning = regs[3106 - 3093];
    }
}

static void decode_vpp(int block, const uint16_t *regs, gw_values_t *v)
{
    if (block == 0) {
        const uint16_t *r = regs;            // r[n] = register 31000 + n
        v->status = r[0];
        v->fault = r[5];
        v->warning = r[7];
        for (int i = 0; i < 2; i++) {
            v->pv_v[i] = s16_01(r[10 + 2 * i]);
            v->pv_a[i] = s16_01(r[11 + 2 * i]);
            v->pv_str_w[i] = v->pv_v[i] * v->pv_a[i];
        }
    } else if (block == 1) {
        const uint16_t *r = regs;            // r[n] = register 31100 + n
        v->ac_w = s32_01(&r[0]);
        v->grid_hz = (float)r[5] / 100.0f;
        v->grid_v = u16_01(r[6]);
        v->grid_a = s16_01(r[9]);
        v->temp_c = s16_01(r[14]);
    } else if (block == 2) {
        v->pv_w = s32_01(&regs[0]);          // 31058
        v->e_total_kwh = u32_01(&regs[2]);   // 31060
    }
}

void gw_decode(gw_proto_t proto, int block, const uint16_t *regs, gw_values_t *v)
{
    if (proto == GW_PROTO_VPP) decode_vpp(block, regs, v);
    else decode_rtu2(block, regs, v);
}

void gw_build_request(uint8_t addr, uint16_t start, uint16_t count, uint8_t out[GW_REQ_LEN])
{
    out[0] = addr;
    out[1] = 0x04;
    out[2] = (uint8_t)(start >> 8);
    out[3] = (uint8_t)start;
    out[4] = (uint8_t)(count >> 8);
    out[5] = (uint8_t)count;
    uint16_t c = mb_crc16(out, 6);
    out[6] = (uint8_t)c;                     // CRC: low byte first
    out[7] = (uint8_t)(c >> 8);
}

gw_result_t gw_parse_response(const uint8_t *buf, size_t n, uint8_t addr, uint16_t count, uint16_t *regs, int *exc)
{
    *exc = 0;
    if (n < 5) return GW_SHORT;
    bool is_exc = buf[1] == (0x04 | 0x80);
    size_t len = is_exc ? 5 : 5 + 2 * (size_t)count;
    if (n < len) return GW_SHORT;
    uint16_t c = mb_crc16(buf, len - 2);
    if (buf[len - 2] != (uint8_t)c || buf[len - 1] != (uint8_t)(c >> 8)) return GW_CRC;
    if (buf[0] != addr) return GW_UNEXPECTED;
    if (is_exc) {
        *exc = buf[2];
        return GW_EXCEPTION;
    }
    if (buf[1] != 0x04 || buf[2] != 2 * count) return GW_UNEXPECTED;
    for (uint16_t i = 0; i < count; i++) regs[i] = (uint16_t)((buf[3 + 2 * i] << 8) | buf[4 + 2 * i]);
    return GW_OK;
}
