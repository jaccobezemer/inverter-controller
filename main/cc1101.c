// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Identical copy in p1-transmitter/main and inverter-controller/main: change both together.
#include "cc1101.h"

#include <stdio.h>

#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "cc1101";

// ---- registers
#define R_IOCFG2    0x00
#define R_IOCFG0    0x02
#define R_FIFOTHR   0x03
#define R_SYNC1     0x04
#define R_SYNC0     0x05
#define R_PKTLEN    0x06
#define R_PKTCTRL1  0x07
#define R_PKTCTRL0  0x08
#define R_ADDR      0x09
#define R_CHANNR    0x0A
#define R_FSCTRL1   0x0B
#define R_FSCTRL0   0x0C
#define R_FREQ2     0x0D
#define R_FREQ1     0x0E
#define R_FREQ0     0x0F
#define R_MDMCFG4   0x10
#define R_MDMCFG3   0x11
#define R_MDMCFG2   0x12
#define R_MDMCFG1   0x13
#define R_MDMCFG0   0x14
#define R_DEVIATN   0x15
#define R_MCSM2     0x16
#define R_MCSM1     0x17
#define R_MCSM0     0x18
#define R_FOCCFG    0x19
#define R_BSCFG     0x1A
#define R_AGCCTRL2  0x1B
#define R_AGCCTRL1  0x1C
#define R_AGCCTRL0  0x1D
#define R_WORCTRL   0x20
#define R_FREND1    0x21
#define R_FREND0    0x22
#define R_FSCAL3    0x23
#define R_FSCAL2    0x24
#define R_FSCAL1    0x25
#define R_FSCAL0    0x26
#define R_FSTEST    0x29
#define R_TEST2     0x2C
#define R_TEST1     0x2D
#define R_TEST0     0x2E
// status registers (read with burst bit)
#define S_PARTNUM   0x30
#define S_VERSION   0x31
#define S_FREQEST   0x32
#define S_RSSI      0x34
#define S_MARCSTATE 0x35
#define S_TXBYTES   0x3A
#define S_RXBYTES   0x3B
// strobes
#define C_SRES      0x30
#define C_SRX       0x34
#define C_STX       0x35
#define C_SIDLE     0x36
#define C_SFRX      0x3A
#define C_SFTX      0x3B
// other
#define A_PATABLE   0x3E
#define A_FIFO      0x3F
#define F_READ      0x80
#define F_BURST     0x40

#define MS_IDLE     0x01
#define MS_RX       0x0D
#define MS_RXOVF    0x11
#define MS_TXUNF    0x16

static spi_device_handle_t s_dev;
static cc1101_cfg_t s_cfg;
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_rx_sem;
static int64_t s_last_cal_us;           // last synthesizer calibration (receiver)

// No packet for this long: recalibrate and restart RX anyway. Normally every packet ends in IDLE
// and the restart of RX recalibrates; without packets that never happens, and a calibration that
// came out badly would stay.
#define SILENCE_RECAL_US (10LL * 1000 * 1000)
static int64_t s_last_pkt_us;           // last good packet (receiver)
static int s_freq_offset_hz;            // FREQEST of the last good packet
static uint32_t s_silence_recals;
// Diagnostics (only with cc1101_set_diag): packets the chip dropped itself, lost configuration.
static bool s_diag;
static uint32_t s_drops;
static uint32_t s_cfg_lost;
static int64_t s_cfg_lost_us;
static char s_cfg_lost_report[96];    // "<n> weg, " + verify_regs report (72)

// Modem settings per data rate (26 MHz crystal). Signal bandwidth ~ 2 x deviation + data rate,
// plus ~17 kHz for two +-20 ppm crystals at 434 MHz: all fit their RX filter.
typedef struct {
    uint8_t mdmcfg4;   // CHANBW_E/M + DRATE_E
    uint8_t mdmcfg3;   // DRATE_M
    uint8_t deviatn;
    const char *name;
} drate_regs_t;

static const drate_regs_t DRATES[] = {
    [CC1101_DRATE_38K4] = {0xCA, 0x83, 0x34, "38.4 kbps"},   // BW 101.6 kHz, dev 19.0 kHz
    [CC1101_DRATE_19K2] = {0xD9, 0x83, 0x31, "19.2 kbps"},   // BW  81.3 kHz, dev 14.3 kHz
    [CC1101_DRATE_9K6]  = {0xE8, 0x83, 0x26, "9.6 kbps"},    // BW  67.7 kHz, dev 11.1 kHz
};

