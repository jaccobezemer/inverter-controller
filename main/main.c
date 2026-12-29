// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Inverter Controller: emulates an SDM meter for Growatt export limitation.
// Receives P1 data from the P1 sender and answers Modbus RTU polls of the inverter on RS485 as if
// it were an Eastron SDM meter at the grid connection point. P1 links (settings.h, web page):
//   - CC1101 radio (on/off): encrypted value packet (AES-CCM, radio_crypt.h)
//   - WiFi, one of: UDP (raw DSMR telegram, announced via mDNS) or ESP-NOW (the same encrypted
//     value packet as the radio, broadcast)
// Optional: reads the inverter over a second RS485 bus (growatt.h) and publishes the values to Home
// Assistant (ha_mqtt.h).
// Optional: central control (regel.h), the inverter is curtailed only when the Sessy battery (sessy.h)
// does not take the surplus any more.
// Web page on port 80 (webui.h): status, settings, firmware update over WiFi.

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "cc1101.h"
#include "display.h"
#include "dsmr.h"
#include "growatt.h"
#include "ha_mqtt.h"
#include "maint_ap.h"
#include "p1_radio.h"
#include "radio_config.h"
#include "radio_crypt.h"
#include "regel.h"
#include "sdm_core.h"
#include "sessy.h"
#include "settings.h"
#include "webui.h"
#include "wifi_setup.h"

static const char *TAG = "sdm-emu";

#define MAINT_BUTTON_GPIO 0        // BOOT button: maintenance AP on/off (ESP-NOW without WiFi)

// ------------------------------------------------------------------ shared state
static SemaphoreHandle_t s_lock;
static sdm_values_t s_vals;
static int64_t s_vals_us = 0;          // esp_timer time of last good telegram (0 = never)
static sdm_config_t s_cfg;
static dsmr_values_t s_dsmr;           // last good telegram, for the display
static regel_t s_regel;                // central control (under s_lock)
static bool s_wifi_up = false;         // these three under s_lock
static char s_ip[16] = "";
static bool s_setup_mode = false;     // no WiFi credentials: SoftAP + web form

typedef enum { SRC_NONE = 0, SRC_RADIO, SRC_UDP, SRC_ESPNOW } p1_source_t;   // numbers: display.h
static p1_source_t s_src = SRC_NONE;   // source of the last accepted P1 data (under s_lock)
static int64_t s_radio_us = 0;         // time of the last good radio packet (0 = never)
static bool s_radio_ok = false;        // CC1101 found and in RX
static bool s_espnow_on = false;       // ESP-NOW receiving (WiFi method ESP-NOW)
static int64_t s_espnow_us = 0;        // time of the last valid ESP-NOW frame (0 = never)
static bool s_crypt_ok = false;        // AES ready (radio and ESP-NOW)

static struct {
    uint32_t telegrams_ok, telegrams_bad, polls, answered, polls_no_p1, crc_err, other_addr, exceptions;
    uint32_t radio_ok, radio_bad, radio_lost, udp_ignored;   // radio_lost: missed on all links
    uint32_t espnow_ok, espnow_bad;
    int64_t last_poll_us;               // 0 = never polled
    int radio_rssi, espnow_rssi;
    int radio_noise;                    // median RSSI between packets over 10 s (0 = unknown)
    // Receiver diagnostics, over all packets with a valid CRC (also those the decryption rejects)
    int radio_lqi;                      // LQI of the last packet (0..127, lower = cleaner)
    int radio_foff_hz, radio_foff_min, radio_foff_max;   // frequency offset: last, lowest, highest
    uint32_t radio_silences;            // gaps of more than RADIO_SILENCE_MS between packets
    int64_t radio_silence_last_ms, radio_silence_max_ms, radio_silence_end_us;
    float last_net_w;
} s_stats;

// ------------------------------------------------------------------ WiFi
// Station wanted: stored credentials and not standalone (also true after a join from the page).
static volatile bool s_sta_on = false;

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_sta_on) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_wifi_up = false;
        s_ip[0] = '\0';
        xSemaphoreGive(s_lock);
        if (!s_sta_on || wifi_join_busy()) return;   // setup / standalone, or the page is joining
        ESP_LOGW(TAG, "WiFi verbroken, opnieuw verbinden");
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!wifi_join_busy()) esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        if (g_set.link == LINK_UDP)
            ESP_LOGI(TAG, "IP-adres: " IPSTR " (UDP-poort %d), webpagina http://" IPSTR, IP2STR(&e->ip_info.ip),
                     (int)g_set.udp_port, IP2STR(&e->ip_info.ip));
        else
            ESP_LOGI(TAG, "IP-adres: " IPSTR ", webpagina http://" IPSTR, IP2STR(&e->ip_info.ip),
                     IP2STR(&e->ip_info.ip));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        s_wifi_up = true;
        xSemaphoreGive(s_lock);
    }
}

// Returns true when connecting as station (or standalone ESP-NOW), false when the setup AP was started.
static bool wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    // In every mode: a network picked on the web page can be joined without a restart.
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));

    if (set_standalone()) {
        // No access point and no stored credentials needed: listen for ESP-NOW on a fixed channel.
        // The maintenance AP (button GPIO0, or always) makes the web page reachable at 192.168.4.1.
        esp_netif_set_hostname(esp_netif_create_default_wifi_sta(), g_set.hostname);
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_start());
        esp_wifi_set_ps(WIFI_PS_NONE);
        ESP_ERROR_CHECK(esp_wifi_set_channel((uint8_t)g_set.channel, WIFI_SECOND_CHAN_NONE));
        ESP_LOGI(TAG, "Zonder WiFi-verbinding: ESP-NOW op kanaal %d", (int)g_set.channel);
        maint_ap_init(g_set.hostname, (int)g_set.channel, g_set.maint_ap);
        return true;
    }

    char ssid[33], pass[65];
    if (!wifi_creds_load(ssid, sizeof(ssid), pass, sizeof(pass))) {
        // No credentials stored: open SoftAP with the web page on it (see wifi_setup.h). The station
        // interface exists already so the page can scan and join.
        esp_netif_create_default_wifi_ap();
        esp_netif_set_hostname(esp_netif_create_default_wifi_sta(), g_set.hostname);
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));
        wifi_config_t ap = {
            .ap = {
                .ssid = WIFI_SETUP_AP_SSID,
                .ssid_len = (uint8_t)strlen(WIFI_SETUP_AP_SSID),
                .channel = 1,
                .max_connection = 4,
                .authmode = WIFI_AUTH_OPEN,
            },
        };
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
        ESP_ERROR_CHECK(esp_wifi_start());
        esp_wifi_set_ps(WIFI_PS_NONE);
        ESP_LOGW(TAG, "Geen WiFi-gegevens");
        wifi_setup_ap_started();
        return false;
    }

    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(netif, g_set.hostname);
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    s_sta_on = true;
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    // Lowest latency for incoming UDP: no modem sleep.
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "Verbinden met WiFi '%s'", ssid);
    return true;
}

