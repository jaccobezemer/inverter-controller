// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "sessy.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mdns.h"

static const char *TAG = "sessy";

#define INTERVAL_MS 2000
#define TIMEOUT_MS  3000
#define STRATEGY_EVERY 3           // ask for the strategy every so many rounds
#define MAX_EVERY      30          // and for the maximum power (once a minute)

#define SEARCH_MS      5000        // how long one mDNS search takes
#define SEARCH_AGAIN   5           // search again after so many failures in a row

static const char *s_host, *s_user, *s_pass;
static char s_found[24];               // address found with mDNS, "" = none; sessy task only
static const volatile int32_t *s_enabled;
static SemaphoreHandle_t s_lock;       // NULL = not started
static sessy_state_t s_state;          // fresh and age_ms are filled in by sessy_get()
static int64_t s_ok_us;                // time of the last good answer, 0 = never

typedef struct {
    char b[4096];
    size_t n;
} body_t;

static esp_err_t on_http(esp_http_client_event_t *e)
{
    body_t *body = (body_t *)e->user_data;
    if (e->event_id == HTTP_EVENT_ON_DATA && e->data_len > 0) {
        size_t room = sizeof(body->b) - 1 - body->n;
        size_t n = (size_t)e->data_len < room ? (size_t)e->data_len : room;
        memcpy(body->b + body->n, e->data, n);
        body->n += n;
    }
    return ESP_OK;
}

// "Basic <base64 of user:password>"
static bool auth_header(char *out, size_t cap)
{
    char up[100];
    int n = snprintf(up, sizeof(up), "%s:%s", s_user, s_pass);
    if (n < 0 || n >= (int)sizeof(up) || cap < 8) return false;
    size_t len = 0;
    memcpy(out, "Basic ", 6);
    if (mbedtls_base64_encode((unsigned char *)out + 6, cap - 7, &len, (const unsigned char *)up, (size_t)n) != 0)
        return false;
    out[6 + len] = '\0';
    return true;
}

static bool parse_strategy(const char *json, sessy_state_t *v)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(root, "strategy");
    bool ok = cJSON_IsString(s);
    if (ok) {
        const char *t = s->valuestring;
        if (!strncmp(t, "POWER_STRATEGY_", 15)) t += 15;
        strlcpy(v->strategy, t, sizeof(v->strategy));
        v->idle = !strcmp(t, "IDLE");
    }
    cJSON_Delete(root);
    return ok;
}

static bool parse_max(const char *json, sessy_state_t *v)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(root, "max_power");
    bool ok = cJSON_IsNumber(m) && m->valuedouble >= 100.0 && m->valuedouble <= 10000.0;
    if (ok) v->max_w = (float)m->valuedouble;
    cJSON_Delete(root);
    return ok;
}

static bool parse_status(const char *json, sessy_state_t *v)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(root, "sessy");
    const cJSON *soc = cJSON_GetObjectItemCaseSensitive(s, "state_of_charge");
    const cJSON *power = cJSON_GetObjectItemCaseSensitive(s, "power");
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(s, "system_state");
    bool ok = cJSON_IsNumber(soc) && cJSON_IsNumber(power);
    if (ok) {
        const char *t = cJSON_IsString(state) ? state->valuestring : "?";
        if (!strncmp(t, "SYSTEM_STATE_", 13)) t += 13;
        strlcpy(v->state, t, sizeof(v->state));
        v->soc = (float)soc->valuedouble;
        v->charge_w = -(float)power->valuedouble;      // the API counts delivering as positive
        v->full = v->soc >= 0.995f || strstr(t, "BATTERY_FULL") != NULL;
    }
    cJSON_Delete(root);
    return ok;
}

// The address to use: the one filled in, otherwise the one found.
static const char *address(void)
{
    return s_host[0] ? s_host : s_found;
}

// Searches the battery like SessyPilot does: a web server (_http._tcp) with a host name starting with
// "sessy" and TXT device=Sessy Dongle. The P1 meter of Sessy has another device type.
// Leaves s_found as it is when nothing is found.
static bool search(void)
{
    mdns_result_t *results = NULL;
    if (mdns_query_ptr("_http", "_tcp", SEARCH_MS, 40, &results) != ESP_OK) return false;
    bool found = false;
    for (const mdns_result_t *r = results; r && !found; r = r->next) {
        if (!r->hostname || strncasecmp(r->hostname, "sessy", 5) != 0) continue;
        bool battery = false;
        for (size_t i = 0; i < r->txt_count; i++) {
            const mdns_txt_item_t *t = &r->txt[i];
            if (t->key && t->value && !strcmp(t->key, "device") && !strcmp(t->value, "Sessy Dongle")) battery = true;
        }
        if (!battery) continue;
        for (const mdns_ip_addr_t *a = r->addr; a; a = a->next) {
            if (a->addr.type != ESP_IPADDR_TYPE_V4) continue;
            snprintf(s_found, sizeof(s_found), IPSTR, IP2STR(&a->addr.u_addr.ip4));
            ESP_LOGI(TAG, "Sessy gevonden: %s (%s)", r->hostname, s_found);
            found = true;
            break;
        }
    }
    mdns_query_results_free(results);
    return found;
}

