// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// CC1101 radio link from the P1 sender. Pins and RF settings are deliberately a header and not
// Kconfig: changing them recompiles only this component. Radio on/off and the data rate are
// settings (settings.h: menuconfig default, web page).
//
// Frequency, address and sync word MUST be identical in p1-transmitter/main/radio_config.h.
#pragma once

// LilyGO T-Display S3, free header pins (RS485 uses 1, 2, 10; the LCD uses 5-9 and 38-48)
#define RADIO_SCK_GPIO      12
#define RADIO_MOSI_GPIO     11
#define RADIO_MISO_GPIO     13
#define RADIO_CSN_GPIO      21
#define RADIO_GDO0_GPIO     16      // packet received (IOCFG0 = 0x07)

#define RADIO_FREQ_KHZ      434420
#define RADIO_ADDR          0x5A
#define RADIO_SYNC1         0xC5
#define RADIO_SYNC0         0x7A
#define RADIO_PATABLE       0xC0    // only used for sending; the controller only receives

// Radio is the primary source. UDP telegrams (WiFi backup) are ignored while the last radio
// packet is younger than this.
#define RADIO_PRIMARY_HOLD_MS 3000
