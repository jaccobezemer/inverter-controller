// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// LilyGO T-Display S3 (ST7789 170x320, 8-bit i80) with LVGL: shows the received P1 data.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    // P1 (DSMR) values; NAN when not in the telegram
    bool p1_seen;            // at least one good telegram received
    bool p1_fresh;           // younger than the "max. leeftijd P1-data" setting
    int64_t p1_age_ms;       // -1 = never
    float net_w;             // + = afname (import), - = teruglevering (export)
    float import_w, export_w;
    float phase_w[3];        // net per phase, + = import
    float u_v[3];
    float e_import_kwh, e_export_kwh;

    float reported_w;        // total power the controller reports to the inverter (offset/sign applied)
    bool reported_no_p1;     // no recent P1 data: reported_w is the fixed value for full power

    bool wifi_up;
    bool setup_mode;         // no WiFi credentials: setup AP is running
    char ip[16];
    const char *hostname;

    bool inverter_polling;   // inverter polled us during the last 10 s
    uint32_t telegrams_ok, telegrams_bad;
    uint32_t polls, answered, polls_no_p1, crc_err, other_addr, exceptions;

    // P1 links: CC1101 radio (on/off) + one WiFi method (UDP or ESP-NOW), see settings.h
    int p1_source;           // 0 = none yet, 1 = radio, 2 = WiFi/UDP, 3 = ESP-NOW
    int wifi_link;           // 1 = UDP, 2 = ESP-NOW
    int espnow_channel;      // > 0: no WiFi connection, ESP-NOW on this fixed channel
    bool maint_ap;           // maintenance AP on (192.168.4.1)
    const char *maint_ap_ssid;
    bool radio_enabled;      // radio switched on in the settings
    bool radio_present;      // CC1101 found at start-up
    int64_t radio_age_ms;    // -1 = never received
    int radio_rssi;          // dBm of the last packet
    int radio_noise;         // noise floor between packets, dBm (0 = unknown)
    uint32_t radio_ok, radio_bad, radio_lost, udp_ignored;   // radio_lost: missed on all links
    bool espnow_on;          // ESP-NOW receiving
    int64_t espnow_age_ms;   // -1 = never received
    int espnow_rssi;
    uint32_t espnow_ok, espnow_bad;
} display_snapshot_t;

// Initialise backlight, LCD and LVGL and build the screens. On failure the controller keeps running
// without a display (display_update() then does nothing).
esp_err_t display_init(int backlight_pct, bool rotate_180);

// Change the backlight brightness (%) while running. Does nothing without a working display.
void display_set_backlight(int pct);

// Refresh the labels from a snapshot. Safe to call from any task.
void display_update(const display_snapshot_t *s);

// Called (from the LVGL task) when the right button (GPIO14) is held for 5 s.
void display_set_long_press_cb(void (*cb)(void));
