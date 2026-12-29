// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "growatt.h"

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "growatt";

#define ANSWER_MS 1000             // longest wait for the first byte of an answer
#define GAP_MS    30               // silence that ends a frame (the driver delivers in small chunks)
#define PAUSE_MS  1000             // rest between two requests: Growatt inverters do not like a fast master

static struct {
    gw_proto_t proto;
    uint8_t addr;
    int baud, interval_ms;
    void (*on_update)(const growatt_state_t *s);
} s_cfg;

static SemaphoreHandle_t s_lock;   // NULL = not started
static growatt_state_t s_state;    // online and age_ms are filled in by growatt_get()
static int64_t s_ok_us;            // time of the last good round, 0 = never

static void uart_setup(void)
{
    const uart_port_t port = (uart_port_t)CONFIG_INV_UART_NUM;
    uart_config_t uc = {
        .baud_rate = s_cfg.baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(port, 512, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(port, &uc));
    // DE = -1: module that switches direction by itself
    ESP_ERROR_CHECK(uart_set_pin(port, CONFIG_INV_TX_GPIO, CONFIG_INV_RX_GPIO,
                                 CONFIG_INV_DE_GPIO >= 0 ? CONFIG_INV_DE_GPIO : UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    if (CONFIG_INV_DE_GPIO >= 0) ESP_ERROR_CHECK(uart_set_mode(port, UART_MODE_RS485_HALF_DUPLEX));
    gpio_pullup_en((gpio_num_t)CONFIG_INV_RX_GPIO);   // no module connected: keep the line idle
    ESP_ERROR_CHECK(uart_set_rx_full_threshold(port, 8));
    ESP_LOGI(TAG, "Omvormer uitlezen: UART%d %d baud 8N1, TX=%d RX=%d DE=%d, adres %d, elke %d s", (int)port,
             s_cfg.baud, CONFIG_INV_TX_GPIO, CONFIG_INV_RX_GPIO, CONFIG_INV_DE_GPIO, s_cfg.addr,
             s_cfg.interval_ms / 1000);
}

// Send the request and collect the answer until the line is silent. Returns the number of bytes.
static size_t transact(const uint8_t req[GW_REQ_LEN], uint8_t *buf, size_t cap)
{
    const uart_port_t port = (uart_port_t)CONFIG_INV_UART_NUM;
    uart_flush_input(port);
    uart_write_bytes(port, req, GW_REQ_LEN);
    uart_wait_tx_done(port, pdMS_TO_TICKS(200));
    size_t n = 0;
    while (n < cap) {
        int r = uart_read_bytes(port, buf + n, 1, pdMS_TO_TICKS(n == 0 ? ANSWER_MS : GAP_MS));
        if (r <= 0) break;
        n++;
        // Some modules with automatic direction echo what we send: drop that.
        if (n == GW_REQ_LEN && memcmp(buf, req, GW_REQ_LEN) == 0) n = 0;
    }
    return n;
}

static gw_result_t read_block(const gw_block_t *b, uint16_t *regs, char *err, size_t err_len)
{
    uint8_t req[GW_REQ_LEN], buf[5 + 2 * GW_MAX_REGS + 16];
    int exc;
    gw_build_request(s_cfg.addr, b->start, b->count, req);
    size_t n = transact(req, buf, sizeof(buf));
    gw_result_t r = gw_parse_response(buf, n, s_cfg.addr, b->count, regs, &exc);
    const unsigned reg = b->start;
    switch (r) {
    case GW_OK: break;
    case GW_SHORT:
        if (n == 0) snprintf(err, err_len, "register %u: geen antwoord", reg);
        else snprintf(err, err_len, "register %u: te kort antwoord (%u bytes)", reg, (unsigned)n);
        break;
    case GW_CRC: snprintf(err, err_len, "register %u: CRC-fout", reg); break;
    case GW_EXCEPTION: snprintf(err, err_len, "register %u: geweigerd, code %d", reg, exc); break;
    case GW_UNEXPECTED: snprintf(err, err_len, "register %u: onverwacht antwoord", reg); break;
    }
    return r;
}

static void growatt_task(void *arg)
{
    (void)arg;
    uart_setup();
    const gw_block_t *blocks;
    const int n_blocks = gw_blocks(s_cfg.proto, &blocks);
    char logged[sizeof(s_state.error)] = "";
    for (;;) {
        int64_t t0 = esp_timer_get_time();
        gw_values_t v;
        gw_values_clear(&v);
        char err[sizeof(s_state.error)] = "";
        bool ok = false;
        for (int i = 0; i < n_blocks; i++) {
            uint16_t regs[GW_MAX_REGS];
            char e[sizeof(err)] = "";
            if (i > 0) vTaskDelay(pdMS_TO_TICKS(PAUSE_MS));
            bool good = read_block(&blocks[i], regs, e, sizeof(e)) == GW_OK;
            if (good) gw_decode(s_cfg.proto, i, regs, &v);
            else if (err[0] == '\0') strlcpy(err, e, sizeof(err));
            if (i == 0) {
                ok = good;
                if (!good) break;            // nothing there: do not try the rest
            }
        }
        // Log a problem once, not every round (the inverter may be off all night).
        if (strcmp(err, logged) != 0) {
            if (err[0]) ESP_LOGW(TAG, "Omvormer: %s", err);
            else ESP_LOGI(TAG, "Omvormer antwoordt");
            strlcpy(logged, err, sizeof(logged));
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (ok) {
            s_state.v = v;
            s_state.seen = true;
            s_state.ok++;
            s_ok_us = esp_timer_get_time();
        } else {
            s_state.failed++;
        }
        strlcpy(s_state.error, err, sizeof(s_state.error));
        xSemaphoreGive(s_lock);
        if (s_cfg.on_update) {
            growatt_state_t s;
            growatt_get(&s);
            s_cfg.on_update(&s);
        }
        int wait = s_cfg.interval_ms - (int)((esp_timer_get_time() - t0) / 1000);
        vTaskDelay(pdMS_TO_TICKS(wait > PAUSE_MS ? wait : PAUSE_MS));
    }
}

void growatt_start(gw_proto_t proto, int addr, int baud, int interval_s,
                   void (*on_update)(const growatt_state_t *s))
{
    if (s_lock) return;
    s_cfg.proto = proto;
    s_cfg.addr = (uint8_t)addr;
    s_cfg.baud = baud;
    s_cfg.interval_ms = interval_s * 1000;
    s_cfg.on_update = on_update;
    gw_values_clear(&s_state.v);
    s_lock = xSemaphoreCreateMutex();
    // Below the emulated meter (10) and the P1 links (8-9): those have deadlines, this has not.
    xTaskCreate(growatt_task, "growatt", 5120, NULL, 4, NULL);
}

void growatt_get(growatt_state_t *s)
{
    if (!s_lock) {
        memset(s, 0, sizeof(*s));
        gw_values_clear(&s->v);
        s->age_ms = -1;
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *s = s_state;
    s->age_ms = s_ok_us ? (esp_timer_get_time() - s_ok_us) / 1000 : -1;
    xSemaphoreGive(s_lock);
    s->online = s->age_ms >= 0 && s->age_ms < GROWATT_OFFLINE_MS;
}
