// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Inverter Controller settings: defaults from menuconfig, changed on the web page (stored in NVS).
// Pins stay in menuconfig / radio_config.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cfg_store.h"

enum { LINK_UDP = 0, LINK_ESPNOW = 1 };

typedef struct {
    char hostname[32];
    int32_t link;              // LINK_UDP / LINK_ESPNOW
    int32_t standalone;        // ESP-NOW without WiFi connection, fixed channel
    int32_t channel;           // ESP-NOW channel when standalone
    int32_t maint_ap;          // standalone: maintenance AP always on (otherwise via button GPIO0)
    int32_t radio;             // CC1101 on
    int32_t drate;             // cc1101_drate_t
    int32_t radio_diag;        // extra radio diagnostics (status page), off by default
    int32_t udp_port;
    char mdns_service[24];
    int32_t require_crc;
    int32_t stale_ms;
    int32_t model;             // sdm_model_t
    int32_t slave_addr;
    int32_t baud;
    int32_t invert_sign;
    int32_t offset_w;
    int32_t ctl;               // central control: Sessy battery first, then curtail the inverter
    char sessy_host[64];
    char sessy_user[33];
    char sessy_pass[65];
    int32_t sessy_max;         // W, highest charge power of the Sessy
    int32_t ctl_margin;        // W, export that remains while curtailing
    int32_t ctl_gain;          // %, part of the deviation shown to the inverter
    int32_t inv;               // read the inverter over the second RS485 bus
    int32_t inv_proto;         // gw_proto_t
    int32_t inv_addr;
    int32_t inv_baud;
    int32_t inv_interval;      // s
    int32_t mqtt;              // publish the inverter values (Home Assistant)
    char mqtt_host[64];
    int32_t mqtt_port;
    char mqtt_user[33];
    char mqtt_pass[65];
    int32_t backlight;         // %
    int32_t rotate;            // 180 degrees
} emu_settings_t;

extern emu_settings_t g_set;
extern const cfg_table_t g_set_table;

void settings_load(void);

// ESP-NOW without WiFi connection (only meaningful with link ESP-NOW)
static inline bool set_standalone(void)
{
    return g_set.link == LINK_ESPNOW && g_set.standalone;
}
