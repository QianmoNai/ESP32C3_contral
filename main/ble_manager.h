#ifndef BLE_MANAGER_H
#define BLE_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t ble_manager_init(void);
bool ble_manager_is_ready(void);
const char *ble_manager_get_status_text(void);
uint16_t ble_manager_copy_last_config(char *buffer, size_t buffer_len);
uint32_t ble_manager_get_config_version(void);
void ble_manager_set_espnow_ready(bool ready);
void ble_manager_update_button(uint32_t count, int last_button, bool send_ok);
void ble_manager_notify_status_message(const char *message);

#endif // BLE_MANAGER_H
