// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "sdm_core.h"

#include <math.h>
#include <string.h>

static float nz(float v, float dflt) { return isnan(v) ? dflt : v; }

bool sdm_values_from_dsmr(const dsmr_values_t *d, const sdm_config_t *cfg, sdm_values_t *o)
{
    float net = dsmr_net_power_w(d);
    if (isnan(net)) return false;
    memset(o, 0, sizeof(*o));
    float sgn = cfg->invert_sign ? -1.0f : 1.0f;
    float total = (net + cfg->offset_w) * sgn;

    float u[3];
    int nu = 0;
    float usum = 0;
    for (int k = 0; k < 3; k++) {
        u[k] = d->u_l_v[k];
        if (!isnan(u[k]) && u[k] > 50.0f) { usum += u[k]; nu++; }
    }
    float uavg = nu ? usum / (float)nu : 230.0f;
    for (int k = 0; k < 3; k++) {
        if (isnan(u[k]) || u[k] <= 50.0f) u[k] = uavg;
    }

    if (cfg->model == SDM_MODEL_SINGLE) {
        o->u[0] = uavg;
        o->p[0] = total;
        o->i[0] = fabsf(total) / uavg;
        o->va[0] = fabsf(total);
        o->var[0] = 0.0f;
        o->pf[0] = (total < 0) ? -1.0f : 1.0f;
        o->u[1] = o->u[2] = 0.0f;
    } else {
        float sum_phase = 0.0f;
        bool have_phase = true;
        for (int k = 0; k < 3; k++) {
            float pk = dsmr_net_power_phase_w(d, k);
            if (isnan(pk)) have_phase = false;
            o->p[k] = nz(pk, 0.0f);
            sum_phase += o->p[k];
        }
        if (!have_phase) {
            // spread the total evenly if the meter does not report per-phase power
            for (int k = 0; k < 3; k++) o->p[k] = net / 3.0f;
            sum_phase = net;
        }
        // keep the phase values consistent with the (offset) total
        float corr = (cfg->offset_w) / 3.0f;
        for (int k = 0; k < 3; k++) {
            o->p[k] = (o->p[k] + corr) * sgn;
            o->u[k] = u[k];
            o->i[k] = !isnan(d->i_l_a[k]) ? d->i_l_a[k] : fabsf(o->p[k]) / u[k];
            o->va[k] = fabsf(o->p[k]);
            o->var[k] = 0.0f;
            o->pf[k] = (o->p[k] < 0) ? -1.0f : 1.0f;
        }
        (void)sum_phase;
    }
    o->p_total = total;
    o->va_total = fabsf(total);
    o->var_total = 0.0f;
    o->pf_total = (total < 0) ? -1.0f : 1.0f;
    o->freq = 50.0f;
    o->e_import_kwh = nz(d->e_import_kwh, 0.0f);
    o->e_export_kwh = nz(d->e_export_kwh, 0.0f);
    if (cfg->invert_sign) {
        float t = o->e_import_kwh;
        o->e_import_kwh = o->e_export_kwh;
        o->e_export_kwh = t;
    }
    return true;
}

uint16_t mb_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

// ---- register map -------------------------------------------------------------
// Input registers (function 04): IEEE754 float, big-endian, 2 registers per value.
static bool input_float(uint16_t a, const sdm_values_t *v, float *out)
{
    switch (a) {
    case 0x0000: *out = v->u[0]; return true;
    case 0x0002: *out = v->u[1]; return true;
    case 0x0004: *out = v->u[2]; return true;
    case 0x0006: *out = v->i[0]; return true;
    case 0x0008: *out = v->i[1]; return true;
    case 0x000A: *out = v->i[2]; return true;
    case 0x000C: *out = v->p[0]; return true;
    case 0x000E: *out = v->p[1]; return true;
    case 0x0010: *out = v->p[2]; return true;
    case 0x0012: *out = v->va[0]; return true;
    case 0x0014: *out = v->va[1]; return true;
    case 0x0016: *out = v->va[2]; return true;
    case 0x0018: *out = v->var[0]; return true;
    case 0x001A: *out = v->var[1]; return true;
    case 0x001C: *out = v->var[2]; return true;
    case 0x001E: *out = v->pf[0]; return true;
    case 0x0020: *out = v->pf[1]; return true;
    case 0x0022: *out = v->pf[2]; return true;
    case 0x0024: case 0x0026: case 0x0028: *out = 0.0f; return true;          // phase angle
    case 0x002A: *out = (v->u[0] + v->u[1] + v->u[2]) / 3.0f; return true;  // avg L-N volts (630)
    case 0x002E: *out = (v->i[0] + v->i[1] + v->i[2]) / 3.0f; return true;  // avg current
    case 0x0030: *out = v->i[0] + v->i[1] + v->i[2]; return true;           // sum current
    case 0x0034: *out = v->p_total; return true;                             // total system power
    case 0x0038: *out = v->va_total; return true;
    case 0x003C: *out = v->var_total; return true;
    case 0x003E: *out = v->pf_total; return true;
    case 0x0042: *out = 0.0f; return true;                                   // total phase angle
    case 0x0046: *out = v->freq; return true;
    case 0x0048: *out = v->e_import_kwh; return true;
    case 0x004A: *out = v->e_export_kwh; return true;
    case 0x004C: case 0x004E: *out = 0.0f; return true;                     // reactive energy
    case 0x0054: *out = v->p_total; return true;                             // total system power demand
    case 0x0056: *out = v->p_total; return true;                             // max demand (approx)
    case 0x0156: *out = v->e_import_kwh + v->e_export_kwh; return true;      // total active energy
    case 0x0158: *out = 0.0f; return true;
    case 0x0180: *out = v->e_import_kwh; return true;                        // import (resettable)
    case 0x0182: *out = v->e_export_kwh; return true;
    default: return false;
    }
}

