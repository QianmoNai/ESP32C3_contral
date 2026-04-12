/*
 * SPDX-FileCopyrightText: 2010-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_system.h"
#include "esp_log.h"
#include "espnow_task.h"
#include "espnow_comm.h"
#include "ble_manager.h"
#include "button_task.h"
#include "oled_display.h"

// 按键配置
#define NUM_BUTTONS 4
#define BUTTON_GPIO_0 0
#define BUTTON_GPIO_1 1
#define BUTTON_GPIO_2 2
#define BUTTON_GPIO_3 3

static const char *TAG = "main";

// 按键处理任务句柄
TaskHandle_t button_handler_task_handle = NULL;

// 按键处理任务 - 检测按键并通过 ESP-NOW 发送
static void button_handler_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Button handler task started");
    
    uint32_t button_press_count = 0;
    
    // 配置按键
    button_task_config_t button_config = {
        .num_buttons = NUM_BUTTONS,
        .buttons = {
            {.gpio_num = BUTTON_GPIO_0, .active_low = true},
            {.gpio_num = BUTTON_GPIO_1, .active_low = true},
            {.gpio_num = BUTTON_GPIO_2, .active_low = true},
            {.gpio_num = BUTTON_GPIO_3, .active_low = true}
        },
        .scan_interval_ms = 20,      // 20ms 扫描间隔
        .debounce_delay_ms = 50      // 50ms 消抖延时
    };
    
    // 初始化按键任务
    esp_err_t ret = button_task_init(&button_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize button task: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }
    
    // 启动按键任务
    ret = button_task_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start button task: %s", esp_err_to_name(ret));
        button_task_stop();
        vTaskDelete(NULL);
        return;
    }
    
    ESP_LOGI(TAG, "Button task initialized and started");
    printf("╔════════════════════════════════════════════════════════╗\n");
    printf("║           BUTTON MONITORING ACTIVATED                  ║\n");
    printf("║                                                        ║\n");
    printf("║  Button Configuration:                                 ║\n");
    printf("║    Button 0: GPIO%d                                    ║\n", BUTTON_GPIO_0);
    printf("║    Button 1: GPIO%d                                    ║\n", BUTTON_GPIO_1);
    printf("║    Button 2: GPIO%d                                    ║\n", BUTTON_GPIO_2);
    printf("║    Button 3: GPIO%d                                    ║\n", BUTTON_GPIO_3);
    printf("║                                                        ║\n");
    printf("║  Features:                                             ║\n");
    printf("║    1. Debouncing: 50ms                                ║\n");
    printf("║    2. Scan interval: 20ms                             ║\n");
    printf("║    3. Send via ESP-NOW on press                       ║\n");
    printf("║                                                        ║\n");
    printf("╚════════════════════════════════════════════════════════╝\n");
    printf("\n");

    if (oled_display_is_ready()) {
        oled_display_printf(4, "BTN CNT:%lu", button_press_count);
        oled_display_printf(5, "LAST BTN:NONE");
        oled_display_printf(6, "SEND:IDLE");
        oled_display_printf(7, "SYS:MONITOR");
    }
    
    while (1) {
        button_event_t event;
        
        // 获取按键事件（非阻塞）
        if (button_task_get_event(&event) == ESP_OK) {
            // 只处理按下事件
            if (event.pressed) {
                button_press_count++;
                
                // 准备要发送的数据（按键号码）
                uint8_t button_data ;

                switch (event.button_id) {
                    case 0:
                       button_data = 0x02;
                       break;
                    case 1:
                       button_data = 0x01;
                       break;
                    case 2:
                       button_data = 0x04;
                       break;
                    case 3:
                       button_data = 0x03;
                       break;
                    default:
                       button_data = 0x00;
                }
                
                ESP_LOGI(TAG, "Button %d pressed (count: %lu), sending via ESP-NOW...", 
                         event.button_id, button_press_count);
                
                // 通过 ESP-NOW 单播发送按键号码到主机
                esp_err_t send_ret = espnow_comm_send_to_host(&button_data, sizeof(button_data));
                
                if (send_ret == ESP_OK) {
                    ESP_LOGI(TAG, "Button %d data sent successfully", event.button_id);
                    printf("[BUTTON] Button %d pressed -> Sent via ESP-NOW (Total: %lu)\n", 
                           event.button_id, button_press_count);
                } else {
                    ESP_LOGE(TAG, "Failed to send button %d data: %s", 
                             event.button_id, esp_err_to_name(send_ret));
                }

                if (oled_display_is_ready()) {
                    oled_display_printf(4, "BTN CNT:%lu", button_press_count);
                    oled_display_printf(5, "LAST BTN:%d", event.button_id);
                    oled_display_printf(6, "SEND:%s", send_ret == ESP_OK ? "OK" : "FAIL");
                }

                ble_manager_update_button(button_press_count, event.button_id, send_ret == ESP_OK);
            }
        }
        
        // 短暂延时，降低 CPU 占用
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void print_chip_info(void)
{
    /* Print chip information */
    esp_chip_info_t chip_info;
    uint32_t flash_size;
    esp_chip_info(&chip_info);
    printf("This is %s chip with %d CPU core(s), %s%s%s%s, ",
           CONFIG_IDF_TARGET,
           chip_info.cores,
           (chip_info.features & CHIP_FEATURE_WIFI_BGN) ? "WiFi/" : "",
           (chip_info.features & CHIP_FEATURE_BT) ? "BT" : "",
           (chip_info.features & CHIP_FEATURE_BLE) ? "BLE" : "",
           (chip_info.features & CHIP_FEATURE_IEEE802154) ? ", 802.15.4 (Zigbee/Thread)" : "");

    unsigned major_rev = chip_info.revision / 100;
    unsigned minor_rev = chip_info.revision % 100;
    printf("silicon revision v%d.%d, ", major_rev, minor_rev);
    if(esp_flash_get_size(NULL, &flash_size) != ESP_OK) {
        printf("Get flash size failed");
        return;
    }

    printf("%" PRIu32 "MB %s flash\n", flash_size / (uint32_t)(1024 * 1024),
           (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");

    printf("Minimum free heap size: %" PRIu32 " bytes\n", esp_get_minimum_free_heap_size());
}



void app_main(void)
{
    ESP_LOGI(TAG, "ESP32-C3 ESP-NOW 通信演示程序启动");
    
    print_chip_info();

    esp_err_t oled_ret = oled_display_init();
    if (oled_ret == ESP_OK) {
        oled_display_printf(0, "ESP32-C3 READY");
        oled_display_printf(1, "OLED SCL6 SDA7");
        oled_display_printf(2, "BUTTONS 0-3");
        oled_display_printf(3, "ESP-NOW INIT...");
        oled_display_printf(4, "BTN CNT:0");
        oled_display_printf(5, "LAST BTN:NONE");
        oled_display_printf(6, "SEND:IDLE");
        oled_display_printf(7, "SYS:BOOTING");
    } else {
        ESP_LOGE(TAG, "OLED 初始化失败：%s", esp_err_to_name(oled_ret));
    }
    
    esp_err_t ble_ret = ble_manager_init();
    if (ble_ret != ESP_OK) {
        ESP_LOGE(TAG, "BLE 初始化失败：%s", esp_err_to_name(ble_ret));
        if (oled_display_is_ready()) {
            oled_display_printf(7, "BLE INIT ERR");
        }
    }

    // 初始化并启动按键处理任务
    if (xTaskCreate(button_handler_task, "button_handler", 3072, NULL, 4, &button_handler_task_handle) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create button handler task");
    } else {
        ESP_LOGI(TAG, "Button handler task created (priority: 4, stack: 3072)");
    }
    
    // 直接启动 ESP-NOW 任务
    esp_err_t result = espnow_task_start();
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "ESP-NOW 任务启动失败：%s", esp_err_to_name(result));
        if (oled_display_is_ready()) {
            oled_display_printf(3, "ESP-NOW FAIL");
        }
        return;
    }
    
    ESP_LOGI(TAG, "ESP-NOW 任务已启动，程序运行中");

    if (oled_display_is_ready()) {
        oled_display_printf(3, "ESP-NOW READY");
        oled_display_printf(7, "BLE INIT");
    }

    char last_ble_status[16] = {0};
    
    while (1) {
        const char *ble_status = ble_manager_get_status_text();
        if (oled_display_is_ready() && ble_status != NULL &&
            strncmp(last_ble_status, ble_status, sizeof(last_ble_status)) != 0) {
            oled_display_printf(7, "%s", ble_status);
            strncpy(last_ble_status, ble_status, sizeof(last_ble_status) - 1);
            last_ble_status[sizeof(last_ble_status) - 1] = '\0';
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
