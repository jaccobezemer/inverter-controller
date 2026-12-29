// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Eastron SDM meter emulation core: register map + Modbus RTU request handling.
// Portable C, no ESP-IDF dependencies (unit-testable on a PC).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsmr.h"

typedef enum {
    SDM_MODEL_SINGLE = 0,   // SDM120/SDM230-style: total net power in the L1 registers
    SDM_MODEL_THREE = 1,    // SDM630-style: per-phase values + system totals
} sdm_model_t;

typedef struct {
    float u[3], i[3], p[3], va[3], var[3], pf[3];
    float p_total, va_total, var_total, pf_total;
    float freq;
    float e_import_kwh, e_export_kwh;
} sdm_values_t;

typedef struct {
    sdm_model_t model;
    bool invert_sign;        // SDM convention: + = import from grid. Set if the inverter expects the opposite.
    float offset_w;          // added to the total net power (e.g. +30 W keeps a small import margin)
    uint8_t slave_addr;
    uint32_t serial;         // returned at holding register 0xFC00
} sdm_config_t;

// Convert P1 values into SDM register values. Returns false if no usable power value.
bool sdm_values_from_dsmr(const dsmr_values_t *d, const sdm_config_t *cfg, sdm_values_t *out);

typedef enum {
    MB_IGNORE = 0,       // not for us / CRC error / malformed: send nothing
    MB_RESPOND,          // resp/resp_len filled
} mb_action_t;

typedef struct {
    uint8_t function;
    uint16_t start;
    uint16_t count;
    bool crc_error;
    bool wrong_addr;
    bool unknown_regs;       // at least one requested register is not in the map (answered with 0)
    uint16_t first_unknown;
    bool exception;          // an exception response was produced
} mb_info_t;

// CRC-16/MODBUS (init 0xFFFF, poly 0xA001 reflected). Appended low byte first.
uint16_t mb_crc16(const uint8_t *data, size_t len);

// Handle one complete RTU request frame. vals may be NULL -> no response (meter "offline").
mb_action_t mb_handle_request(const uint8_t *req, size_t len, const sdm_config_t *cfg,
                              const sdm_values_t *vals, uint8_t *resp, size_t resp_cap,
                              size_t *resp_len, mb_info_t *info);
