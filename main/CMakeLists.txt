idf_component_register(SRCS "main.c" "dsmr.c" "sdm_core.c" "display.c" "wifi_setup.c" "cc1101.c" "p1_radio.c" "radio_crypt.c"
                            "settings.c" "cfg_store.c" "webui.c" "maint_ap.c"
                            "growatt_core.c" "growatt.c" "ha_mqtt.c" "regel.c" "sessy.c"
                       INCLUDE_DIRS "."
                       EMBED_TXTFILES "webui.html"
                       PRIV_REQUIRES driver esp_driver_gpio esp_driver_spi esp_lcd esp_wifi
                                     esp_netif esp_event esp_timer esp_http_server esp_http_client nvs_flash lwip mbedtls
                                     json app_update esp_app_format mqtt)
