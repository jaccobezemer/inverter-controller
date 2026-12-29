// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Growatt inverter as Modbus RTU slave: requests, response check and register decoding. No ESP-IDF
// dependencies (tested on the PC in test/test_growatt.c).
//
// The register maps come from transcriptions of Growatt's protocol documents by others, not from
// Growatt itself (links in README.md). Compare with "tools/modbus_poll.py --mode raw" when in doubt.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    GW_PROTO_RTU2 = 0,   // input registers 3000+ (MIN TL-X/XH), port SYN
    GW_PROTO_VPP = 1,    // input registers 31000+ (VPP protocol), port RS485
} gw_proto_t;

// A value the inverter (or this protocol) does not supply is NAN.
typedef struct {
    int status;                    // raw status register
    int fault, warning;            // main codes, 0 = none, -1 = not read
    float pv_w;                    // PV power, all strings
    float pv_v[2], pv_a[2], pv_str_w[2];
    float ac_w;                    // AC power of the inverter
    float grid_v, grid_a, grid_hz;
    float e_today_kwh, e_total_kwh;
    float epv_today_kwh[2], epv_total_kwh[2];   // DC energy per string
    float epv_all_today_kwh, epv_all_total_kwh; // DC energy, all strings (today = PV1 + PV2)
    float temp_c, ipm_c;           // inverter, power module (IPM)
    float work_h;                  // hours in operation
} gw_values_t;

typedef struct {
    uint16_t start, count;
} gw_block_t;

#define GW_MAX_BLOCKS 3
#define GW_MAX_REGS   63           // largest block

// Register blocks to read for this protocol. Block 0 is required, the others are optional.
int gw_blocks(gw_proto_t proto, const gw_block_t **blocks);

void gw_values_clear(gw_values_t *v);

// Put the registers of one block into v.
void gw_decode(gw_proto_t proto, int block, const uint16_t *regs, gw_values_t *v);

#define GW_REQ_LEN 8
// FC04 request: read input registers.
void gw_build_request(uint8_t addr, uint16_t start, uint16_t count, uint8_t out[GW_REQ_LEN]);

typedef enum { GW_OK, GW_SHORT, GW_CRC, GW_EXCEPTION, GW_UNEXPECTED } gw_result_t;

// Check a response to gw_build_request and copy the registers. exc = exception code (or 0).
gw_result_t gw_parse_response(const uint8_t *buf, size_t n, uint8_t addr, uint16_t count, uint16_t *regs, int *exc);
