idf_component_register(SRCS "main.c"
                            "shared_state.c"
                            "ble_hrs.c"
                            "heart_core.c"
                            "effects.c"
                            "web_portal.c"
                       INCLUDE_DIRS "."
                       REQUIRES bt nvs_flash esp_timer espressif__led_strip
                                esp_wifi esp_event esp_netif esp_http_server)
