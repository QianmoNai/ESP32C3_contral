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
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_log.h"
#include "espnow_task.h"
#include "espnow_comm.h"
#include "ble_manager.h"
#include "button_task.h"
#include "oled_display.h"

// 按键配置
#define NUM_BUTTONS 4
#define BUTTON_1_GPIO 1
#define BUTTON_2_GPIO 0
#define BUTTON_3_GPIO 3
#define BUTTON_4_GPIO 2

static const char *TAG = "main";
static const uint8_t SELF_CHECK_COMMAND = 0xA4;

typedef enum {
    MENU_SCREEN_MAIN = 0,
    MENU_SCREEN_QR,
    MENU_SCREEN_INFO,
    MENU_SCREEN_CONTROL,
} menu_screen_t;

typedef enum {
    SELF_CHECK_STATUS_IDLE = 0,
    SELF_CHECK_STATUS_WAITING,
    SELF_CHECK_STATUS_PASS,
    SELF_CHECK_STATUS_MODULE1_OFFLINE,
    SELF_CHECK_STATUS_MODULE2_OFFLINE,
    SELF_CHECK_STATUS_ALL_MODULES_OFFLINE,
    SELF_CHECK_STATUS_HOST_OFFLINE,
} self_check_status_t;

// 按键处理任务句柄
TaskHandle_t button_handler_task_handle = NULL;

static void menu_render_main(void);
static void menu_render_self_check(uint32_t self_check_send_count, self_check_status_t self_check_status);
static void menu_render_info(void);
static void menu_render_control(uint32_t control_send_count, const char *last_command, esp_err_t last_send_ret);
static void menu_render_screen(menu_screen_t screen, uint32_t control_send_count,
                               const char *last_command, esp_err_t last_send_ret,
                               uint32_t self_check_send_count, self_check_status_t self_check_status);
static void menu_send_control_command(const char *command, uint32_t *control_send_count,
                                      char *last_command, size_t last_command_len,
                                      esp_err_t *last_send_ret);
static void menu_enter_self_check_screen(menu_screen_t *current_screen,
                                         uint32_t *self_check_send_count,
                                         self_check_status_t *self_check_status);
static void menu_get_local_mac_lines(char *line1, size_t line1_len,
                                     char *line2, size_t line2_len);
static self_check_status_t menu_get_self_check_status(void);

static void menu_get_local_mac_lines(char *line1, size_t line1_len,
                                     char *line2, size_t line2_len)
{
    uint8_t mac[6] = {0};

    if (line1 == NULL || line2 == NULL || line1_len == 0 || line2_len == 0) {
        return;
    }

    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
        snprintf(line1, line1_len, "MAC READ FAIL");
        line2[0] = '\0';
        return;
    }

    snprintf(line1, line1_len, "MAC %02X:%02X:%02X", mac[0], mac[1], mac[2]);
    snprintf(line2, line2_len, "%02X:%02X:%02X", mac[3], mac[4], mac[5]);
}

static self_check_status_t menu_get_self_check_status(void)
{
    switch (espnow_comm_get_last_self_check_status()) {
        case ESPNOW_SELF_CHECK_WAITING:
            return SELF_CHECK_STATUS_WAITING;
        case ESPNOW_SELF_CHECK_PASS:
            return SELF_CHECK_STATUS_PASS;
        case ESPNOW_SELF_CHECK_MODULE1_OFFLINE:
            return SELF_CHECK_STATUS_MODULE1_OFFLINE;
        case ESPNOW_SELF_CHECK_MODULE2_OFFLINE:
            return SELF_CHECK_STATUS_MODULE2_OFFLINE;
        case ESPNOW_SELF_CHECK_ALL_MODULES_OFFLINE:
            return SELF_CHECK_STATUS_ALL_MODULES_OFFLINE;
        case ESPNOW_SELF_CHECK_HOST_OFFLINE:
            return SELF_CHECK_STATUS_HOST_OFFLINE;
        case ESPNOW_SELF_CHECK_IDLE:
        default:
            return SELF_CHECK_STATUS_IDLE;
    }
}

static void menu_render_main(void)
{
    char mac_line1[16];
    char mac_line2[16];

    if (!oled_display_is_ready()) {
        return;
    }

    menu_get_local_mac_lines(mac_line1, sizeof(mac_line1), mac_line2, sizeof(mac_line2));

    oled_display_clear();
    oled_display_printf(0, "MAIN MENU");
    oled_display_printf(1, "K1 SELF-CHECK");
    oled_display_printf(2, "K2 INFO");
    oled_display_printf(3, "K3 KEY CONTROL");
    oled_display_printf(4, "K4 BACK");
    oled_display_printf(5, "%s", mac_line1);
    oled_display_printf(6, "%s", mac_line2);
    oled_display_printf(7, "%s", ble_manager_get_status_text());
}

