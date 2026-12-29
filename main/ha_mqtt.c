// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "ha_mqtt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "mqtt_client.h"

static const char *TAG = "mqtt-ha";

#define DISCOVERY_PREFIX "homeassistant"

#define P_RTU2 0x01                // protocols that supply the value
#define P_VPP  0x02
#define P_ALL  (P_RTU2 | P_VPP)

typedef struct {
    const char *key;               // JSON key, also in unique_id and the discovery topic: do not change
    const char *name;
    const char *unit;              // NULL = none
    const char *dev_class;         // NULL = none
    const char *state_class;
    int decimals;
    unsigned protos;
    size_t off;                    // float in gw_values_t
} sensor_t;

#define V(m) offsetof(gw_values_t, m)
static const sensor_t SENSORS[] = {
    {"pv_power", "PV-vermogen", "W", "power", "measurement", 0, P_ALL, V(pv_w)},
    {"pv1_power", "PV1 vermogen", "W", "power", "measurement", 0, P_ALL, V(pv_str_w[0])},
    {"pv1_voltage", "PV1 spanning", "V", "voltage", "measurement", 1, P_ALL, V(pv_v[0])},
    {"pv1_current", "PV1 stroom", "A", "current", "measurement", 1, P_ALL, V(pv_a[0])},
    {"pv2_power", "PV2 vermogen", "W", "power", "measurement", 0, P_ALL, V(pv_str_w[1])},
    {"pv2_voltage", "PV2 spanning", "V", "voltage", "measurement", 1, P_ALL, V(pv_v[1])},
    {"pv2_current", "PV2 stroom", "A", "current", "measurement", 1, P_ALL, V(pv_a[1])},
    {"ac_power", "AC-vermogen", "W", "power", "measurement", 0, P_ALL, V(ac_w)},
    {"grid_voltage", "Netspanning", "V", "voltage", "measurement", 1, P_ALL, V(grid_v)},
    {"grid_current", "Netstroom", "A", "current", "measurement", 1, P_ALL, V(grid_a)},
    {"grid_frequency", "Netfrequentie", "Hz", "frequency", "measurement", 2, P_ALL, V(grid_hz)},
    {"energy_today", "Opbrengst vandaag", "kWh", "energy", "total_increasing", 1, P_RTU2, V(e_today_kwh)},
    {"energy_total", "Opbrengst totaal", "kWh", "energy", "total_increasing", 1, P_ALL, V(e_total_kwh)},
    {"temperature", "Temperatuur", "\u00b0C", "temperature", "measurement", 1, P_ALL, V(temp_c)},
    {"pv1_energy_today", "PV1 energie vandaag", "kWh", "energy", "total_increasing", 1, P_RTU2, V(epv_today_kwh[0])},
    {"pv1_energy_total", "PV1 energie totaal", "kWh", "energy", "total_increasing", 1, P_RTU2, V(epv_total_kwh[0])},
    {"pv2_energy_today", "PV2 energie vandaag", "kWh", "energy", "total_increasing", 1, P_RTU2, V(epv_today_kwh[1])},
    {"pv2_energy_total", "PV2 energie totaal", "kWh", "energy", "total_increasing", 1, P_RTU2, V(epv_total_kwh[1])},
    {"pv_energy_today", "PV-energie vandaag", "kWh", "energy", "total_increasing", 1, P_RTU2, V(epv_all_today_kwh)},
    {"pv_energy_total", "PV-energie totaal", "kWh", "energy", "total_increasing", 1, P_RTU2, V(epv_all_total_kwh)},
    {"ipm_temperature", "IPM-temperatuur", "\u00b0C", "temperature", "measurement", 1, P_RTU2, V(ipm_c)},
    {"work_hours", "Bedrijfsuren", "h", "duration", "total_increasing", 1, P_RTU2, V(work_h)},
};
#define N_SENSORS (sizeof(SENSORS) / sizeof(SENSORS[0]))

// Whole numbers next to the measurements (no unit): raw codes.
static const struct { const char *key, *name; } CODES[] = {
    {"status", "Statuscode"}, {"fault", "Foutcode"}, {"warning", "Waarschuwingscode"},
};

