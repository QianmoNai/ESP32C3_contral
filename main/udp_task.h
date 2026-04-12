#ifndef UDP_TASK_H
#define UDP_TASK_H

#include "esp_err.h"

/**
 * @brief 启动UDP通信任务
 * 
 * @return esp_err_t ESP_OK表示成功，其他表示失败
 */
esp_err_t udp_task_start(void);

/**
 * @brief 停止UDP通信任务
 * 
 * @return esp_err_t ESP_OK表示成功，其他表示失败
 */
esp_err_t udp_task_stop(void);

#endif // UDP_TASK_H