static void menu_render_self_check(uint32_t self_check_send_count, self_check_status_t self_check_status)
{
    const char *status_line = "IDLE";

    if (!oled_display_is_ready()) {
        return;
    }

    switch (self_check_status) {
        case SELF_CHECK_STATUS_WAITING:
            status_line = "WAIT HOST...";
            break;
        case SELF_CHECK_STATUS_PASS:
            status_line = "PASS";
            break;
        case SELF_CHECK_STATUS_MODULE1_OFFLINE:
            status_line = "M1 OFFLINE";
            break;
        case SELF_CHECK_STATUS_MODULE2_OFFLINE:
            status_line = "M2 OFFLINE";
            break;
        case SELF_CHECK_STATUS_ALL_MODULES_OFFLINE:
            status_line = "ALL OFFLINE";
            break;
        case SELF_CHECK_STATUS_HOST_OFFLINE:
            status_line = "HOST OFFLINE";
            break;
        case SELF_CHECK_STATUS_IDLE:
        default:
            status_line = "IDLE";
            break;
    }

    oled_display_clear();
    oled_display_printf(0, "SELF-CHECKING");
    oled_display_printf(1, "AUTO SEND:A4");
    oled_display_printf(2, "ENTER -> ESPNOW");
    oled_display_printf(3, "HOST CHECK REQ");
    oled_display_printf(5, "RESULT:%s", status_line);
    oled_display_printf(6, "COUNT:%lu", self_check_send_count);
    oled_display_printf(7, "K4 BACK");
}

static void menu_render_info(void)
{
    char ble_rx[2] = {0};
    uint16_t ble_rx_len;

    if (!oled_display_is_ready()) {
        return;
    }

    ble_rx_len = ble_manager_copy_last_config(ble_rx, sizeof(ble_rx));

    oled_display_clear();
    oled_display_printf(0, "INFO");
    oled_display_printf(1, "BLE:%s", ble_manager_get_status_text());
    oled_display_printf(2, "ESPNOW:%s", espnow_comm_is_ready() ? "READY" : "DOWN");
    oled_display_printf(3, "BLE RX LEN:%u", ble_rx_len);
    if (ble_rx_len > 0) {
        oled_display_printf(4, "HEX:0X%02X", (uint8_t)ble_rx[0]);
    } else {
        oled_display_printf(4, "NO BLE DATA");
    }
    oled_display_printf(7, "K4 BACK");
}

static void menu_render_control(uint32_t control_send_count, const char *last_command, esp_err_t last_send_ret)
{
    if (!oled_display_is_ready()) {
        return;
    }

    oled_display_clear();
    oled_display_printf(0, "KEY CONTROL");
    oled_display_printf(1, "K1 START A1");
    oled_display_printf(2, "K2 STOP A2");
    oled_display_printf(3, "K3 REBOOT A3");
    oled_display_printf(4, "K4 BACK");
    oled_display_printf(5, "LAST:%s", last_command[0] ? last_command : "NONE");
    oled_display_printf(6, "SEND:%s", last_send_ret == ESP_OK ? "OK" : "IDLE/FAIL");
    oled_display_printf(7, "COUNT:%lu", control_send_count);
}

static void menu_render_screen(menu_screen_t screen, uint32_t control_send_count,
                               const char *last_command, esp_err_t last_send_ret,
                               uint32_t self_check_send_count, self_check_status_t self_check_status)
{
    switch (screen) {
        case MENU_SCREEN_QR:
            menu_render_self_check(self_check_send_count, self_check_status);
            break;
        case MENU_SCREEN_INFO:
            menu_render_info();
            break;
        case MENU_SCREEN_CONTROL:
            menu_render_control(control_send_count, last_command, last_send_ret);
            break;
        case MENU_SCREEN_MAIN:
        default:
            menu_render_main();
            break;
    }
}

static void menu_send_control_command(const char *command, uint32_t *control_send_count,
                                      char *last_command, size_t last_command_len,
                                      esp_err_t *last_send_ret)
{
    if (command == NULL || control_send_count == NULL || last_command == NULL ||
        last_command_len == 0 || last_send_ret == NULL) {
        return;
    }

    *last_send_ret = espnow_comm_send_to_host((const uint8_t *)command, strlen(command));
    if (*last_send_ret == ESP_OK) {
        (*control_send_count)++;
    }

    strncpy(last_command, command, last_command_len - 1);
    last_command[last_command_len - 1] = '\0';
    ble_manager_update_button(*control_send_count, -1, *last_send_ret == ESP_OK);
    ESP_LOGI(TAG, "Menu command %s -> ESP-NOW: %s", command, esp_err_to_name(*last_send_ret));
}

