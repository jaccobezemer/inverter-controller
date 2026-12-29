// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Publishes the inverter values over MQTT, with Home Assistant discovery (the sensors appear by
// themselves). Topics, with <host> = the hostname from the settings:
//   <host>/status             "online" / "offline" (last will): the controller itself
//   <host>/omvormer/status    "online" / "offline": the inverter answers
//   <host>/omvormer/state     JSON with all values
//   homeassistant/sensor/...  discovery (retained)
// Publishes only, subscribes to nothing.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "growatt.h"

// Needs the network stack (esp_netif_init). Connects as soon as there is WiFi and keeps trying.
// The strings must stay valid. Calling it again does nothing.
void ha_mqtt_start(const char *host, int port, const char *user, const char *pass, const char *hostname,
                   gw_proto_t proto);

// Callback for growatt_start: publishes the state when connected, otherwise drops it.
void ha_mqtt_publish(const growatt_state_t *s);

// Text for the status page, e.g. "verbonden met 192.168.1.5".
void ha_mqtt_status(char *b, size_t n);