// Holding registers (function 03): Eastron set-up values (floats) + serial number.
static bool holding_word(uint16_t a, const sdm_config_t *cfg, uint16_t *w)
{
    union { float f; uint32_t u; } c;
    switch (a & 0xFFFE) {
    case 0x0014: c.f = (float)cfg->slave_addr; break;   // Modbus address
    case 0x001C: c.f = 2.0f; break;                     // baud code: 2 = 9600 (Eastron coding)
    case 0x0012: c.f = 0.0f; break;                     // parity/stop: 0 = 1 stop, no parity
    case 0x000A: c.f = 60.0f; break;                    // demand period
    case 0xFC00: c.u = cfg->serial; break;              // serial number (uint32)
    case 0xFC02: c.u = 0; break;                        // meter code (unknown -> 0)
    default: return false;
    }
    *w = (a & 1) ? (uint16_t)(c.u & 0xFFFF) : (uint16_t)(c.u >> 16);
    return true;
}

static size_t exception(uint8_t addr, uint8_t fn, uint8_t code, uint8_t *resp)
{
    resp[0] = addr;
    resp[1] = (uint8_t)(fn | 0x80);
    resp[2] = code;
    uint16_t crc = mb_crc16(resp, 3);
    resp[3] = (uint8_t)(crc & 0xFF);
    resp[4] = (uint8_t)(crc >> 8);
    return 5;
}

mb_action_t mb_handle_request(const uint8_t *req, size_t len, const sdm_config_t *cfg,
                              const sdm_values_t *vals, uint8_t *resp, size_t resp_cap,
                              size_t *resp_len, mb_info_t *info)
{
    memset(info, 0, sizeof(*info));
    *resp_len = 0;
    if (len < 4) return MB_IGNORE;
    uint16_t crc = mb_crc16(req, len - 2);
    if (req[len - 2] != (crc & 0xFF) || req[len - 1] != (crc >> 8)) {
        info->crc_error = true;
        return MB_IGNORE;
    }
    if (req[0] != cfg->slave_addr) {          // broadcasts (0) are never answered in Modbus
        info->wrong_addr = true;
        return MB_IGNORE;
    }
    info->function = req[1];
    if (!vals) return MB_IGNORE;               // no values: behave like a disconnected meter

    if (req[1] != 0x03 && req[1] != 0x04) {
        info->exception = true;
        *resp_len = exception(req[0], req[1], 0x01, resp);   // illegal function
        return MB_RESPOND;
    }
    if (len != 8) return MB_IGNORE;
    uint16_t start = (uint16_t)((req[2] << 8) | req[3]);
    uint16_t count = (uint16_t)((req[4] << 8) | req[5]);
    info->start = start;
    info->count = count;
    if (count == 0 || count > 125 || (size_t)(5 + 2 * count) > resp_cap) {
        info->exception = true;
        *resp_len = exception(req[0], req[1], 0x03, resp);   // illegal data value
        return MB_RESPOND;
    }

    resp[0] = req[0];
    resp[1] = req[1];
    resp[2] = (uint8_t)(2 * count);
    for (uint16_t k = 0; k < count; k++) {
        uint16_t a = (uint16_t)(start + k);
        uint16_t w = 0;
        bool known;
        if (req[1] == 0x04) {
            float f = 0.0f;
            known = input_float((uint16_t)(a & 0xFFFE), vals, &f);
            union { float f; uint32_t u; } c;
            c.f = known ? f : 0.0f;
            w = (a & 1) ? (uint16_t)(c.u & 0xFFFF) : (uint16_t)(c.u >> 16);
        } else {
            known = holding_word(a, cfg, &w);
        }
        if (!known && !info->unknown_regs) {
            info->unknown_regs = true;
            info->first_unknown = a;
        }
        resp[3 + 2 * k] = (uint8_t)(w >> 8);
        resp[4 + 2 * k] = (uint8_t)(w & 0xFF);
    }
    size_t n = 3 + 2 * (size_t)count;
    uint16_t c2 = mb_crc16(resp, n);
    resp[n] = (uint8_t)(c2 & 0xFF);
    resp[n + 1] = (uint8_t)(c2 >> 8);
    *resp_len = n + 2;
    return MB_RESPOND;
}