static void menu_enter_self_check_screen(menu_screen_t *current_screen,
                                         uint32_t *self_check_send_count,
                                         self_check_status_t *self_check_status)
{
    esp_err_t send_ret;

    if (current_screen == NULL || self_check_send_count == NULL || self_check_status == NULL) {
        return;
    }

    *current_screen = MENU_SCREEN_QR;
    *self_check_status = SELF_CHECK_STATUS_WAITING;
    menu_render_self_check(*self_check_send_count, *self_check_status);

    send_ret = espnow_comm_send_to_host(&SELF_CHECK_COMMAND, 1);
    if (send_ret == ESP_OK) {
        (*self_check_send_count)++;
    }
    *self_check_status = menu_get_self_check_status();
    ESP_LOGI(TAG, "Self-check command %s -> ESP-NOW: %s, result=%d",
             "A4", esp_err_to_name(send_ret), *self_check_status);
}

// 按键处理任务 - 检测按键并控制 OLED 菜单
static void button_handler_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Button handler task started");
    
    uint32_t control_send_count = 0;
    uint32_t self_check_send_count = 0;
    menu_screen_t current_screen = MENU_SCREEN_MAIN;
    char last_command[4] = "";
    esp_err_t last_send_ret = ESP_ERR_INVALID_STATE;
    self_check_status_t self_check_status = SELF_CHECK_STATUS_IDLE;
    uint32_t displayed_ble_config_version = ble_manager_get_config_version();
    
    // 配置按键
    button_task_config_t button_config = {
        .num_buttons = NUM_BUTTONS,
        .buttons = {
            {.gpio_num = BUTTON_1_GPIO, .active_low = true},
            {.gpio_num = BUTTON_2_GPIO, .active_low = true},
            {.gpio_num = BUTTON_3_GPIO, .active_low = true},
            {.gpio_num = BUTTON_4_GPIO, .active_low = true}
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
    printf("║              OLED MENU ACTIVATED                       ║\n");
    printf("║                                                        ║\n");
    printf("║  Button Configuration:                                 ║\n");
    printf("║    Button 1: GPIO%d                                    ║\n", BUTTON_1_GPIO);
    printf("║    Button 2: GPIO%d                                    ║\n", BUTTON_2_GPIO);
    printf("║    Button 3: GPIO%d                                    ║\n", BUTTON_3_GPIO);
    printf("║    Button 4: GPIO%d                                    ║\n", BUTTON_4_GPIO);
    printf("║                                                        ║\n");
    printf("║  Features:                                             ║\n");
    printf("║    1. Debouncing: 50ms                                ║\n");
    printf("║    2. Scan interval: 20ms                             ║\n");
    printf("║    3. Menu controlled ESP-NOW TX                      ║\n");
    printf("║                                                        ║\n");
    printf("╚════════════════════════════════════════════════════════╝\n");
    printf("\n");

    menu_render_screen(current_screen, control_send_count, last_command, last_send_ret,
                       self_check_send_count, self_check_status);
    
    while (1) {
        button_event_t event;
        
        // 获取按键事件（非阻塞）
        if (button_task_get_event(&event) == ESP_OK) {
            // 只处理按下事件
            if (event.pressed) {
                ESP_LOGI(TAG, "Button %d pressed on menu screen %d", event.button_id + 1, current_screen);

                if (event.button_id == 3) {
                    current_screen = MENU_SCREEN_MAIN;
                    menu_render_screen(current_screen, control_send_count, last_command, last_send_ret,
                                       self_check_send_count, self_check_status);
                    continue;
                }

                if (current_screen == MENU_SCREEN_MAIN) {
                    if (event.button_id == 0) {
                        menu_enter_self_check_screen(&current_screen, &self_check_send_count,
                                                     &self_check_status);
                    } else if (event.button_id == 1) {
                        current_screen = MENU_SCREEN_INFO;
                    } else if (event.button_id == 2) {
                        current_screen = MENU_SCREEN_CONTROL;
                    }
                } else if (current_screen == MENU_SCREEN_CONTROL) {
                    if (event.button_id == 0) {
                        menu_send_control_command("A1", &control_send_count, last_command,
                                                  sizeof(last_command), &last_send_ret);
                    } else if (event.button_id == 1) {
                        menu_send_control_command("A2", &control_send_count, last_command,
                                                  sizeof(last_command), &last_send_ret);
                    } else if (event.button_id == 2) {
                        menu_send_control_command("A3", &control_send_count, last_command,
                                                  sizeof(last_command), &last_send_ret);
                    }
                }

                menu_render_screen(current_screen, control_send_count, last_command, last_send_ret,
                                   self_check_send_count, self_check_status);
                if (current_screen == MENU_SCREEN_INFO) {
                    displayed_ble_config_version = ble_manager_get_config_version();
                }
            }
        }

        uint32_t current_ble_config_version = ble_manager_get_config_version();
        if (current_screen == MENU_SCREEN_INFO &&
            current_ble_config_version != displayed_ble_config_version) {
            menu_render_info();
            displayed_ble_config_version = current_ble_config_version;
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
        oled_display_printf(2, "MENU BOOTING");
        oled_display_printf(3, "ESP-NOW INIT...");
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
    
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