static esp_mqtt_client_handle_t s_client;
static volatile bool s_connected;
static const char *volatile s_problem = "";   // why there is no connection; points to a constant
static const char *s_host;
static bool s_no_host;                        // MQTT on, but no broker filled in
static gw_proto_t s_proto;
static char s_id[24];                         // unique per board, does not follow the hostname
static char s_t_bridge[48], s_t_inv[64], s_t_state[64];

static void mqtt_send(const char *topic, const char *data, int qos, bool retain)
{
    // Sends at once and may wait for the network. Fine here: only the inverter reader and the MQTT
    // task call this. (The esp-mqtt queue sends too slowly for the burst of discovery messages.)
    if (esp_mqtt_client_publish(s_client, topic, data, 0, qos, retain) < 0)
        ESP_LOGW(TAG, "%s niet verstuurd", topic);
}

static void mqtt_send_json(const char *topic, cJSON *o, int qos, bool retain)
{
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!s) return;
    mqtt_send(topic, s, qos, retain);
    free(s);
}

static void add_avail(cJSON *arr, const char *topic)
{
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "topic", topic);
    cJSON_AddItemToArray(arr, a);
}

static void discover(const char *key, const char *name, const sensor_t *d)
{
    char b[96];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", name);
    if (snprintf(b, sizeof(b), "%s_%s", s_id, key) < 0) b[0] = '\0';
    cJSON_AddStringToObject(o, "unique_id", b);
    cJSON_AddStringToObject(o, "state_topic", s_t_state);
    if (snprintf(b, sizeof(b), "{{ value_json.%s | default('None') }}", key) < 0) b[0] = '\0';
    cJSON_AddStringToObject(o, "value_template", b);
    if (d) {
        if (d->unit) cJSON_AddStringToObject(o, "unit_of_measurement", d->unit);
        if (d->dev_class) cJSON_AddStringToObject(o, "device_class", d->dev_class);
        if (d->state_class) cJSON_AddStringToObject(o, "state_class", d->state_class);
        cJSON_AddNumberToObject(o, "suggested_display_precision", d->decimals);
    } else {
        cJSON_AddStringToObject(o, "entity_category", "diagnostic");
    }
    // Available only when both the controller and the inverter are online.
    cJSON *av = cJSON_AddArrayToObject(o, "availability");
    add_avail(av, s_t_bridge);
    add_avail(av, s_t_inv);
    cJSON_AddStringToObject(o, "availability_mode", "all");
    cJSON *dev = cJSON_AddObjectToObject(o, "device");
    cJSON *ids = cJSON_AddArrayToObject(dev, "identifiers");
    cJSON_AddItemToArray(ids, cJSON_CreateString(s_id));
    cJSON_AddStringToObject(dev, "name", "Growatt omvormer");
    cJSON_AddStringToObject(dev, "manufacturer", "Growatt");
    cJSON_AddStringToObject(dev, "model", "via Inverter Controller (RS485)");
    cJSON_AddStringToObject(dev, "sw_version", esp_app_get_description()->version);
    if (snprintf(b, sizeof(b), DISCOVERY_PREFIX "/sensor/%s/%s/config", s_id, key) < 0) b[0] = '\0';
    mqtt_send_json(b, o, 1, true);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    const esp_mqtt_event_handle_t e = (esp_mqtt_event_handle_t)data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Verbonden met de MQTT-broker %s", s_host);
        s_problem = "";
        mqtt_send(s_t_bridge, "online", 1, true);
        for (size_t i = 0; i < N_SENSORS; i++) {
            if (SENSORS[i].protos & (s_proto == GW_PROTO_VPP ? P_VPP : P_RTU2))
                discover(SENSORS[i].key, SENSORS[i].name, &SENSORS[i]);
        }
        for (size_t i = 0; i < sizeof(CODES) / sizeof(CODES[0]); i++) discover(CODES[i].key, CODES[i].name, NULL);
        s_connected = true;
        break;
    case MQTT_EVENT_DISCONNECTED:
        if (s_connected) ESP_LOGW(TAG, "Verbinding met de MQTT-broker weg");
        s_connected = false;
        break;
    case MQTT_EVENT_ERROR:
        if (e->error_handle && e->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            bool login = e->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_BAD_USERNAME ||
                         e->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED;
            s_problem = login ? "gebruikersnaam of wachtwoord geweigerd" : "geweigerd door de broker";
        } else {
            s_problem = "broker niet bereikbaar";
        }
        break;
    default:
        break;
    }
}

