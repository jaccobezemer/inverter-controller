// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// LilyGO T-Display S3: ST7789 (170x320) on an 8-bit i80 bus, driven with LVGL via esp_lvgl_port.
// Screen 1: P1 overview. Screen 2: diagnostics. Button GPIO14 switches between them.

#include "display.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "wifi_setup.h"

static const char *TAG = "display";

// ------------------------------------------------------------------ board pins (fixed on the T-Display S3)
#define PIN_LCD_D0      39
#define PIN_LCD_D1      40
#define PIN_LCD_D2      41
#define PIN_LCD_D3      42
#define PIN_LCD_D4      45
#define PIN_LCD_D5      46
#define PIN_LCD_D6      47
#define PIN_LCD_D7      48
#define PIN_LCD_WR      8
#define PIN_LCD_RD      9
#define PIN_LCD_DC      7
#define PIN_LCD_CS      6
#define PIN_LCD_RST     5
#define PIN_LCD_BL      38
#define PIN_LCD_POWER   15     // LCD + battery power enable (needed when running on battery)
#define PIN_BUTTON      14     // active low, external pull-up on the board

#define LCD_H_RES       320    // landscape
#define LCD_V_RES       170
#define LCD_GAP         35     // the 170-pixel panel sits in the middle of the 240-pixel ST7789 RAM
#define LCD_PCLK_HZ     (10 * 1000 * 1000)
#define LCD_BUF_LINES   40

#define COL_BG          0x000000
#define COL_TEXT        0xFFFFFF
#define COL_DIM         0x8C8C8C
#define COL_IMPORT      0xFF9F1A   // orange: afname
#define COL_EXPORT      0x3DDC84   // green: teruglevering
#define COL_ALARM       0xFF3B30

static bool s_ok = false;
static void (*s_long_press_cb)(void) = NULL;

static lv_obj_t *s_scr_main, *s_scr_diag;
static lv_obj_t *s_lbl_dir, *s_lbl_wifi, *s_lbl_power, *s_lbl_phase[3], *s_lbl_energy, *s_lbl_p1, *s_lbl_inv;
static lv_obj_t *s_lbl_diag;
static lv_obj_t *s_lbl_setup;

// ------------------------------------------------------------------ hardware
// Backlight driver AW9364 (U4): not PWM, but 16 fixed steps set by pulses on its EN pin (GPIO38).
// EN going high starts at the brightest step (16); every short low pulse (0.5..500 us) goes one
// step down, from step 1 back to 16. EN low for more than 2.5 ms switches it off. PWM on EN keeps
// stepping it around, which gives uneven, hardly adjustable brightness.
#define BL_STEPS 16

static int s_bl_level = 0;                  // 0 = off (EN low), 1..BL_STEPS
static portMUX_TYPE s_bl_mux = portMUX_INITIALIZER_UNLOCKED;

static esp_err_t backlight_init(void)
{
    gpio_config_t c = {.pin_bit_mask = 1ULL << PIN_LCD_BL, .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&c), TAG, "backlight gpio");
    gpio_set_level(PIN_LCD_BL, 0);          // off until the panel shows something
    esp_rom_delay_us(3000);
    s_bl_level = 0;
    return ESP_OK;
}

// 1..100 % -> step 1..16 (50 % = step 8).
static void backlight_set(int pct)
{
    if (pct < 1) pct = 1;
    if (pct > 100) pct = 100;
    int level = (pct * BL_STEPS + 99) / 100;
    portENTER_CRITICAL(&s_bl_mux);          // pulses must stay short: no interrupt in between
    if (s_bl_level == 0) {
        gpio_set_level(PIN_LCD_BL, 1);      // on, at the brightest step
        esp_rom_delay_us(50);
        s_bl_level = BL_STEPS;
    }
    int pulses = (s_bl_level - level + BL_STEPS) % BL_STEPS;
    for (int i = 0; i < pulses; i++) {
        gpio_set_level(PIN_LCD_BL, 0);
        esp_rom_delay_us(2);
        gpio_set_level(PIN_LCD_BL, 1);
        esp_rom_delay_us(2);
    }
    s_bl_level = level;
    portEXIT_CRITICAL(&s_bl_mux);
}

