#include "button_task.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>

static const char *TAG = "button_task";

// 按键状态
typedef struct {
    uint8_t gpio_num;
    bool active_low;
    bool last_state;
    bool current_state;
    uint32_t last_change_time;
    bool pressed;
} button_state_t;

static button_state_t s_buttons[4];
static uint8_t s_num_buttons = 0;
static uint32_t s_scan_interval_ms = 20;
static uint32_t s_debounce_delay_ms = 50;
static QueueHandle_t s_button_queue = NULL;
static TaskHandle_t s_button_task_handle = NULL;
static bool s_initialized = false;

/**
 * @brief 读取按键状态
 */
static bool read_button_state(uint8_t gpio_num, bool active_low)
{
    bool raw_state = gpio_get_level(gpio_num);
    return active_low ? (raw_state == 0) : (raw_state == 1);
}

/**
 * @brief 按键扫描任务
 */
static void button_scan_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Button scan task started");
    
    uint32_t tick_interval = pdMS_TO_TICKS(s_scan_interval_ms);
    uint32_t last_wake_time = xTaskGetTickCount();
    
    while (1) {
        // 扫描所有按键
        for (int i = 0; i < s_num_buttons; i++) {
            button_state_t *btn = &s_buttons[i];
            
            // 读取当前状态
            btn->current_state = read_button_state(btn->gpio_num, btn->active_low);
            
            // 检测状态变化
            if (btn->current_state != btn->last_state) {
                btn->last_change_time = xTaskGetTickCount();
                btn->last_state = btn->current_state;
            }
            
            // 消抖处理 - 检测按下
            if (btn->current_state && !btn->pressed) {
                // 按键状态稳定且超过消抖时间
                if ((xTaskGetTickCount() - btn->last_change_time) >= pdMS_TO_TICKS(s_debounce_delay_ms)) {
                    btn->pressed = true;
                    
                    // 发送按键按下事件
                    button_event_t event;
                    event.button_id = i;
                    event.timestamp = xTaskGetTickCount();
                    event.pressed = true;
                    
                    if (xQueueSend(s_button_queue, &event, pdMS_TO_TICKS(10)) != pdTRUE) {
                        ESP_LOGW(TAG, "Failed to send button %d press event to queue", i);
                    } else {
                        ESP_LOGI(TAG, "Button %d (GPIO%d) PRESSED", i, btn->gpio_num);
                    }
                }
            }
            // 消抖处理 - 检测释放
            else if (!btn->current_state && btn->pressed) {
                if ((xTaskGetTickCount() - btn->last_change_time) >= pdMS_TO_TICKS(s_debounce_delay_ms)) {
                    btn->pressed = false;
                    
                    // 发送按键释放事件（可选）
                    button_event_t event;
                    event.button_id = i;
                    event.timestamp = xTaskGetTickCount();
                    event.pressed = false;
                    
                    if (xQueueSend(s_button_queue, &event, pdMS_TO_TICKS(10)) != pdTRUE) {
                        ESP_LOGW(TAG, "Failed to send button %d release event to queue", i);
                    } else {
                        ESP_LOGD(TAG, "Button %d (GPIO%d) RELEASED", i, btn->gpio_num);
                    }
                }
            }
        }
        
        // 等待下次扫描
        vTaskDelayUntil(&last_wake_time, tick_interval);
    }
}

esp_err_t button_task_init(const button_task_config_t* config)
{
    if (!config || config->num_buttons == 0 || config->num_buttons > 4) {
        ESP_LOGE(TAG, "Invalid configuration");
        return ESP_ERR_INVALID_ARG;
    }
    
    ESP_LOGI(TAG, "Initializing button task with %d buttons", config->num_buttons);
    
    // 初始化 GPIO 和按键状态
    s_num_buttons = config->num_buttons;
    s_scan_interval_ms = config->scan_interval_ms > 0 ? config->scan_interval_ms : 20;
    s_debounce_delay_ms = config->debounce_delay_ms > 0 ? config->debounce_delay_ms : 50;
    
    for (int i = 0; i < s_num_buttons; i++) {
        s_buttons[i].gpio_num = config->buttons[i].gpio_num;
        s_buttons[i].active_low = config->buttons[i].active_low;
        s_buttons[i].last_state = false;
        s_buttons[i].current_state = false;
        s_buttons[i].last_change_time = 0;
        s_buttons[i].pressed = false;
        
        // 配置 GPIO
        gpio_config_t io_conf = {0};
        io_conf.pin_bit_mask = (1ULL << s_buttons[i].gpio_num);
        io_conf.mode = GPIO_MODE_INPUT;
        io_conf.pull_up_en = GPIO_PULLUP_ENABLE;  // 启用上拉电阻
        io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
        io_conf.intr_type = GPIO_INTR_DISABLE;
        
        esp_err_t ret = gpio_config(&io_conf);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to configure GPIO%d: %s", s_buttons[i].gpio_num, esp_err_to_name(ret));
            return ret;
        }
        
        ESP_LOGI(TAG, "Button %d configured on GPIO%d (active_%s)", 
                 i, s_buttons[i].gpio_num, s_buttons[i].active_low ? "low" : "high");
    }
    
    // 创建事件队列
    s_button_queue = xQueueCreate(10, sizeof(button_event_t));
    if (s_button_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create button event queue");
        return ESP_ERR_NO_MEM;
    }
    
    s_initialized = true;
    ESP_LOGI(TAG, "Button task initialized successfully");
    
    return ESP_OK;
}

esp_err_t button_task_start(void)
{
    if (!s_initialized) {
        ESP_LOGE(TAG, "Button task not initialized");
        return ESP_ERR_INVALID_STATE;
    }
    
    if (s_button_task_handle != NULL) {
        ESP_LOGW(TAG, "Button task already started");
        return ESP_ERR_INVALID_STATE;
    }
    
    // 创建按键扫描任务
    if (xTaskCreate(button_scan_task, "button_scan", 2048, NULL, 5, &s_button_task_handle) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create button scan task");
        s_button_task_handle = NULL;
        return ESP_FAIL;
    }
    
    ESP_LOGI(TAG, "Button scan task created (priority: 5, stack: 2048)");
    
    return ESP_OK;
}

esp_err_t button_task_get_event(button_event_t* event)
{
    if (!event || !s_initialized) {
        return ESP_ERR_INVALID_ARG;
    }
    
    if (xQueueReceive(s_button_queue, event, 0) == pdTRUE) {
        return ESP_OK;
    }
    
    return ESP_ERR_TIMEOUT;
}

esp_err_t button_task_stop(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    if (s_button_task_handle != NULL) {
        vTaskDelete(s_button_task_handle);
        s_button_task_handle = NULL;
        ESP_LOGI(TAG, "Button scan task stopped");
    }
    
    if (s_button_queue != NULL) {
        vQueueDelete(s_button_queue);
        s_button_queue = NULL;
    }
    
    s_initialized = false;
    s_num_buttons = 0;
    
    ESP_LOGI(TAG, "Button task stopped and resources freed");
    
    return ESP_OK;
}