const char *cc1101_drate_name(cc1101_drate_t r)
{
    return (unsigned)r < sizeof(DRATES) / sizeof(DRATES[0]) ? DRATES[r].name : "?";
}

static int rssi_to_dbm(uint8_t raw)
{
    return (raw >= 128 ? (int)raw - 256 : (int)raw) / 2 - 74;   // 433 MHz offset (TI DN505)
}

// ---- low level: manual CSn, wait for CHIP_RDYn (MISO low) before clocking
static bool select_chip(void)
{
    gpio_set_level(s_cfg.csn_gpio, 0);
    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(s_cfg.miso_gpio)) {
        if (esp_timer_get_time() - t0 > 2000) {
            gpio_set_level(s_cfg.csn_gpio, 1);
            return false;
        }
    }
    return true;
}

static void deselect_chip(void) { gpio_set_level(s_cfg.csn_gpio, 1); }

// One SPI access: header byte + n data bytes. rx may be NULL. Returns the chip status byte.
static int xfer(uint8_t header, const uint8_t *tx, uint8_t *rx, size_t n)
{
    uint8_t tbuf[66] = {0}, rbuf[66] = {0};
    if (n > sizeof(tbuf) - 1) return -1;
    tbuf[0] = header;
    if (tx) memcpy(tbuf + 1, tx, n);
    spi_transaction_t t = {.length = 8 * (n + 1), .tx_buffer = tbuf, .rx_buffer = rbuf};
    if (!select_chip()) return -1;
    esp_err_t err = spi_device_polling_transmit(s_dev, &t);
    deselect_chip();
    if (err != ESP_OK) return -1;
    if (rx) memcpy(rx, rbuf + 1, n);
    return rbuf[0];
}

static void strobe(uint8_t cmd) { xfer(cmd, NULL, NULL, 0); }
static void write_reg(uint8_t a, uint8_t v) { xfer(a, &v, NULL, 1); }

static uint8_t read_status(uint8_t a)
{
    uint8_t v = 0;
    xfer(a | F_READ | F_BURST, NULL, &v, 1);
    return v;
}

// RXBYTES/TXBYTES/MARCSTATE can glitch while changing (errata): read until two reads agree.
static uint8_t read_status_stable(uint8_t a)
{
    uint8_t v1 = read_status(a), v2;
    for (int i = 0; i < 8; i++) {
        v2 = read_status(a);
        if (v1 == v2) return v1;
        v1 = v2;
    }
    return v1;
}

static void IRAM_ATTR gdo0_isr(void *arg)
{
    (void)arg;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_rx_sem, &woken);
    if (woken) portYIELD_FROM_ISR();
}

// ---- configuration
static int s_reg_errors = -1;           // -1 = not checked yet
static char s_reg_report[72];
static uint8_t s_regs[48][2];           // what configure() wrote, for the read-back
static size_t s_nregs;

// Compare the registers with what configure() wrote. Calibration overwrites FSCAL3..FSCAL1, so a
// check while running (cal_done) skips those. Returns the number that differ; report names the first.
static int verify_regs(bool cal_done, char *report, size_t len)
{
    int bad = 0;
    report[0] = '\0';
    for (size_t i = 0; i < s_nregs; i++) {
        if (cal_done && s_regs[i][0] >= R_FSCAL3 && s_regs[i][0] <= R_FSCAL1) continue;
        uint8_t got = 0;
        xfer(s_regs[i][0] | F_READ, NULL, &got, 1);
        if (got == s_regs[i][1]) continue;
        if (bad == 0)
            snprintf(report, len, "eerste: register 0x%02X geschreven 0x%02X, gelezen 0x%02X", s_regs[i][0],
                     s_regs[i][1], got);
        bad++;
        ESP_LOGE(TAG, "Register 0x%02X: geschreven 0x%02X, gelezen 0x%02X", s_regs[i][0], s_regs[i][1], got);
    }
    return bad;
}