void ha_mqtt_start(const char *host, int port, const char *user, const char *pass, const char *hostname,
                   gw_proto_t proto)
{
    if (s_client) return;
    s_host = host;
    s_proto = proto;
    if (host[0] == '\0') {
        s_no_host = true;
        ESP_LOGW(TAG, "MQTT staat aan, maar er is geen broker ingevuld");
        return;
    }
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_id, sizeof(s_id), "p1mb_%02x%02x%02x", mac[3], mac[4], mac[5]);
    snprintf(s_t_bridge, sizeof(s_t_bridge), "%.31s/status", hostname);
    snprintf(s_t_inv, sizeof(s_t_inv), "%.31s/omvormer/status", hostname);
    snprintf(s_t_state, sizeof(s_t_state), "%.31s/omvormer/state", hostname);

    const esp_mqtt_client_config_t c = {
        .broker.address.hostname = host,
        .broker.address.port = (uint32_t)port,
        .broker.address.transport = MQTT_TRANSPORT_OVER_TCP,
        .credentials.client_id = s_id,
        .credentials.username = user[0] ? user : NULL,
        .credentials.authentication.password = user[0] && pass[0] ? pass : NULL,
        .session.keepalive = 30,
        .session.last_will = {.topic = s_t_bridge, .msg = "offline", .qos = 1, .retain = 1},
        .network.timeout_ms = 5000,
        .task.priority = 3,
    };
    s_client = esp_mqtt_client_init(&c);
    if (!s_client) {
        s_problem = "starten mislukt";
        return;
    }
    esp_mqtt_client_register_event(s_client, MQTT_EVENT_ANY, on_event, NULL);
    if (esp_mqtt_client_start(s_client) != ESP_OK) s_problem = "starten mislukt";
}

// A number with a fixed number of decimals (cJSON would print a float as 230.10000610351562).
static void add_fixed(cJSON *o, const char *key, float v, int decimals)
{
    char b[24];
    if (isnan(v)) return;
    int n = snprintf(b, sizeof(b), "%.*f", decimals, (double)v);
    if (n > 0 && n < (int)sizeof(b)) cJSON_AddRawToObject(o, key, b);
}

void ha_mqtt_publish(const growatt_state_t *s)
{
    if (!s_client || !s_connected) return;
    mqtt_send(s_t_inv, s->online ? "online" : "offline", 0, true);
    // Only fresh values: after a failed round the last ones are not sent again.
    static uint32_t sent_ok;
    if (!s->online || s->ok == sent_ok) return;
    sent_ok = s->ok;
    cJSON *o = cJSON_CreateObject();
    for (size_t i = 0; i < N_SENSORS; i++) {
        const sensor_t *d = &SENSORS[i];
        add_fixed(o, d->key, *(const float *)((const char *)&s->v + d->off), d->decimals);
    }
    cJSON_AddNumberToObject(o, "status", s->v.status);
    if (s->v.fault >= 0) cJSON_AddNumberToObject(o, "fault", s->v.fault);
    if (s->v.warning >= 0) cJSON_AddNumberToObject(o, "warning", s->v.warning);
    mqtt_send_json(s_t_state, o, 0, false);
}

void ha_mqtt_status(char *b, size_t n)
{
    const char *p = s_problem;
    if (s_no_host) strlcpy(b, "geen broker ingevuld (instellingen)", n);
    else if (s_connected) snprintf(b, n, "verbonden met %s", s_host);
    else if (p[0]) snprintf(b, n, "NIET verbonden: %s", p);
    else if (s_client) strlcpy(b, "verbinden...", n);
    else strlcpy(b, "wacht op WiFi", n);
}
