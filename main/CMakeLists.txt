idf_component_register(SRCS 
                        "hello_world_main.c"
                        "ble_manager.c"
                        "espnow_comm.c"
                        "espnow_task.c"
                        "button_task.c"
                        "oled_display.c"
                    PRIV_REQUIRES spi_flash esp_wifi esp_netif esp_event nvs_flash driver bt
                    INCLUDE_DIRS ".")