// One GET on a fresh connection. Fills v, or err on failure.
static bool ask(const char *path, bool (*parse)(const char *json, sessy_state_t *v), sessy_state_t *v, char *err,
                size_t err_len)
{
    static body_t body;                // called from the sessy task only
    char url[112], auth[160];
    if (address()[0] == '\0') {
        strlcpy(err, "niet gevonden op het netwerk, er wordt verder gezocht", err_len);
        return false;
    }
    if (!auth_header(auth, sizeof(auth))) {
        strlcpy(err, "gebruikersnaam of wachtwoord te lang", err_len);
        return false;
    }
    snprintf(url, sizeof(url), "http://%.63s%.40s", address(), path);
    body.n = 0;
    const esp_http_client_config_t c = {
        .url = url,
        .timeout_ms = TIMEOUT_MS,
        .event_handler = on_http,
        .user_data = &body,
    };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) {
        strlcpy(err, "ongeldig adres", err_len);
        return false;
    }
    esp_http_client_set_header(h, "Accept", "application/json");
    esp_http_client_set_header(h, "Authorization", auth);
    esp_err_t r = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    body.b[body.n] = '\0';
    if (status == 401 || status == 403) {
        strlcpy(err, "gebruikersnaam of wachtwoord geweigerd", err_len);
        return false;
    }
    if (r != ESP_OK) {
        strlcpy(err, "niet bereikbaar", err_len);
        return false;
    }
    if (status != 200) {
        snprintf(err, err_len, "antwoord met HTTP-code %d", status);
        return false;
    }
    if (!parse(body.b, v)) {
        strlcpy(err, "antwoord niet begrepen", err_len);
        return false;
    }
    return true;
}

static void sessy_task(void *arg)
{
    (void)arg;
    bool was_ok = true;
    uint32_t round = 0;
    int fails = 0;                     // in a row
    for (;;) {
        if (*s_enabled) {
            if (!s_host[0] && (!s_found[0] || fails >= SEARCH_AGAIN)) {
                search();
                fails = 0;
            }
            sessy_state_t v = {0};
            char err[64] = "";
            bool ok = ask("/api/v1/power/status", parse_status, &v, err, sizeof(err));
            bool strategy_ok = ok && round % STRATEGY_EVERY == 0 &&
                               ask("/api/v1/power/active_strategy", parse_strategy, &v, err, sizeof(err));
            // Not every firmware may have this one: a failure is no error, the setting is used instead.
            char ignored[64];
            bool max_ok = ok && round % MAX_EVERY == 1 &&
                          ask("/api/v1/system/settings", parse_max, &v, ignored, sizeof(ignored));
            if (ok) round++;
            fails = ok ? 0 : fails + 1;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            strlcpy(s_state.addr, address(), sizeof(s_state.addr));
            s_state.found = !s_host[0];
            if (ok) {
                s_state.seen = true;
                s_state.soc = v.soc;
                s_state.charge_w = v.charge_w;
                s_state.full = v.full;
                strlcpy(s_state.state, v.state, sizeof(s_state.state));
                s_state.ok++;
                s_ok_us = esp_timer_get_time();
                if (strategy_ok) {                 // otherwise the last known one stays
                    s_state.idle = v.idle;
                    strlcpy(s_state.strategy, v.strategy, sizeof(s_state.strategy));
                }
                if (max_ok) s_state.max_w = v.max_w;
            } else {
                s_state.failed++;
            }
            strlcpy(s_state.error, err, sizeof(s_state.error));
            xSemaphoreGive(s_lock);
            if (ok != was_ok) {
                if (ok) ESP_LOGI(TAG, "Sessy antwoordt weer");
                else ESP_LOGW(TAG, "Sessy: %s", err);
                was_ok = ok;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(INTERVAL_MS));
    }
}

void sessy_start(const char *host, const char *user, const char *pass, const int32_t *enabled)
{
    if (s_lock) return;
    s_host = host;
    s_user = user;
    s_pass = pass;
    s_enabled = enabled;
    s_lock = xSemaphoreCreateMutex();
    if (s_lock) xTaskCreate(sessy_task, "sessy", 6144, NULL, 4, NULL);
}

void sessy_get(sessy_state_t *s)
{
    memset(s, 0, sizeof(*s));
    s->age_ms = -1;
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *s = s_state;
    int64_t t = s_ok_us;
    xSemaphoreGive(s_lock);
    s->age_ms = t ? (esp_timer_get_time() - t) / 1000 : -1;
    s->fresh = t != 0 && s->age_ms < SESSY_STALE_MS;
}