static void configure(void)
{
    uint32_t freq = (uint32_t)(((uint64_t)s_cfg.freq_khz * 1000ULL * 65536ULL + 13000000ULL) / 26000000ULL);
    const drate_regs_t *dr = &DRATES[(unsigned)s_cfg.drate < sizeof(DRATES) / sizeof(DRATES[0]) ? s_cfg.drate : 0];
    const uint8_t regs[][2] = {
        {R_IOCFG2, 0x2E},    // GDO2 high-impedance (not used)
        {R_IOCFG0, 0x07},    // GDO0: packet with CRC OK received, cleared when FIFO is read
        {R_FIFOTHR, 0x47},
        {R_SYNC1, s_cfg.sync1},
        {R_SYNC0, s_cfg.sync0},
        {R_PKTLEN, 61},      // max length in variable-length mode
        {R_PKTCTRL1, 0x6D},  // PQT 3 (sync only after a real preamble), CRC autoflush,
                             // append RSSI/LQI, address check (no broadcast)
        {R_PKTCTRL0, 0x45},  // whitening, CRC on, variable length
        {R_ADDR, s_cfg.addr},
        {R_CHANNR, 0x00},
        {R_FSCTRL1, 0x06},
        {R_FSCTRL0, 0x00},
        {R_FREQ2, (uint8_t)(freq >> 16)},
        {R_FREQ1, (uint8_t)(freq >> 8)},
        {R_FREQ0, (uint8_t)freq},
        {R_MDMCFG4, dr->mdmcfg4},   // RX bandwidth + data rate exponent
        {R_MDMCFG3, dr->mdmcfg3},   // data rate mantissa
        {R_MDMCFG2, 0x13},   // GFSK, 30/32 sync bits
        {R_MDMCFG1, 0x32},   // 6 preamble bytes (room for AGC settling + preamble-quality gate)
        {R_MDMCFG0, 0xF8},
        {R_DEVIATN, dr->deviatn},
        {R_MCSM2, 0x07},
        {R_MCSM1, 0x00},     // no CCA; after RX -> IDLE (freezes FREQEST, fresh calibration on
                             // the restart of RX), after TX -> IDLE
                             // (controller only; p1-transmitter has 0x0C, it does not receive)
        {R_MCSM0, 0x18},     // autocal IDLE -> RX/TX
        {R_FOCCFG, 0x16},
        {R_BSCFG, 0x6C},
        {R_AGCCTRL2, 0x43},
        {R_AGCCTRL1, 0x40},
        {R_AGCCTRL0, 0x91},
        {R_WORCTRL, 0xFB},
        {R_FREND1, 0x56},
        {R_FREND0, 0x10},    // PA_POWER index 0
        {R_FSCAL3, 0xE9},
        {R_FSCAL2, 0x2A},
        {R_FSCAL1, 0x00},
        {R_FSCAL0, 0x1F},
        {R_FSTEST, 0x59},
        {R_TEST2, 0x81},
        {R_TEST1, 0x35},
        {R_TEST0, 0x09},
    };
    _Static_assert(sizeof(regs) <= sizeof(s_regs), "s_regs too small");
    memcpy(s_regs, regs, sizeof(regs));
    s_nregs = sizeof(regs) / sizeof(regs[0]);
    for (size_t i = 0; i < s_nregs; i++) write_reg(regs[i][0], regs[i][1]);
    write_reg(A_PATABLE, s_cfg.patable);

    // Read every register back: finding the chip only proves that reading works. A register that
    // did not take the value (wiring, timing) leaves the chip on another frequency or packet format.
    int bad = verify_regs(false, s_reg_report, sizeof(s_reg_report));
    s_reg_errors = bad;
    if (bad) ESP_LOGE(TAG, "%d van %u registers wijken af: de radio staat niet goed ingesteld", bad, (unsigned)s_nregs);
    else ESP_LOGI(TAG, "Alle %u registers goed teruggelezen", (unsigned)s_nregs);
}

void cc1101_set_diag(bool on)
{
    s_diag = on;
}

int cc1101_check_config(void)
{
    if (!s_lock || s_nregs == 0) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    char rep[72];
    int bad = verify_regs(true, rep, sizeof(rep));
    if (bad) {
        // E.g. a short supply dip: the chip restarted with its defaults but still answers on SPI.
        s_cfg_lost++;
        s_cfg_lost_us = esp_timer_get_time();
        snprintf(s_cfg_lost_report, sizeof(s_cfg_lost_report), "%d weg, %s", bad, rep);
        ESP_LOGE(TAG, "CC1101 had zijn instellingen niet meer (%d registers): opnieuw ingesteld", bad);
        strobe(C_SIDLE);
        configure();
        strobe(C_SFRX);
        strobe(C_SRX);
        s_last_cal_us = esp_timer_get_time();
    }
    xSemaphoreGive(s_lock);
    return bad;
}

