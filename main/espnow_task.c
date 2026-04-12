#include "espnow_task.h"
#include "ble_manager.h"
#include "espnow_comm.h"
#include "wifi_config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "espnow_task";

static TaskHandle_t espnow_task_handle = NULL;
static bool espnow_task_running = false;
static uint32_t message_count = 0;

static void espnow_communication_task(void *pvParameters);

static uint8_t master_mac[] = {
    HOST_MAC_ADDR_0, HOST_MAC_ADDR_1, HOST_MAC_ADDR_2,
    HOST_MAC_ADDR_3, HOST_MAC_ADDR_4, HOST_MAC_ADDR_5
};

esp_err_t espnow_task_start(void)
{
    if (espnow_task_handle != NULL) {
        ESP_LOGW(TAG, "ESP-NOW task already running");
        return ESP_OK;
    }

    espnow_task_running = true;
    
    BaseType_t result = xTaskCreate(
        espnow_communication_task,
        "espnow_task",
        4096,  // 堆栈大小
        NULL,
        10,    // 最高优先级，确保最快响应
        &espnow_task_handle
    );

    if (result != pdPASS) {
        ESP_LOGE(TAG, "Failed to create ESP-NOW task");
        espnow_task_running = false;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "ESP-NOW task started");
    return ESP_OK;
}

esp_err_t espnow_task_stop(void)
{
    if (espnow_task_handle == NULL) {
        ESP_LOGW(TAG, "ESP-NOW task not running");
        return ESP_OK;
    }

    espnow_task_running = false;
    
    vTaskDelete(espnow_task_handle);
    espnow_task_handle = NULL;
    
    ESP_LOGI(TAG, "ESP-NOW task stopped");
    return ESP_OK;
}

static void espnow_communication_task(void *pvParameters)
{
    // ESP-NOW 配置。若后续接入路由器，路由器也必须固定在这个信道上。
    espnow_comm_config_t config = {
        .channel = ESPNOW_CHANNEL,
        .mode = WIFI_MODE_STA
    };
    
    ESP_LOGI(TAG, "ESP-NOW Configuration:");
    ESP_LOGI(TAG, "  WiFi Channel: %d", config.channel);
    ESP_LOGI(TAG, "  WiFi Mode: %s", (config.mode == WIFI_MODE_STA) ? "STA" : "AP");

    // 初始化ESP-NOW通信
    esp_err_t ret = espnow_comm_init(&config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize ESP-NOW communication: %s", esp_err_to_name(ret));
        ble_manager_set_espnow_ready(false);
        espnow_task_running = false;
        vTaskDelete(NULL);
    }

    ESP_LOGI(TAG, "ESP-NOW communication initialized successfully");
    ble_manager_set_espnow_ready(true);

    espnow_message_t recv_msg;
    uint32_t last_heartbeat_time = xTaskGetTickCount();
    uint32_t messages_received = 0;

    uint32_t messages_sent = 0;

    while (espnow_task_running) {
        // ESP-NOW通信应该始终就绪
        // 尝试接收消息
        ret = espnow_comm_receive(&recv_msg);
        if (ret == ESP_OK) {
            if (memcmp(recv_msg.mac_addr, master_mac, 6) == 0)
            {messages_received++;}

            // 分析接收到的消息类型
            char msg_type[32] = "UNKNOWN";
            if (recv_msg.len >= 4) {
                if (recv_msg.data[0] == 0xAA && recv_msg.data[1] == 0xBB && 
                    recv_msg.data[2] == 0xCC && recv_msg.data[3] == 0xDD) {
                    strcpy(msg_type, "BROADCAST_TEST");
                } else if (recv_msg.len == 4) {
                    strcpy(msg_type, "4_BYTE_DATA");
                } else if (recv_msg.len == 1) {
                    strcpy(msg_type, "COMMAND");
                } else {
                    snprintf(msg_type, sizeof(msg_type), "DATA_%d_BYTES", recv_msg.len);
                }
            }
            
            if (messages_received % 10 == 0 || messages_received < 10) {
            ESP_LOGI(TAG, "MSG: [%lu] RX from %02X:%02X:%02X:%02X:%02X:%02X - Type: %s, Len: %d", 
                     messages_received,
                     recv_msg.mac_addr[0], recv_msg.mac_addr[1], recv_msg.mac_addr[2], 
                     recv_msg.mac_addr[3], recv_msg.mac_addr[4], recv_msg.mac_addr[5],
                     msg_type, recv_msg.len);
            }
            
            // 回复接收到的消息（一收一发模式）
            //ret = espnow_comm_send_unicast(recv_msg.mac_addr, recv_msg.data, recv_msg.len);
            // if(send_data_flag)
            // {
            //     uint8_t response_data[sizeof(uint32_t)];
            //     memcpy(response_data, &messages_received, sizeof(uint32_t));
            //     ret = espnow_comm_send_unicast(recv_msg.mac_addr, response_data , sizeof(uint32_t));send_data_flag=0;
            //     if (ret == ESP_OK) {
            //         messages_sent++;
            //         if (messages_sent % 50 == 0) {
            //             ESP_LOGI(TAG, "MSG: Echo sent back to sender (Sent: %lu, Received: %lu)", 
            //                     messages_sent, messages_received);
            //         }
            //     } else {
            //         ESP_LOGE(TAG, "MSG: Failed to send response: %s", esp_err_to_name(ret));
            //     }
            // }

        } else if (ret != ESP_ERR_TIMEOUT) {
            ESP_LOGW(TAG, "MSG: Error receiving ESP-NOW message: %s", esp_err_to_name(ret));
        }

        // 心跳检测 - 每10秒输出一次状态
        uint32_t current_time = xTaskGetTickCount();
        if ((current_time - last_heartbeat_time) >= pdMS_TO_TICKS(10000)) {
            float uptime_seconds = (current_time - last_heartbeat_time) * 1000.0 / configTICK_RATE_HZ;
            float recv_rate = messages_received / uptime_seconds;
            float send_rate = messages_sent / uptime_seconds;
            float success_rate = (messages_received > 0) ? 
                                (float)messages_sent / messages_received * 100 : 0;
            
            ESP_LOGI(TAG, "=== ESP-NOW STATISTICS (Uptime: %.1fs) ===", uptime_seconds);
            ESP_LOGI(TAG, "Messages: Received %lu (%.2f msg/s), Sent %lu (%.2f msg/s)", 
                     messages_received, recv_rate, messages_sent, send_rate);
            ESP_LOGI(TAG, "Success Rate: %.1f%%, Total Processed: %lu", 
                     success_rate, message_count);
            
            // 通信质量评估
            if (recv_rate > 10) {
                ESP_LOGI(TAG, "Quality: EXCELLENT (High message rate)");
            } else if (recv_rate > 5) {
                ESP_LOGI(TAG, "Quality: GOOD (Moderate message rate)");
            } else if (recv_rate > 1) {
                ESP_LOGI(TAG, "Quality: FAIR (Low message rate)");
            } else if (messages_received > 0) {
                ESP_LOGI(TAG, "Quality: POOR (Very low message rate)");
            } else {
                ESP_LOGW(TAG, "Quality: NO COMMUNICATION (No messages received)");
            }
            
            last_heartbeat_time = current_time;
        }

        // 增加延迟，防止看门狗超时
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    // 清理资源
    ble_manager_set_espnow_ready(false);
    espnow_comm_stop();
    ESP_LOGI(TAG, "ESP-NOW task completed - Total received: %lu, Total sent: %lu", 
             messages_received, messages_sent);
    vTaskDelete(NULL);
}