static esp_err_t lcd_init(esp_lcd_panel_io_handle_t *io_out, esp_lcd_panel_handle_t *panel_out)
{
    // LCD power on, RD idle high (we never read from the panel), button input.
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_LCD_POWER) | (1ULL << PIN_LCD_RD),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&out), TAG, "gpio out");
    gpio_set_level(PIN_LCD_POWER, 1);
    gpio_set_level(PIN_LCD_RD, 1);
    gpio_config_t in = {
        .pin_bit_mask = 1ULL << PIN_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&in), TAG, "gpio in");

    esp_lcd_i80_bus_handle_t bus = NULL;
    esp_lcd_i80_bus_config_t bus_cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .dc_gpio_num = PIN_LCD_DC,
        .wr_gpio_num = PIN_LCD_WR,
        .data_gpio_nums = {PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3,
                           PIN_LCD_D4, PIN_LCD_D5, PIN_LCD_D6, PIN_LCD_D7},
        .bus_width = 8,
        .max_transfer_bytes = LCD_H_RES * LCD_BUF_LINES * sizeof(uint16_t),
        .dma_burst_size = 64,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_i80_bus(&bus_cfg, &bus), TAG, "i80 bus");

    esp_lcd_panel_io_i80_config_t io_cfg = {
        .cs_gpio_num = PIN_LCD_CS,
        .pclk_hz = LCD_PCLK_HZ,
        .trans_queue_depth = 10,
        .dc_levels = {
            .dc_idle_level = 0,
            .dc_cmd_level = 0,
            .dc_dummy_level = 0,
            .dc_data_level = 1,
        },
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i80(bus, &io_cfg, io_out), TAG, "panel io");

    esp_lcd_panel_dev_config_t pc = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(*io_out, &pc, panel_out), TAG, "st7789");
    esp_lcd_panel_handle_t p = *panel_out;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(p), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(p), TAG, "init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(p, true), TAG, "invert");
    // Landscape: swap_xy/mirror are applied by esp_lvgl_port (rotation in the display config);
    // after swapping, the 35-pixel offset is on the y axis.
    ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(p, 0, LCD_GAP), TAG, "gap");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(p, true), TAG, "on");
    return ESP_OK;
}

// ------------------------------------------------------------------ UI
static lv_obj_t *mk_screen(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(s, false);
    return s;
}

static lv_obj_t *mk_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, lv_align_t align,
                          int32_t x, int32_t y, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_align(l, align, x, y);
    return l;
}

