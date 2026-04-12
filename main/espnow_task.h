#ifndef ESPNOW_TASK_H
#define ESPNOW_TASK_H

#include "esp_err.h"

/**
 * @brief 启动ESP-NOW通信任务
 * 
 * @return esp_err_t ESP_OK表示成功，其他表示失败
 */
esp_err_t espnow_task_start(void);

/**
 * @brief 停止ESP-NOW通信任务
 * 
 * @return esp_err_t ESP_OK表示成功，其他表示失败
 */
esp_err_t espnow_task_stop(void);

#endif // ESPNOW_TASK_H