uint32_t cc1101_drops(void)
{
    return s_drops;
}

uint32_t cc1101_cfg_lost(int64_t *last_us, const char **report)
{
    if (last_us) *last_us = s_cfg_lost_us;
    if (report) *report = s_cfg_lost_report;
    return s_cfg_lost;
}

int cc1101_reg_errors(void)
{
    return s_reg_errors;
}

const char *cc1101_reg_report(void)
{
    return s_reg_report;
}

esp_err_t cc1101_init(const cc1101_cfg_t *cfg)
{
    s_cfg = *cfg;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_rx_sem) s_rx_sem = xSemaphoreCreateBinary();

    gpio_config_t cs = {.pin_bit_mask = 1ULL << cfg->csn_gpio, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&cs);
    gpio_set_level(cfg->csn_gpio, 1);

    spi_bus_config_t bus = {
        .sclk_io_num = cfg->sck_gpio,
        .mosi_io_num = cfg->mosi_gpio,
        .miso_io_num = cfg->miso_gpio,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 70,
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED);
    if (err != ESP_OK) return err;
    spi_device_interface_config_t dev = {
        .clock_speed_hz = 4 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = -1,          // CSn by hand: we must wait for MISO low after selecting
        .queue_size = 1,
    };
    err = spi_bus_add_device(SPI2_HOST, &dev, &s_dev);
    if (err != ESP_OK) return err;

    // Manual power-on reset (datasheet 19.1.2)
    gpio_set_level(cfg->csn_gpio, 1);
    esp_rom_delay_us(30);
    gpio_set_level(cfg->csn_gpio, 0);
    esp_rom_delay_us(30);
    gpio_set_level(cfg->csn_gpio, 1);
    esp_rom_delay_us(45);
    strobe(C_SRES);
    vTaskDelay(pdMS_TO_TICKS(2));

    uint8_t part = read_status(S_PARTNUM), ver = read_status(S_VERSION);
    if (ver == 0x00 || ver == 0xFF) {
        ESP_LOGE(TAG, "Geen CC1101 gevonden (PARTNUM 0x%02X VERSION 0x%02X); controleer bedrading", part, ver);
        return ESP_ERR_NOT_FOUND;
    }
    configure();
    strobe(C_SIDLE);
    strobe(C_SFRX);
    strobe(C_SFTX);

    if (cfg->gdo0_gpio >= 0) {
        gpio_config_t g = {.pin_bit_mask = 1ULL << cfg->gdo0_gpio, .mode = GPIO_MODE_INPUT,
                           .intr_type = GPIO_INTR_POSEDGE};
        gpio_config(&g);
        err = gpio_install_isr_service(0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
        gpio_isr_handler_add(cfg->gdo0_gpio, gdo0_isr, NULL);
    }
    ESP_LOGI(TAG, "CC1101 gevonden (PARTNUM 0x%02X VERSION 0x%02X), %lu.%03lu MHz, %s, adres 0x%02X",
             part, ver, (unsigned long)(cfg->freq_khz / 1000), (unsigned long)(cfg->freq_khz % 1000),
             cc1101_drate_name(cfg->drate), cfg->addr);
    return ESP_OK;
}

uint8_t cc1101_marcstate(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint8_t m = read_status_stable(S_MARCSTATE) & 0x1F;
    xSemaphoreGive(s_lock);
    return m;
}