static void build_ui(void)
{
    // ---- main screen
    s_scr_main = mk_screen();
    s_lbl_dir = mk_label(s_scr_main, &lv_font_montserrat_20, COL_DIM, LV_ALIGN_TOP_LEFT, 8, 4, "Wachten op P1...");
    s_lbl_wifi = mk_label(s_scr_main, &lv_font_montserrat_14, COL_DIM, LV_ALIGN_TOP_RIGHT, -8, 8, "WiFi --");

    s_lbl_power = mk_label(s_scr_main, &lv_font_montserrat_48, COL_TEXT, LV_ALIGN_TOP_MID, 0, 28, "-- W");

    static const char *names[3] = {"L1", "L2", "L3"};
    for (int k = 0; k < 3; k++) {
        int32_t x = 8 + k * 104;
        mk_label(s_scr_main, &lv_font_montserrat_14, COL_DIM, LV_ALIGN_TOP_LEFT, x, 86, names[k]);
        s_lbl_phase[k] = mk_label(s_scr_main, &lv_font_montserrat_20, COL_TEXT, LV_ALIGN_TOP_LEFT, x, 102, "--");
    }

    s_lbl_energy = mk_label(s_scr_main, &lv_font_montserrat_14, COL_DIM, LV_ALIGN_TOP_LEFT, 8, 128, "");
    s_lbl_p1 = mk_label(s_scr_main, &lv_font_montserrat_14, COL_DIM, LV_ALIGN_BOTTOM_LEFT, 8, -4, "P1 --");
    s_lbl_inv = mk_label(s_scr_main, &lv_font_montserrat_14, COL_DIM, LV_ALIGN_BOTTOM_RIGHT, -8, -4, "Omvormer --");

    // setup instructions, shown instead of the power value while the setup AP runs
    s_lbl_setup = mk_label(s_scr_main, &lv_font_montserrat_20, COL_TEXT, LV_ALIGN_TOP_MID, 0, 30,
                           WIFI_SETUP_AP_SSID "\nopen http://" WIFI_SETUP_AP_IP);
    lv_obj_set_style_text_align(s_lbl_setup, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_hidden(s_lbl_setup, true);

    // ---- diagnostics screen
    s_scr_diag = mk_screen();
    mk_label(s_scr_diag, &lv_font_montserrat_14, COL_DIM, LV_ALIGN_TOP_LEFT, 8, 4, "Diagnose");
    s_lbl_diag = mk_label(s_scr_diag, &lv_font_montserrat_14, COL_TEXT, LV_ALIGN_TOP_LEFT, 8, 22, "");

    lv_screen_load(s_scr_main);
}

// Runs in the LVGL task (lock already held), every 30 ms. GPIO14 (active low):
// short press (released before 5 s) toggles the screen, held for 5 s calls the long-press callback.
#define BTN_PERIOD_MS   30
#define BTN_LONG_MS     5000

static void button_timer_cb(lv_timer_t *t)
{
    (void)t;
    static int stable = 1, last = 1, count = 0;
    static uint32_t held_ms = 0;
    static bool long_fired = false;
    int lvl = gpio_get_level(PIN_BUTTON);
    if (lvl != last) {
        last = lvl;
        count = 0;
    } else if (lvl != stable && ++count >= 2) {   // 2 x 30 ms stable
        stable = lvl;
        if (stable == 0) {                         // pressed
            held_ms = 0;
            long_fired = false;
        } else if (!long_fired) {                  // released after a short press
            lv_screen_load(lv_screen_active() == s_scr_main ? s_scr_diag : s_scr_main);
        }
    }
    if (stable == 0 && !long_fired) {
        held_ms += BTN_PERIOD_MS;
        if (held_ms >= BTN_LONG_MS) {
            long_fired = true;
            lv_screen_load(s_scr_main);
            lv_obj_set_hidden(s_lbl_power, true);
            lv_obj_set_hidden(s_lbl_setup, false);
            lv_label_set_text(s_lbl_setup, "WiFi gewist\nherstarten...");
            lv_refr_now(NULL);
            if (s_long_press_cb) s_long_press_cb();
        }
    }
}

void display_set_long_press_cb(void (*cb)(void))
{
    s_long_press_cb = cb;
}

esp_err_t display_init(int backlight_pct, bool rotate_180)
{
    esp_err_t err = backlight_init();
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_handle_t panel = NULL;
    if (err == ESP_OK) err = lcd_init(&io, &panel);
    if (err == ESP_OK) {
        lvgl_port_cfg_t lcfg = ESP_LVGL_PORT_INIT_CONFIG();
        lcfg.task_priority = 3;            // below the Modbus (10) and UDP (8) tasks
        err = lvgl_port_init(&lcfg);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Display niet gestart (%s); controller draait door zonder scherm", esp_err_to_name(err));
        return err;
    }

    lvgl_port_display_cfg_t dcfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = LCD_H_RES * LCD_BUF_LINES,
        .double_buffer = true,
        .hres = LCD_H_RES,
        .vres = LCD_V_RES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy = true,
            .mirror_x = rotate_180,
            .mirror_y = !rotate_180,
        },
        .flags = {
            .buff_dma = true,
            .swap_bytes = true,
        },
    };
    if (lvgl_port_add_disp(&dcfg) == NULL) {
        ESP_LOGE(TAG, "lvgl_port_add_disp mislukt; controller draait door zonder scherm");
        return ESP_FAIL;
    }

    lvgl_port_lock(0);
    build_ui();
    lv_timer_create(button_timer_cb, BTN_PERIOD_MS, NULL);
    lvgl_port_unlock();

    backlight_set(backlight_pct);
    s_ok = true;
    ESP_LOGI(TAG, "Display gestart (%dx%d)", LCD_H_RES, LCD_V_RES);
    return ESP_OK;
}

void display_set_backlight(int pct)
{
    if (!s_ok) return;
    backlight_set(pct);
}