// ------------------------------------------------------------------ mDNS
// Hostname <hostname>.local; with UDP also announce "<service>._udp" so the P1 sender finds this
// receiver without a fixed IP address.
static void mdns_setup(void)
{
    static bool done = false;
    if (done) return;
    done = true;
    ESP_ERROR_CHECK(mdns_init());
    mdns_hostname_set(g_set.hostname);
    mdns_instance_name_set("Inverter Controller");
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    if (g_set.link == LINK_UDP) {
        mdns_txt_item_t txt[] = {{"rol", "inverter-controller"}};
        ESP_ERROR_CHECK(mdns_service_add("Inverter Controller", g_set.mdns_service, "_udp", (uint16_t)g_set.udp_port,
                                         txt, sizeof(txt) / sizeof(txt[0])));
        ESP_LOGI(TAG, "mDNS: %s.local, service %s._udp poort %d", g_set.hostname, g_set.mdns_service,
                 (int)g_set.udp_port);
    } else {
        ESP_LOGI(TAG, "mDNS: %s.local", g_set.hostname);
    }
}

// Without recent P1 data the inverter must deliver all it can: it gets to see this much import, more
// than any inverter this meter is meant for (2.5-6 kW) can deliver.
#define NO_P1_IMPORT_W 6000.0f

typedef enum { METER_SILENT, METER_P1, METER_NO_P1 } meter_mode_t;

// Call with s_lock held.
static bool p1_is_fresh(void)
{
    return s_vals_us != 0 && (esp_timer_get_time() - s_vals_us) < (int64_t)g_set.stale_ms * 1000;
}

// The register values for the inverter. Call with s_lock held. Silent only just after the start: the
// first P1 data is then still on its way, and the energy counters would jump from 0.
static meter_mode_t meter_values(sdm_values_t *v)
{
    if (p1_is_fresh()) {
        *v = s_vals;
        return METER_P1;
    }
    if (s_vals_us == 0 && esp_timer_get_time() < (int64_t)g_set.stale_ms * 1000) return METER_SILENT;
    dsmr_values_t d = s_dsmr;                      // energy counters and voltages: the last known ones
    d.p_import_w = NO_P1_IMPORT_W;
    d.p_export_w = 0.0f;
    for (int k = 0; k < 3; k++) d.p_import_l_w[k] = d.p_export_l_w[k] = d.i_l_a[k] = NAN;
    return sdm_values_from_dsmr(&d, &s_cfg, v) ? METER_NO_P1 : METER_SILENT;
}

// Highest charge power: as set in the Sessy itself, or our own setting when it does not tell.
static float sessy_max_w(const sessy_state_t *s)
{
    return s->max_w > 0.0f ? s->max_w : (float)g_set.sessy_max;
}

// Central control: replace the net power by what the inverter should see (regel.h). The energy
// registers and the voltages stay the real ones.
static void control_apply(dsmr_values_t *d)
{
    sessy_state_t ses;
    sessy_get(&ses);
    const regel_sessy_t in = {.ok = ses.fresh, .full = ses.full, .idle = ses.idle, .soc = ses.soc, .charge_w = ses.charge_w};
    const regel_cfg_t c = {.max_charge_w = sessy_max_w(&ses), .margin_w = (float)g_set.ctl_margin,
                           .gain = (float)g_set.ctl_gain / 100.0f};
    float net = dsmr_net_power_w(d);
    if (isnan(net)) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!p1_is_fresh()) s_regel.timing = false;    // first value after a gap: the times start again
    float show = regel_step(&s_regel, &c, &in, net, esp_timer_get_time() / 1000);
    xSemaphoreGive(s_lock);
    show -= s_cfg.offset_w;       // the offset setting does not apply here: ctl_margin takes its place
    d->p_import_w = show > 0.0f ? show : 0.0f;
    d->p_export_w = show < 0.0f ? -show : 0.0f;
    // 3-phase meter: the total is spread evenly over the phases
    for (int k = 0; k < 3; k++) d->p_import_l_w[k] = d->p_export_l_w[k] = d->i_l_a[k] = NAN;
}

// Common path for all links: P1 values -> SDM register values.
static bool accept_p1_values(const dsmr_values_t *d, p1_source_t src)
{
    sdm_values_t v;
    dsmr_values_t shown = *d;
    if (g_set.ctl) control_apply(&shown);
    if (!sdm_values_from_dsmr(&shown, &s_cfg, &v)) return false;
    int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_vals = v;
    s_dsmr = *d;
    s_vals_us = now;
    s_src = src;
    xSemaphoreGive(s_lock);
    s_stats.last_net_w = dsmr_net_power_w(d);
    return true;
}

// ------------------------------------------------------------------ P1 over UDP (WiFi method UDP)
// A telegram may arrive in one datagram or split over several; datagrams are appended until the
// trailer "!XXXX" is complete. A datagram that starts with '/' always starts a new telegram.
#define TG_MAX 4096

static void handle_telegram(const char *tg, size_t len)
{
    dsmr_values_t d;
    dsmr_result_t r = dsmr_parse(tg, len, g_set.require_crc != 0, &d);
    if (r != DSMR_OK) {
        s_stats.telegrams_bad++;
        ESP_LOGW(TAG, "Telegram afgekeurd (code %d, %u bytes)", (int)r, (unsigned)len);
        return;
    }
    // WiFi/UDP is the backup: ignore it while the radio delivers.
    if (s_radio_us != 0 && (esp_timer_get_time() - s_radio_us) < (int64_t)RADIO_PRIMARY_HOLD_MS * 1000) {
        s_stats.udp_ignored++;
        return;
    }
    if (accept_p1_values(&d, SRC_UDP)) s_stats.telegrams_ok++;
    else s_stats.telegrams_bad++;
}

static bool telegram_complete(const char *b, size_t n)
{
    const char *bang = memchr(b, '!', n);
    if (!bang) return false;
    size_t after = n - (size_t)(bang - b) - 1;
    // DSMR 4/5: 4 hex CRC chars after '!'. DSMR 2/3: nothing (then the '!' line ends with CR/LF).
    return after >= 4 || (after >= 1 && (bang[1] == '\r' || bang[1] == '\n'));
}

static void udp_task(void *arg)
{
    (void)arg;
    static char buf[TG_MAX];
    static char dgram[1500 + 1];
    size_t used = 0;
    for (;;) {
        int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)g_set.udp_port),
                                .sin_addr.s_addr = htonl(INADDR_ANY)};
        if (bind(sock, (struct sockaddr *)&a, sizeof(a)) < 0) {
            ESP_LOGE(TAG, "bind UDP %d mislukt", (int)g_set.udp_port);
            close(sock);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        for (;;) {
            int n = recv(sock, dgram, sizeof(dgram) - 1, 0);
            if (n <= 0) break;
            if (dgram[0] == '/' || used + (size_t)n > sizeof(buf)) used = 0;
            memcpy(buf + used, dgram, (size_t)n);
            used += (size_t)n;
            if (telegram_complete(buf, used)) {
                handle_telegram(buf, used);
                used = 0;
            }
        }
        close(sock);
    }
}