esp_err_t cc1101_send(const uint8_t *payload, size_t len)
{
    if (len == 0 || len > 60) return ESP_ERR_INVALID_SIZE;
    uint8_t buf[62];
    buf[0] = (uint8_t)(len + 1);   // length byte counts the address byte
    buf[1] = s_cfg.addr;
    memcpy(buf + 2, payload, len);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    strobe(C_SIDLE);
    strobe(C_SFTX);
    xfer(A_FIFO | F_BURST, buf, NULL, len + 2);
    strobe(C_STX);
    esp_err_t err = ESP_ERR_TIMEOUT;
    int64_t t0 = esp_timer_get_time();
    while (esp_timer_get_time() - t0 < 250000) {      // 71 bytes: 15 ms (38.4k) .. 60 ms (9.6k) + cal
        uint8_t m = read_status_stable(S_MARCSTATE) & 0x1F;
        if (m == MS_IDLE) { err = ESP_OK; break; }
        if (m == MS_TXUNF) { err = ESP_FAIL; break; }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    if (err != ESP_OK) {
        strobe(C_SIDLE);
        strobe(C_SFTX);
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t cc1101_start_rx(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strobe(C_SIDLE);
    strobe(C_SFRX);
    strobe(C_SRX);                                  // calibrates (FS_AUTOCAL IDLE -> RX)
    s_last_cal_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

int cc1101_freq_offset_hz(void)
{
    return s_freq_offset_hz;
}

uint32_t cc1101_silence_recals(void)
{
    return s_silence_recals;
}

int cc1101_rssi_now(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint8_t m = read_status_stable(S_MARCSTATE) & 0x1F;
    int dbm = (m == MS_RX) ? rssi_to_dbm(read_status(S_RSSI)) : 0;
    xSemaphoreGive(s_lock);
    return dbm;
}

int cc1101_receive(uint8_t *buf, size_t cap, int *rssi_dbm, uint8_t *lqi, uint32_t timeout_ms)
{
    bool signalled = xSemaphoreTake(s_rx_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    int ret = 0;
    uint8_t rxb = read_status_stable(S_RXBYTES);
    uint8_t m = read_status_stable(S_MARCSTATE) & 0x1F;
    if ((rxb & 0x80) || m == MS_RXOVF) {
        ret = -1;                                   // overflow: flush below
    } else if ((rxb & 0x7F) > 0 &&
               (signalled || m == MS_IDLE || (s_cfg.gdo0_gpio >= 0 && gpio_get_level(s_cfg.gdo0_gpio)))) {
        // complete packet: GDO0 interrupt, or GDO0 still high (interrupt missed)
        uint8_t n = rxb & 0x7F;
        uint8_t plen = 0;
        xfer(A_FIFO | F_READ, NULL, &plen, 1);      // length byte (includes the address byte)
        if (plen < 1 || (size_t)plen - 1 > cap || n < (uint8_t)(plen + 3)) {
            ret = -1;
        } else {
            uint8_t tmp[64];
            xfer(A_FIFO | F_READ | F_BURST, NULL, tmp, (size_t)plen + 2);   // addr, payload, RSSI, LQI
            uint8_t status_lqi = tmp[plen + 1];
            if (!(status_lqi & 0x80) || tmp[0] != s_cfg.addr) {
                ret = -1;                           // CRC not OK (autoflush normally drops these)
            } else {
                memcpy(buf, tmp + 1, (size_t)plen - 1);
                // Frequency offset the demodulator measured on this packet. The chip went to
                // IDLE at the end of the packet, so the frequency correction no longer follows
                // the noise. 26 MHz / 2^14 per step.
                s_freq_offset_hz = (int)((int8_t)read_status(S_FREQEST) * 26000000LL / 16384);
                s_last_pkt_us = esp_timer_get_time();
                if (rssi_dbm) *rssi_dbm = rssi_to_dbm(tmp[plen]);
                if (lqi) *lqi = status_lqi & 0x7F;
                ret = plen - 1;
            }
        }
    }
    // RXOFF_MODE = IDLE: after every packet (also after a CRC error, which autoflush drops) the
    // chip is IDLE. Restart RX after a packet, an error, when it is out of RX, or after 10 s of
    // silence; SRX from IDLE recalibrates (~1 ms, right after a packet: no risk for the next one).
    // After a CRC error nobody wakes us: up to timeout_ms deaf.
    // 0x08..0x0F = calibration / settling / RX / RX end: in RX.
    bool in_rx = (m >= 0x08 && m <= 0x0F);
    // IDLE with an empty FIFO and no packet: the chip ended a reception and flushed it itself
    // (CRC or address wrong, autoflush), or it restarted.
    if (s_diag && ret == 0 && m == MS_IDLE && (rxb & 0x7F) == 0) s_drops++;
    int64_t now = esp_timer_get_time();
    int64_t quiet_since = s_last_pkt_us > s_last_cal_us ? s_last_pkt_us : s_last_cal_us;
    bool silence = ret == 0 && in_rx && now - quiet_since > SILENCE_RECAL_US;
    if (silence) s_silence_recals++;
    if (ret != 0 || !in_rx || silence) {
        strobe(C_SIDLE);
        strobe(C_SFRX);
        strobe(C_SRX);
        s_last_cal_us = now;
    }
    xSemaphoreGive(s_lock);
    return ret;
}
