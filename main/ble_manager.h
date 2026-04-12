#ifndef BLE_MANAGER_H
#define BLE_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t ble_manager_init(void);
bool ble_manager_is_ready(void);
const char *ble_manager_get_status_text(void);
void ble_manager_set_espnow_ready(bool ready);
void ble_manager_update_button(uint32_t count, int last_button, bool send_ok);

#endif // BLE_MANAGER_H