// ------------------------------------------------------------------ encrypted frames (radio, ESP-NOW)
// Replay protection: only a (boot, counter) higher than the last accepted one is valid. The
// sender's boot counter is stored here too, so a restart of the controller does not reopen old boots.
// The radio and ESP-NOW carry the same frames: the copy that arrives second is a duplicate.
#define RADIO_OLD_BOOT_ACCEPT 30   // valid packets in a row with an older boot = sender lost its NVS
static uint32_t s_rx_boot;          // last accepted boot counter of the sender (NVS)
static uint32_t s_rx_ctr;           // last accepted packet counter within s_rx_boot (RAM)
static SemaphoreHandle_t s_frame_lock;   // radio task and ESP-NOW task share the state and AES context

typedef enum { FRAME_BAD, FRAME_DUP, FRAME_NEW } frame_result_t;

static const char *src_name(p1_source_t src)
{
    return src == SRC_ESPNOW ? "ESP-NOW" : "Radio";
}

static void rx_boot_save(uint32_t boot)
{
    nvs_handle_t h;
    if (nvs_open("radio", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u32(h, "rx_boot", boot) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

static uint32_t rx_boot_load(void)
{
    nvs_handle_t h;
    uint32_t boot = 0;
    if (nvs_open("radio", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, "rx_boot", &boot);
        nvs_close(h);
    }
    return boot;
}

// Check the tag, decrypt, check for replay and accept the values. Call with s_frame_lock held.
static frame_result_t frame_process(const uint8_t *buf, size_t n, p1_source_t src)
{
    static uint32_t auth_fail = 0, old_boot_streak = 0;
    uint8_t plain[P1_RADIO_PAYLOAD_LEN];
    uint32_t boot, ctr;
    if (!radio_crypt_open(buf, n, plain, &boot, &ctr)) {
        // wrong key, tampered, or an old unencrypted sender
        if (auth_fail++ % 100 == 0)
            ESP_LOGW(TAG, "%s: pakket afgekeurd (sleutel/MIC klopt niet of onversleuteld), %" PRIu32 "x",
                     src_name(src), auth_fail);
        return FRAME_BAD;
    }
    if (boot < s_rx_boot) {
        // Older boot than seen before: a replay, or the sender lost its NVS (boot counter
        // restarted). Only many genuine packets in a row without any newer one mean the latter.
        if (++old_boot_streak < RADIO_OLD_BOOT_ACCEPT) return FRAME_BAD;
        ESP_LOGW(TAG, "Zender is opnieuw begonnen te tellen (opstartteller %" PRIu32 " < %" PRIu32 "), geaccepteerd",
                 boot, s_rx_boot);
        s_rx_boot = 0;                          // falls through as a new boot below
    }
    old_boot_streak = 0;
    if (boot == s_rx_boot) {
        if (ctr == s_rx_ctr) return FRAME_DUP;  // same frame via the other link (or repeated)
        if (ctr < s_rx_ctr) return FRAME_BAD;   // replay
        uint32_t gap = ctr - s_rx_ctr;
        if (s_rx_ctr != 0 && gap > 1 && gap < 1000) s_stats.radio_lost += gap - 1u;
    } else {                                    // sender restarted (or first packet ever)
        ESP_LOGI(TAG, "%s: zender opstartteller %" PRIu32, src_name(src), boot);
        rx_boot_save(boot);
    }
    s_rx_boot = boot;
    s_rx_ctr = ctr;
    dsmr_values_t d;
    uint16_t seq;
    if (!p1_radio_decode(plain, sizeof(plain), &d, &seq)) return FRAME_BAD;
    if (!accept_p1_values(&d, src)) return FRAME_BAD;
    return FRAME_NEW;
}

static frame_result_t frame_handle(const uint8_t *buf, size_t n, p1_source_t src)
{
    xSemaphoreTake(s_frame_lock, portMAX_DELAY);
    frame_result_t r = frame_process(buf, n, src);
    xSemaphoreGive(s_frame_lock);
    return r;
}

// Only needed for the radio and ESP-NOW.
static void crypt_setup(void)
{
    if (!g_set.radio && g_set.link != LINK_ESPNOW) return;
    if (!radio_crypt_init()) {
        ESP_LOGE(TAG, "AES niet beschikbaar: geen radio en geen ESP-NOW");
        return;
    }
    s_rx_boot = rx_boot_load();
    s_frame_lock = xSemaphoreCreateMutex();
    s_crypt_ok = true;
}

// ------------------------------------------------------------------ CC1101 radio
#define NOISE_SAMPLES 64
#define NOISE_WINDOW_US (10LL * 1000 * 1000)

static int cmp_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

// Gap between two packets that counts as a silence (packets come every second).
#define RADIO_SILENCE_MS 10000

static void radio_task(void *arg)
{
    (void)arg;
    uint8_t buf[64];
    int64_t last_pkt_us = 0;                        // last packet with a valid CRC
    // Noise floor: RSSI sampled whenever no packet arrived for 200 ms. The median over 10 s
    // ignores the few samples that fall inside a packet.
    static int noise[NOISE_SAMPLES];
    int n_noise = 0;
    int64_t noise_start = esp_timer_get_time();
    int64_t next_cfg_check = 0;
    uint32_t recals_seen = 0;
    cc1101_start_rx();
    for (;;) {
        int64_t now = esp_timer_get_time();
        // Radio-diagnose (setting, live): count dropped packets; every minute and after each
        // recalibration on silence check whether the chip still has its configuration.
        cc1101_set_diag(g_set.radio_diag);
        if (g_set.radio_diag) {
            uint32_t rc = cc1101_silence_recals();
            if (now >= next_cfg_check || rc != recals_seen) {
                cc1101_check_config();
                next_cfg_check = now + 60LL * 1000 * 1000;
                recals_seen = rc;
            }
        }
        if (now - noise_start >= NOISE_WINDOW_US) {
            if (n_noise > 0) {
                qsort(noise, (size_t)n_noise, sizeof(noise[0]), cmp_int);
                s_stats.radio_noise = noise[n_noise / 2];
            }
            n_noise = 0;
            noise_start = now;
        }
        int rssi = 0;
        uint8_t lqi = 0;
        int n = cc1101_receive(buf, sizeof(buf), &rssi, &lqi, 200);
        if (n == 0) {                               // timeout: nothing received
            int r = cc1101_rssi_now();
            if (r != 0 && n_noise < NOISE_SAMPLES) noise[n_noise++] = r;
            continue;
        }
        if (n > 0) {                                // valid CRC: the RF side worked
            int foff = cc1101_freq_offset_hz();
            bool first = last_pkt_us == 0;
            s_stats.radio_lqi = lqi;
            s_stats.radio_foff_hz = foff;
            if (first || foff < s_stats.radio_foff_min) s_stats.radio_foff_min = foff;
            if (first || foff > s_stats.radio_foff_max) s_stats.radio_foff_max = foff;
            int64_t t = esp_timer_get_time();
            int64_t gap_ms = first ? 0 : (t - last_pkt_us) / 1000;
            if (gap_ms > RADIO_SILENCE_MS) {
                s_stats.radio_silences++;
                s_stats.radio_silence_last_ms = gap_ms;
                s_stats.radio_silence_end_us = t;
                if (gap_ms > s_stats.radio_silence_max_ms) s_stats.radio_silence_max_ms = gap_ms;
                ESP_LOGW(TAG, "Radio weer ontvangen na %.1f s stilte: RSSI %d dBm, frequentiefout %+.1f kHz, "
                         "LQI %u, herkalibraties bij stilte %" PRIu32, (double)gap_ms / 1000.0, rssi,
                         (double)foff / 1000.0, (unsigned)lqi, cc1101_silence_recals());
            } else if (first) {
                ESP_LOGI(TAG, "Radio: eerste pakket, RSSI %d dBm, frequentiefout %+.1f kHz, LQI %u", rssi,
                         (double)foff / 1000.0, (unsigned)lqi);
            }
            last_pkt_us = t;
        }
        if (n < 0 || frame_handle(buf, (size_t)n, SRC_RADIO) == FRAME_BAD) {
            s_stats.radio_bad++;
            continue;
        }
        s_radio_us = esp_timer_get_time();
        s_stats.radio_ok++;
        s_stats.radio_rssi = rssi;
    }
}

static void radio_setup(void)
{
    if (!g_set.radio) {
        ESP_LOGI(TAG, "Radio (CC1101) uit in de instellingen");
        return;
    }
    if (!s_crypt_ok) return;
    cc1101_cfg_t rc = {
        .sck_gpio = RADIO_SCK_GPIO, .mosi_gpio = RADIO_MOSI_GPIO, .miso_gpio = RADIO_MISO_GPIO,
        .csn_gpio = RADIO_CSN_GPIO, .gdo0_gpio = RADIO_GDO0_GPIO,
        .freq_khz = RADIO_FREQ_KHZ, .addr = RADIO_ADDR, .sync1 = RADIO_SYNC1, .sync0 = RADIO_SYNC0,
        .patable = RADIO_PATABLE, .drate = (cc1101_drate_t)g_set.drate,
    };
    if (cc1101_init(&rc) != ESP_OK) {
        ESP_LOGE(TAG, "CC1101 niet beschikbaar: alleen WiFi");
        return;
    }
    s_radio_ok = true;
    ESP_LOGI(TAG, "Radio (CC1101) actief");
    xTaskCreate(radio_task, "radio", 4096, NULL, 9, NULL);
}

// ------------------------------------------------------------------ ESP-NOW (WiFi method ESP-NOW)
// Broadcast frames from the P1 sender on the channel of the access point both are connected to
// (or on the fixed channel without WiFi connection).
typedef struct {
    uint8_t b[RADIO_CRYPT_FRAME_LEN];
    int rssi;
} espnow_pkt_t;

static QueueHandle_t s_espnow_q;

// Runs in the WiFi task: only copy; decrypting and NVS writes happen in espnow_task.
static void espnow_recv_cb(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (len != RADIO_CRYPT_FRAME_LEN || data[0] != RADIO_CRYPT_TYPE) return;   // other ESP-NOW traffic
    espnow_pkt_t p;
    memcpy(p.b, data, RADIO_CRYPT_FRAME_LEN);
    p.rssi = (info && info->rx_ctrl) ? info->rx_ctrl->rssi : 0;
    if (xQueueSend(s_espnow_q, &p, 0) != pdTRUE) s_stats.espnow_bad++;
}

static void espnow_task(void *arg)
{
    (void)arg;
    espnow_pkt_t p;
    for (;;) {
        if (xQueueReceive(s_espnow_q, &p, portMAX_DELAY) != pdTRUE) continue;
        if (frame_handle(p.b, sizeof(p.b), SRC_ESPNOW) == FRAME_BAD) {
            s_stats.espnow_bad++;
            continue;
        }
        s_espnow_us = esp_timer_get_time();
        s_stats.espnow_ok++;
        s_stats.espnow_rssi = p.rssi;
    }
}

static void espnow_setup(void)
{
    if (!s_crypt_ok || s_espnow_on) return;
    s_espnow_q = xQueueCreate(4, sizeof(espnow_pkt_t));
    esp_err_t err = esp_now_init();
    if (err == ESP_OK) err = esp_now_register_recv_cb(espnow_recv_cb);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ESP-NOW starten mislukt: %s", esp_err_to_name(err));
        return;
    }
    xTaskCreate(espnow_task, "espnow", 4096, NULL, 9, NULL);
    s_espnow_on = true;
    if (set_standalone()) ESP_LOGI(TAG, "ESP-NOW actief op vast kanaal %d", (int)g_set.channel);
    else ESP_LOGI(TAG, "ESP-NOW actief (ontvangt op het kanaal van het accesspoint)");
}

// ------------------------------------------------------------------ Modbus RTU slave on RS485
#define UNK_LOG_MAX 16
static uint32_t s_unknown_seen[UNK_LOG_MAX];   // (fn<<24 | start<<8 | count&0xFF) already logged
static int s_unknown_n = 0;

static void log_unknown_once(const mb_info_t *i)
{
    uint32_t key = ((uint32_t)i->function << 24) | ((uint32_t)i->start << 8) | (i->count & 0xFF);
    for (int k = 0; k < s_unknown_n; k++) {
        if (s_unknown_seen[k] == key) return;
    }
    if (s_unknown_n < UNK_LOG_MAX) s_unknown_seen[s_unknown_n++] = key;
    ESP_LOGW(TAG, "Omvormer vraagt onbekend register: fn %02X start 0x%04X aantal %u (eerste onbekend 0x%04X) -> 0 geantwoord",
             i->function, i->start, i->count, i->first_unknown);
}

// Extra wait before the answer, on top of the frame gap (about 7 ms at 9600 baud). A MIN 4200TL-XH2
// rejected the meter (warning 401) when the answer started 1-2 ms after the request and accepted it
// after 20 ms. It polls every 100 ms once it has accepted the meter and gives up after 600 ms.
#define REPLY_DELAY_MS 13

static void modbus_task(void *arg)
{
    (void)arg;
    const uart_port_t port = (uart_port_t)CONFIG_RS485_UART_NUM;
    uart_config_t uc = {
        .baud_rate = (int)g_set.baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(port, 512, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(port, &uc));
    // RTS drives DE + /RE of the transceiver in RS485 half-duplex mode.
    ESP_ERROR_CHECK(uart_set_pin(port, CONFIG_RS485_TX_GPIO, CONFIG_RS485_RX_GPIO, CONFIG_RS485_DE_GPIO,
                                 UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_set_mode(port, UART_MODE_RS485_HALF_DUPLEX));
    // Without a transceiver the RX pin floats and picks up mains hum (seen on a board with a pin
    // header: 50 byte fragments per second). The pull-up keeps it idle; a connected RO output
    // drives it anyway.
    gpio_pullup_en((gpio_num_t)CONFIG_RS485_RX_GPIO);
    // Hand every received byte to the driver immediately; otherwise the driver only flushes the
    // FIFO after its RX timeout and our frame-gap detection would split frames.
    ESP_ERROR_CHECK(uart_set_rx_full_threshold(port, 1));
    ESP_ERROR_CHECK(uart_set_rx_timeout(port, 2));

    // Modbus frame gap = 3.5 character times (11 bits/char). Use at least 2 ms.
    int gap_ms = (int)ceil(3.5 * 11.0 * 1000.0 / g_set.baud) + 2;
    if (gap_ms < 2) gap_ms = 2;
    ESP_LOGI(TAG, "RS485: UART%d %d baud 8N1, TX=%d RX=%d DE=%d, slave-adres %d, frame-gap %d ms",
             (int)port, (int)g_set.baud, CONFIG_RS485_TX_GPIO, CONFIG_RS485_RX_GPIO, CONFIG_RS485_DE_GPIO,
             s_cfg.slave_addr, gap_ms);

    uint8_t req[256];
    uint8_t resp[256];
    for (;;) {
        size_t n = 0;
        // wait for the first byte, then read until the line is silent for one frame gap
        int r = uart_read_bytes(port, req, 1, portMAX_DELAY);
        if (r <= 0) continue;
        n = 1;
        while (n < sizeof(req)) {
            r = uart_read_bytes(port, req + n, 1, pdMS_TO_TICKS(gap_ms));
            if (r <= 0) break;
            n++;
        }
        // Shorter than any Modbus request: noise or a fragment, not a poll.
        if (n < 4) { s_stats.crc_err++; continue; }

        sdm_values_t v = {0};
        xSemaphoreTake(s_lock, portMAX_DELAY);
        meter_mode_t mode = meter_values(&v);
        xSemaphoreGive(s_lock);

        size_t rl = 0;
        mb_info_t info;
        mb_action_t act = mb_handle_request(req, n, &s_cfg, mode != METER_SILENT ? &v : NULL, resp, sizeof(resp),
                                             &rl, &info);
        if (info.crc_error) { s_stats.crc_err++; continue; }
        if (info.wrong_addr) { s_stats.other_addr++; continue; }
        // Only a valid frame for our address counts as a poll (and as "inverter is polling").
        s_stats.polls++;
        s_stats.last_poll_us = esp_timer_get_time();
        if (mode != METER_P1) s_stats.polls_no_p1++;
        if (act == MB_IGNORE) continue;
        vTaskDelay(pdMS_TO_TICKS(REPLY_DELAY_MS));
        uart_write_bytes(port, resp, rl);
        uart_wait_tx_done(port, pdMS_TO_TICKS(100));
        s_stats.answered++;
        if (info.exception) s_stats.exceptions++;
        if (info.unknown_regs) log_unknown_once(&info);
        ESP_LOGD(TAG, "poll fn %02X start 0x%04X n %u", info.function, info.start, info.count);
    }
}

// ------------------------------------------------------------------ status
static void status_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        int64_t age_ms = s_vals_us ? (esp_timer_get_time() - s_vals_us) / 1000 : -1;
        bool fresh = p1_is_fresh();
        xSemaphoreGive(s_lock);
        char wifi[96];
        if (g_set.link == LINK_UDP)
            snprintf(wifi, sizeof(wifi), "UDP genegeerd (radio actief) %lu", (unsigned long)s_stats.udp_ignored);
        else
            snprintf(wifi, sizeof(wifi), "ESP-NOW %s: ok %lu, fout %lu, RSSI %d dBm", s_espnow_on ? "aan" : "UIT",
                     (unsigned long)s_stats.espnow_ok, (unsigned long)s_stats.espnow_bad, s_stats.espnow_rssi);
        ESP_LOGI(TAG, "radio %s: ok %lu, fout %lu, RSSI %d dBm, ruis %d dBm | gemist (alle routes) %lu | %s",
                 !g_set.radio ? "uit" : (s_radio_ok ? "aan" : "NIET GEVONDEN"), (unsigned long)s_stats.radio_ok,
                 (unsigned long)s_stats.radio_bad, s_stats.radio_rssi, s_stats.radio_noise,
                 (unsigned long)s_stats.radio_lost, wifi);
        ESP_LOGI(TAG, "net %.0f W | telegrammen ok %lu fout %lu | polls %lu beantwoord %lu "
                      "(zonder P1-data %lu, CRC-fout/ruis %lu, ander adres %lu, exceptions %lu) | data %" PRId64 " ms oud",
                 fresh ? s_stats.last_net_w : NAN, (unsigned long)s_stats.telegrams_ok, (unsigned long)s_stats.telegrams_bad,
                 (unsigned long)s_stats.polls, (unsigned long)s_stats.answered,
                 (unsigned long)s_stats.polls_no_p1, (unsigned long)s_stats.crc_err,
                 (unsigned long)s_stats.other_addr, (unsigned long)s_stats.exceptions, age_ms);
        if (!fresh) ESP_LOGW(TAG, "Geen verse P1-data: de omvormer krijgt %.0f W afname te zien", (double)NO_P1_IMPORT_W);
    }
}

// ------------------------------------------------------------------ snapshot (display + web page)
static void snapshot_fill(display_snapshot_t *s)
{
    memset(s, 0, sizeof(*s));
    int64_t now = esp_timer_get_time();

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s->p1_seen = s_vals_us != 0;
    s->p1_age_ms = s->p1_seen ? (now - s_vals_us) / 1000 : -1;
    s->p1_fresh = p1_is_fresh();
    sdm_values_t v = {0};
    meter_mode_t mode = meter_values(&v);
    s->reported_w = mode == METER_SILENT ? NAN : v.p_total;
    s->reported_no_p1 = mode == METER_NO_P1;
    if (s->p1_fresh) {
        s->net_w = dsmr_net_power_w(&s_dsmr);
        s->import_w = s_dsmr.p_import_w;
        s->export_w = s_dsmr.p_export_w;
        for (int k = 0; k < 3; k++) {
            s->phase_w[k] = dsmr_net_power_phase_w(&s_dsmr, k);
            s->u_v[k] = s_dsmr.u_l_v[k];
        }
        s->e_import_kwh = s_dsmr.e_import_kwh;
        s->e_export_kwh = s_dsmr.e_export_kwh;
    } else {                                       // old values are not shown
        s->net_w = s->import_w = s->export_w = NAN;
        s->e_import_kwh = s->e_export_kwh = NAN;
        for (int k = 0; k < 3; k++) s->phase_w[k] = s->u_v[k] = NAN;
    }
    s->wifi_up = s_wifi_up;
    s->setup_mode = s_setup_mode;
    s->p1_source = (int)s_src;
    strlcpy(s->ip, s_ip, sizeof(s->ip));
    xSemaphoreGive(s_lock);

    s->hostname = g_set.hostname;
    s->telegrams_ok = s_stats.telegrams_ok;
    s->telegrams_bad = s_stats.telegrams_bad;
    s->polls = s_stats.polls;
    s->answered = s_stats.answered;
    s->polls_no_p1 = s_stats.polls_no_p1;
    s->crc_err = s_stats.crc_err;
    s->other_addr = s_stats.other_addr;
    s->exceptions = s_stats.exceptions;
    s->inverter_polling = s_stats.last_poll_us != 0 && (now - s_stats.last_poll_us) < 10LL * 1000 * 1000;
    s->wifi_link = g_set.link == LINK_UDP ? 1 : 2;
    s->espnow_channel = set_standalone() ? (int)g_set.channel : 0;
    s->maint_ap = maint_ap_active();
    s->maint_ap_ssid = maint_ap_ssid();
    s->radio_enabled = g_set.radio != 0;
    s->radio_present = s_radio_ok;
    s->radio_age_ms = s_radio_us ? (now - s_radio_us) / 1000 : -1;
    s->radio_rssi = s_stats.radio_rssi;
    s->radio_noise = s_stats.radio_noise;
    s->radio_ok = s_stats.radio_ok;
    s->radio_bad = s_stats.radio_bad;
    s->radio_lost = s_stats.radio_lost;
    s->udp_ignored = s_stats.udp_ignored;
    s->espnow_on = s_espnow_on;
    s->espnow_age_ms = s_espnow_us ? (now - s_espnow_us) / 1000 : -1;
    s->espnow_rssi = s_stats.espnow_rssi;
    s->espnow_ok = s_stats.espnow_ok;
    s->espnow_bad = s_stats.espnow_bad;
}

static void display_task(void *arg)
{
    (void)arg;
    for (;;) {
        display_snapshot_t s;
        snapshot_fill(&s);
        display_update(&s);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

// ------------------------------------------------------------------ web page status
static const char *fnum(char *b, size_t n, float v, const char *fmt)
{
    if (isnan(v)) strlcpy(b, "--", n);
    else snprintf(b, n, fmt, (double)v);
    return b;
}

// Settings marked CFG_F_LIVE (the running g_set value is already updated).
static void web_live(const cfg_field_t *f)
{
    if (f->ptr == &g_set.backlight) display_set_backlight((int)g_set.backlight);
}

// Values read from the inverter (second RS485 bus).
static void web_inverter(cJSON *groups)
{
    static growatt_state_t s;             // called from the single httpd task only
    growatt_get(&s);
    char a[16], b[16], c[16];
    cJSON *g = webui_group(groups, "Omvormer uitlezen");
    if (!s.seen) {
        webui_item(g, "Data", "nog niets ontvangen");
    } else {
        const gw_values_t *v = &s.v;
        webui_item(g, "PV-vermogen", "%s W", fnum(a, sizeof(a), v->pv_w, "%.0f"));
        for (int i = 0; i < 2; i++)
            webui_item(g, i == 0 ? "PV1" : "PV2", "%s V, %s A, %s W", fnum(a, sizeof(a), v->pv_v[i], "%.1f"),
                       fnum(b, sizeof(b), v->pv_a[i], "%.1f"), fnum(c, sizeof(c), v->pv_str_w[i], "%.0f"));
        webui_item(g, "AC-vermogen", "%s W", fnum(a, sizeof(a), v->ac_w, "%.0f"));
        webui_item(g, "Net", "%s V, %s A, %s Hz", fnum(a, sizeof(a), v->grid_v, "%.1f"),
                   fnum(b, sizeof(b), v->grid_a, "%.1f"), fnum(c, sizeof(c), v->grid_hz, "%.2f"));
        webui_item(g, "Opbrengst vandaag / totaal", "%s / %s kWh", fnum(a, sizeof(a), v->e_today_kwh, "%.1f"),
                   fnum(b, sizeof(b), v->e_total_kwh, "%.1f"));
        if (!isnan(v->epv_all_total_kwh)) {      // not in the VPP protocol
            for (int i = 0; i < 2; i++)
                webui_item(g, i == 0 ? "PV1 vandaag / totaal" : "PV2 vandaag / totaal", "%s / %s kWh",
                           fnum(a, sizeof(a), v->epv_today_kwh[i], "%.1f"),
                           fnum(b, sizeof(b), v->epv_total_kwh[i], "%.1f"));
            webui_item(g, "PV-energie vandaag / totaal", "%s / %s kWh",
                       fnum(a, sizeof(a), v->epv_all_today_kwh, "%.1f"),
                       fnum(b, sizeof(b), v->epv_all_total_kwh, "%.1f"));
            webui_item(g, "Bedrijfsuren", "%s uur", fnum(a, sizeof(a), v->work_h, "%.0f"));
        }
        webui_item(g, "Temperatuur", "%s °C", fnum(a, sizeof(a), v->temp_c, "%.1f"));
        if (!isnan(v->ipm_c)) webui_item(g, "IPM-temperatuur", "%s °C", fnum(a, sizeof(a), v->ipm_c, "%.1f"));
        webui_item(g, "Status / fout / waarschuwing", "0x%04X / %d / %d", (unsigned)v->status, v->fault, v->warning);
        webui_item(g, "Laatste data", "%.1f s geleden%s", (double)s.age_ms / 1000.0,
                   s.online ? "" : " (omvormer antwoordt niet)");
    }
    webui_item(g, "Gelukt / mislukt", "%lu / %lu", (unsigned long)s.ok, (unsigned long)s.failed);
    if (s.error[0]) webui_item(g, "Laatste fout", "%s", s.error);
    if (g_set.mqtt) {
        char m[112];
        ha_mqtt_status(m, sizeof(m));
        webui_item(g, "Home Assistant (MQTT)", "%s", m);
    }
}

// Central control: what it does now and what the Sessy reports.
static void web_control(cJSON *groups)
{
    static const char *const STATE[] = {
        [REGEL_NODATA] = "omvormer regelt op nul: geen gegevens van de Sessy",
        [REGEL_FREE] = "omvormer vrij, de Sessy regelt",
        [REGEL_FULL] = "omvormer wordt geknepen: Sessy vol",
        [REGEL_MAX] = "omvormer wordt geknepen: Sessy laadt op zijn maximum",
        [REGEL_NOTAKE] = "omvormer wordt geknepen: Sessy neemt het overschot niet op",
        [REGEL_IDLE] = "omvormer regelt op nul: Sessy staat op IDLE",
    };
    sessy_state_t s;
    sessy_get(&s);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    regel_state_t st = s_regel.state;
    bool fresh = p1_is_fresh();
    xSemaphoreGive(s_lock);
    cJSON *g = webui_group(groups, "Regeling (Sessy en omvormer)");
    webui_item(g, "Stand", "%s", fresh ? STATE[st] : "geen P1-data: omvormer levert voluit");
    if (s.addr[0]) webui_item(g, "Sessy adres", "%s (%s)", s.addr, s.found ? "zelf gevonden" : "ingevuld");
    if (!s.seen) {
        webui_item(g, "Sessy", "nog niets ontvangen");
    } else {
        webui_item(g, "Sessy geladen", "%.0f %%", (double)s.soc * 100.0);
        webui_item(g, "Sessy vermogen", "%.0f W (%s)", fabs((double)s.charge_w),
                   s.charge_w > 0 ? "laden" : s.charge_w < 0 ? "ontladen" : "rust");
        webui_item(g, "Sessy maximaal vermogen", "%.0f W (%s)", (double)sessy_max_w(&s),
                   s.max_w > 0.0f ? "uit de Sessy" : "uit de instellingen");
        webui_item(g, "Sessy strategie / toestand", "%s / %s", s.strategy[0] ? s.strategy : "--", s.state);
        webui_item(g, "Laatste data", "%.1f s geleden%s", (double)s.age_ms / 1000.0, s.fresh ? "" : " (VERLOPEN)");
    }
    webui_item(g, "Gelukt / mislukt", "%lu / %lu", (unsigned long)s.ok, (unsigned long)s.failed);
    if (s.error[0]) webui_item(g, "Laatste fout", "%s", s.error);
}

static void web_status(cJSON *groups)
{
    static display_snapshot_t s;          // called from the single httpd task only
    snapshot_fill(&s);
    char a[16], b[16], c[16];

    cJSON *g = webui_group(groups, "P1-meter");
    if (!s.p1_seen) {
        webui_item(g, "Data", "nog niets ontvangen");
    } else {
        static const char *const SRC[] = {"-", "radio", "WiFi (UDP)", "ESP-NOW"};
        webui_item(g, "Netto vermogen", "%s W%s", fnum(a, sizeof(a), s.net_w, "%.0f"),
                   isnan(s.net_w) ? "" : s.net_w < 0 ? " (teruglevering)" : " (afname)");
        webui_item(g, "Afname / teruglevering", "%s / %s W", fnum(a, sizeof(a), s.import_w, "%.0f"),
                   fnum(b, sizeof(b), s.export_w, "%.0f"));
        webui_item(g, "Per fase (netto)", "%s / %s / %s W", fnum(a, sizeof(a), s.phase_w[0], "%.0f"),
                   fnum(b, sizeof(b), s.phase_w[1], "%.0f"), fnum(c, sizeof(c), s.phase_w[2], "%.0f"));
        webui_item(g, "Spanning", "%s / %s / %s V", fnum(a, sizeof(a), s.u_v[0], "%.1f"),
                   fnum(b, sizeof(b), s.u_v[1], "%.1f"), fnum(c, sizeof(c), s.u_v[2], "%.1f"));
        webui_item(g, "Meterstand afname / terug", "%s / %s kWh", fnum(a, sizeof(a), s.e_import_kwh, "%.3f"),
                   fnum(b, sizeof(b), s.e_export_kwh, "%.3f"));
        webui_item(g, "Laatste data", "%.1f s geleden via %s%s", (double)s.p1_age_ms / 1000.0,
                   SRC[s.p1_source & 3], s.p1_fresh ? "" : " (VERLOPEN)");
    }

    g = webui_group(groups, "Meter naar de omvormer");
    webui_item(g, "Gemeld vermogen", "%s W%s", fnum(a, sizeof(a), s.reported_w, "%.0f"),
               s.reported_no_p1 ? " (geen P1-data: omvormer levert voluit)" : "");
    webui_item(g, "Omvormer pollt", "%s", s.inverter_polling ? "ja" : "nee (10 s niets)");
    webui_item(g, "Polls / beantwoord", "%lu / %lu", (unsigned long)s.polls, (unsigned long)s.answered);
    webui_item(g, "Polls zonder P1-data", "%lu", (unsigned long)s.polls_no_p1);
    webui_item(g, "CRC-fout of ruis / ander adres / exceptions", "%lu / %lu / %lu", (unsigned long)s.crc_err,
               (unsigned long)s.other_addr, (unsigned long)s.exceptions);

    if (g_set.ctl) web_control(groups);
    if (g_set.inv) web_inverter(groups);

    g = webui_group(groups, "Radio (CC1101)");
    if (!s.radio_enabled) {
        webui_item(g, "Status", "uit (instellingen)");
    } else if (!s.radio_present) {
        webui_item(g, "Status", "NIET GEVONDEN");
    } else {
        webui_item(g, "Status", "ontvangt, %s", cc1101_drate_name((cc1101_drate_t)g_set.drate));
        // Wrong registers at start: always shown, the radio cannot work.
        if (cc1101_reg_errors() > 0)
            webui_item(g, "Registers bij opstarten", "%d WIJKEN AF, %s", cc1101_reg_errors(), cc1101_reg_report());
        webui_item(g, "Ontvangen / fout", "%lu / %lu", (unsigned long)s.radio_ok, (unsigned long)s.radio_bad);
        webui_item(g, "RSSI laatste pakket", "%d dBm", s.radio_rssi);
        if (s.radio_noise) webui_item(g, "Ruisvloer", "%d dBm", s.radio_noise);
        else webui_item(g, "Ruisvloer", "--");
    }
    webui_item(g, "Gemist (alle routes)", "%lu", (unsigned long)s.radio_lost);
    if (s.radio_enabled && s.radio_present && g_set.radio_diag) {
        g = webui_group(groups, "Radio-diagnose");
        if (cc1101_reg_errors() == 0) webui_item(g, "Registers bij opstarten", "alle goed teruggelezen");
        int64_t lost_us = 0;
        const char *lost_rep = "";
        uint32_t lost = cc1101_cfg_lost(&lost_us, &lost_rep);
        if (lost == 0) webui_item(g, "Instellingen kwijt (elke minuut gecontroleerd)", "0");
        else webui_item(g, "Instellingen kwijt (elke minuut gecontroleerd)", "%lu, laatste %.0f min geleden (%s), opnieuw ingesteld",
                        (unsigned long)lost, (double)(esp_timer_get_time() - lost_us) / 60e6, lost_rep);
        webui_item(g, "Door de chip weggegooid (CRC/adres)", "%lu", (unsigned long)cc1101_drops());
        if (s.radio_ok > 0) {
            webui_item(g, "Frequentiefout laatste / laagste / hoogste", "%+.1f / %+.1f / %+.1f kHz",
                       (double)s_stats.radio_foff_hz / 1000.0, (double)s_stats.radio_foff_min / 1000.0,
                       (double)s_stats.radio_foff_max / 1000.0);
            webui_item(g, "LQI laatste pakket", "%d (lager = schoner)", s_stats.radio_lqi);
        }
        if (s_stats.radio_silences == 0) {
            webui_item(g, "Stiltes > 10 s", "0");
        } else {
            webui_item(g, "Stiltes > 10 s", "%lu, laatste %.0f s (%.0f min geleden), langste %.0f s",
                       (unsigned long)s_stats.radio_silences, (double)s_stats.radio_silence_last_ms / 1000.0,
                       (double)(esp_timer_get_time() - s_stats.radio_silence_end_us) / 60e6,
                       (double)s_stats.radio_silence_max_ms / 1000.0);
        }
        webui_item(g, "Herkalibraties bij stilte", "%lu", (unsigned long)cc1101_silence_recals());
    }

    g = webui_group(groups, "WiFi");
    if (s.espnow_channel > 0) {
        webui_item(g, "Verbinding", "geen (ESP-NOW op kanaal %d)", s.espnow_channel);
        if (s.maint_ap) webui_item(g, "Onderhouds-AP", "aan: '%s', http://%s", s.maint_ap_ssid, MAINT_AP_IP);
        else webui_item(g, "Onderhouds-AP", "uit (BOOT-knop zet het aan)");
    } else {
        webui_item(g, "IP-adres", "%s (%s.local)", s.wifi_up ? s.ip : "--", s.hostname);
        wifi_ap_record_t ap;
        if (s.wifi_up && esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
            webui_item(g, "Accesspoint", "%s, kanaal %d, %d dBm, BSSID %02x:%02x:%02x:%02x:%02x:%02x",
                       (const char *)ap.ssid, ap.primary, ap.rssi, ap.bssid[0], ap.bssid[1], ap.bssid[2],
                       ap.bssid[3], ap.bssid[4], ap.bssid[5]);
    }
    if (s.wifi_link == 2) {
        webui_item(g, "ESP-NOW", "%s, ok %lu, fout %lu", s.espnow_on ? "aan" : "UIT", (unsigned long)s.espnow_ok,
                   (unsigned long)s.espnow_bad);
        webui_item(g, "ESP-NOW RSSI", "%d dBm", s.espnow_rssi);
    } else {
        webui_item(g, "UDP-telegrammen ok / fout", "%lu / %lu", (unsigned long)s.telegrams_ok,
                   (unsigned long)s.telegrams_bad);
        webui_item(g, "UDP genegeerd (radio actief)", "%lu", (unsigned long)s.udp_ignored);
    }
}

// ------------------------------------------------------------------ BOOT button (GPIO0)
// Short press: maintenance AP on/off (only with ESP-NOW without WiFi connection).
static void button_task(void *arg)
{
    (void)arg;
    gpio_reset_pin(MAINT_BUTTON_GPIO);
    gpio_set_direction(MAINT_BUTTON_GPIO, GPIO_MODE_INPUT);
    gpio_set_pull_mode(MAINT_BUTTON_GPIO, GPIO_PULLUP_ONLY);
    uint32_t held_ms = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (gpio_get_level(MAINT_BUTTON_GPIO) == 0) {
            held_ms += 50;
            continue;
        }
        if (held_ms >= 100 && held_ms < 3000) {
            if (set_standalone()) maint_ap_toggle();
            else ESP_LOGI(TAG, "BOOT-knop: onderhouds-AP alleen bij ESP-NOW zonder WiFi (webpagina via http://%s.local)",
                          g_set.hostname);
        }
        held_ms = 0;
    }
}

// Network side of the P1 link: mDNS (not standalone), UDP receiver or ESP-NOW. Idempotent: also
// called when the page joined a network in setup or standalone mode.
static void net_services_start(void)
{
    static bool udp_started = false;
    if (!set_standalone()) mdns_setup();
    if (g_set.link == LINK_UDP) {
        if (!udp_started) xTaskCreate(udp_task, "p1udp", 6144, NULL, 8, NULL);
        udp_started = true;
    } else {
        espnow_setup();
    }
    // Always started: the control can be switched on without a restart. Asks nothing while it is off.
    if (!set_standalone()) sessy_start(g_set.sessy_host, g_set.sessy_user, g_set.sessy_pass, &g_set.ctl);
    // Needs a WiFi connection; without one the inverter values are only on the status page.
    if (g_set.inv && g_set.mqtt && !set_standalone())
        ha_mqtt_start(g_set.mqtt_host, (int)g_set.mqtt_port, g_set.mqtt_user, g_set.mqtt_pass, g_set.hostname,
                      (gw_proto_t)g_set.inv_proto);
}

// The web page joined a network (credentials already stored by wifi_setup.c).
static void wifi_joined(void)
{
    if (set_standalone()) {
        cfg_set_int(&g_set_table, "sa", 0);    // a WiFi network was picked: no longer standalone
        ESP_LOGI(TAG, "\"ESP-NOW zonder WiFi-verbinding\" uit: verbonden met een netwerk");
    }
    s_sta_on = true;
    s_setup_mode = false;
    esp_wifi_set_ps(WIFI_PS_NONE);
    net_services_start();
    wifi_setup_aps_off_later(60);              // the page shows the new address meanwhile
}

// Joining failed: in standalone mode ESP-NOW listens on the fixed channel again.
static void wifi_join_failed(void)
{
    if (set_standalone()) esp_wifi_set_channel((uint8_t)g_set.channel, WIFI_SECOND_CHAN_NONE);
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    webui_ota_boot_check();   // new firmware: confirm after 60 s, otherwise back to the previous one
    settings_load();          // menuconfig defaults + values from the web page (NVS)

    s_lock = xSemaphoreCreateMutex();
    s_cfg.model = g_set.model ? SDM_MODEL_THREE : SDM_MODEL_SINGLE;
    s_cfg.invert_sign = g_set.invert_sign != 0;
    s_cfg.offset_w = (float)g_set.offset_w;
    s_cfg.slave_addr = (uint8_t)g_set.slave_addr;
    s_cfg.serial = 12345678;

    display_init((int)g_set.backlight, g_set.rotate != 0);   // on failure: runs on without a screen
    // Holding the right button (GPIO14) for 5 s forgets the WiFi credentials -> setup mode.
    display_set_long_press_cb(wifi_creds_erase_and_restart);
    crypt_setup();       // AES + replay state, for the radio and ESP-NOW
    radio_setup();       // works without WiFi (also in setup mode)
    s_setup_mode = !wifi_init();
    wifi_join_init(wifi_joined, wifi_join_failed);
    static const char *const ota_projects[] = {"p1_meterbrug", NULL};   // name until december 2026
    static const webui_cfg_t web = {.title = "Inverter Controller", .cfg = &g_set_table, .status = web_status,
                                    .live = web_live, .ota_projects = ota_projects};
    webui_start(&web);   // also on the setup AP and the maintenance AP (standalone)
    if (!s_setup_mode) net_services_start();
    xTaskCreate(modbus_task, "modbus", 4096, NULL, 10, NULL);
    if (g_set.inv)
        growatt_start((gw_proto_t)g_set.inv_proto, (int)g_set.inv_addr, (int)g_set.inv_baud, (int)g_set.inv_interval,
                      g_set.mqtt ? ha_mqtt_publish : NULL);
    xTaskCreate(status_task, "status", 3072, NULL, 2, NULL);
    xTaskCreate(display_task, "display", 4096, NULL, 3, NULL);
    xTaskCreate(button_task, "button", 2560, NULL, 3, NULL);
}