// ------------------------------------------------------------------ update
static void fmt_w(char *b, size_t n, float w)
{
    if (isnan(w)) snprintf(b, n, "--");
    else snprintf(b, n, "%.0f", w);
}

static void fmt_v(char *b, size_t n, float v)
{
    if (isnan(v)) snprintf(b, n, "--");
    else snprintf(b, n, "%.1f", v);
}

static void fmt_kwh(char *b, size_t n, float e)
{
    if (isnan(e)) snprintf(b, n, "--");
    else snprintf(b, n, "%.1f", e);
}

static void set_color(lv_obj_t *l, uint32_t c)
{
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
}

void display_update(const display_snapshot_t *s)
{
    if (!s_ok) return;
    char b[64], b1[16], b2[16], b3[16];

    lvgl_port_lock(0);

    // ---- main screen
    if (s->maint_ap) {
        lv_label_set_text(s_lbl_wifi, "AP 192.168.4.1");
    } else if (s->espnow_channel > 0) {
        snprintf(b, sizeof(b), "ESP-NOW kanaal %d", s->espnow_channel);
        lv_label_set_text(s_lbl_wifi, b);
    } else if (s->setup_mode) lv_label_set_text(s_lbl_wifi, "WiFi-setup");
    else if (s->wifi_up) lv_label_set_text(s_lbl_wifi, s->ip);
    else lv_label_set_text(s_lbl_wifi, "WiFi verbinden...");
    set_color(s_lbl_wifi, (s->wifi_up || s->espnow_channel > 0) ? COL_DIM : COL_ALARM);

    if (s->setup_mode) {
        lv_obj_set_hidden(s_lbl_power, true);
        lv_obj_set_hidden(s_lbl_setup, false);
        lv_label_set_text(s_lbl_dir, "WiFi instellen");
        set_color(s_lbl_dir, COL_ALARM);
    } else if (!s->p1_seen || isnan(s->net_w)) {
        lv_label_set_text(s_lbl_dir, "Wachten op P1...");
        set_color(s_lbl_dir, COL_DIM);
        lv_label_set_text(s_lbl_power, "-- W");
        set_color(s_lbl_power, COL_DIM);
    } else {
        bool exp = s->net_w < 0.0f;
        lv_label_set_text(s_lbl_dir, exp ? "Teruglevering" : "Afname");
        uint32_t c = s->p1_fresh ? (exp ? COL_EXPORT : COL_IMPORT) : COL_DIM;
        set_color(s_lbl_dir, c);
        snprintf(b, sizeof(b), "%.0f W", fabsf(s->net_w));
        lv_label_set_text(s_lbl_power, b);
        set_color(s_lbl_power, c);
    }

    for (int k = 0; k < 3; k++) {
        fmt_w(b1, sizeof(b1), s->phase_w[k]);
        snprintf(b, sizeof(b), "%s W", b1);
        lv_label_set_text(s_lbl_phase[k], b);
        uint32_t c = COL_TEXT;
        if (!isnan(s->phase_w[k]) && s->p1_fresh) c = s->phase_w[k] < 0.0f ? COL_EXPORT : COL_IMPORT;
        set_color(s_lbl_phase[k], c);
    }

    fmt_kwh(b1, sizeof(b1), s->e_import_kwh);
    fmt_kwh(b2, sizeof(b2), s->e_export_kwh);
    snprintf(b, sizeof(b), "Totaal afname %s  terug %s kWh", b1, b2);
    lv_label_set_text(s_lbl_energy, b);

    if (!s->p1_seen) {
        lv_label_set_text(s_lbl_p1, "P1: geen data");
        set_color(s_lbl_p1, COL_ALARM);
    } else if (!s->p1_fresh) {
        lv_label_set_text(s_lbl_p1, "P1 VERLOPEN");
        set_color(s_lbl_p1, COL_ALARM);
    } else {
        if (s->p1_source == 1) {
            snprintf(b, sizeof(b), "P1 radio %d dBm, %.1f s", s->radio_rssi, (double)s->p1_age_ms / 1000.0);
        } else if (s->p1_source == 3) {
            snprintf(b, sizeof(b), "P1 ESP-NOW %d dBm, %.1f s", s->espnow_rssi, (double)s->p1_age_ms / 1000.0);
        } else {
            snprintf(b, sizeof(b), "P1 wifi, %.1f s", (double)s->p1_age_ms / 1000.0);
        }
        lv_label_set_text(s_lbl_p1, b);
        set_color(s_lbl_p1, COL_DIM);
    }

    lv_label_set_text(s_lbl_inv, s->inverter_polling ? "Omvormer pollt" : "Omvormer stil");
    set_color(s_lbl_inv, s->inverter_polling ? COL_EXPORT : COL_DIM);

    // ---- diagnostics screen
    char diag[512];
    fmt_v(b1, sizeof(b1), s->u_v[0]);
    fmt_v(b2, sizeof(b2), s->u_v[1]);
    fmt_v(b3, sizeof(b3), s->u_v[2]);
    char rep[16], imp[16], exw[16], radio[64], radio2[48], wifi[64];
    radio2[0] = '\0';
    if (!s->radio_enabled) {
        snprintf(radio, sizeof(radio), "Radio: uit (instellingen)");
    } else if (!s->radio_present) {
        snprintf(radio, sizeof(radio), "Radio: niet gevonden");
    } else {
        snprintf(radio, sizeof(radio), "Radio: ok %lu, gemist %lu, fout %lu",
                 (unsigned long)s->radio_ok, (unsigned long)s->radio_lost, (unsigned long)s->radio_bad);
        if (s->radio_noise != 0)
            snprintf(radio2, sizeof(radio2), "Radio: %d dBm, ruis %d dBm", s->radio_rssi, s->radio_noise);
        else
            snprintf(radio2, sizeof(radio2), "Radio: %d dBm, ruis --", s->radio_rssi);
    }
    if (s->wifi_link == 2) {
        if (!s->espnow_on) {
            snprintf(wifi, sizeof(wifi), "ESP-NOW: uit");
        } else if (s->radio_present) {      // "gemist" (all links) is already on the radio line
            snprintf(wifi, sizeof(wifi), "ESP-NOW: ok %lu, fout %lu, %d dBm", (unsigned long)s->espnow_ok,
                     (unsigned long)s->espnow_bad, s->espnow_rssi);
        } else {
            snprintf(wifi, sizeof(wifi), "ESP-NOW: ok %lu, gemist %lu, fout %lu, %d dBm",
                     (unsigned long)s->espnow_ok, (unsigned long)s->radio_lost, (unsigned long)s->espnow_bad,
                     s->espnow_rssi);
        }
    } else {
        snprintf(wifi, sizeof(wifi), "UDP: ok %lu, fout %lu, genegeerd %lu", (unsigned long)s->telegrams_ok,
                 (unsigned long)s->telegrams_bad, (unsigned long)s->udp_ignored);
    }
    char net[64];
    if (s->maint_ap)
        snprintf(net, sizeof(net), "AP '%s' 192.168.4.1, kan. %d", s->maint_ap_ssid ? s->maint_ap_ssid : "?",
                 s->espnow_channel);
    else if (s->espnow_channel > 0) snprintf(net, sizeof(net), "Geen WiFi (ESP-NOW kanaal %d)", s->espnow_channel);
    else snprintf(net, sizeof(net), "IP: %s  (%s.local)", s->wifi_up ? s->ip : "--", s->hostname ? s->hostname : "?");
    fmt_w(rep, sizeof(rep), s->reported_w);
    fmt_w(imp, sizeof(imp), s->import_w);
    fmt_w(exw, sizeof(exw), s->export_w);
    snprintf(diag, sizeof(diag),
             "%s\n"
             "Spanning: %s / %s / %s V\n"
             "Afname %s, terug %s, gemeld %s W\n"
             "%s\n"
             "%s%s"
             "%s\n"
             "Polls %lu, antw. %lu, geen P1 %lu\n"
             "CRC-fout %lu, ander adres %lu, exc. %lu",
             net,
             b1, b2, b3, imp, exw, rep, radio, radio2, radio2[0] ? "\n" : "", wifi,
             (unsigned long)s->polls, (unsigned long)s->answered, (unsigned long)s->polls_no_p1,
             (unsigned long)s->crc_err, (unsigned long)s->other_addr, (unsigned long)s->exceptions);
    lv_label_set_text(s_lbl_diag, diag);

    lvgl_port_unlock();
}
