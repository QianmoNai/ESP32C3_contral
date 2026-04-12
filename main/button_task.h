#ifndef BUTTON_TASK_H
#define BUTTON_TASK_H

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

/**
 * @brief 按键配置结构体
 */
typedef struct {
    uint8_t gpio_num;      // GPIO 引脚号
    bool active_low;       // 是否为低电平触发
} button_config_t;

/**
 * @brief 按键任务配置
 */
typedef struct {
    uint8_t num_buttons;                   // 按键数量
    button_config_t buttons[4];           // 按键配置数组，最多 4 个按键
    uint32_t scan_interval_ms;            // 扫描间隔（毫秒）
    uint32_t debounce_delay_ms;           // 消抖延时（毫秒）
} button_task_config_t;

/**
 * @brief 按键事件结构体
 */
typedef struct {
    uint8_t button_id;     // 按下的按键 ID (0-3)
    uint32_t timestamp;    // 时间戳
    bool pressed;          // 按下为 true，释放为 false
} button_event_t;

/**
 * @brief 初始化按键任务
 * 
 * @param config 按键任务配置指针
 * @return esp_err_t ESP_OK 成功，其他失败
 */
esp_err_t button_task_init(const button_task_config_t* config);

/**
 * @brief 启动按键任务
 * 
 * @return esp_err_t ESP_OK 成功，其他失败
 */
esp_err_t button_task_start(void);

/**
 * @brief 获取按键事件
 * 
 * @param event 按键事件指针
 * @return esp_err_t ESP_OK 有事件，ESP_ERR_TIMEOUT 无事件
 */
esp_err_t button_task_get_event(button_event_t* event);

/**
 * @brief 停止按键任务
 * 
 * @return esp_err_t ESP_OK 成功，其他失败
 */
esp_err_t button_task_stop(void);

#endif // BUTTON_TASK_H
