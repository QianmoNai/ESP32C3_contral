#include "espnow_comm.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_event.h"
#include "ble_manager.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <string.h>
#include "wifi_config.h"

static const char *TAG = "espnow_comm";

// 消息队列句柄
static QueueHandle_t espnow_recv_queue = NULL;
static bool espnow_initialized = false;
static portMUX_TYPE host_response_lock = portMUX_INITIALIZER_UNLOCKED;
static espnow_self_check_status_t last_self_check_status = ESPNOW_SELF_CHECK_IDLE;
static uint8_t host_mac[ESP_NOW_ETH_ALEN] = {HOST_MAC_ADDR_0, HOST_MAC_ADDR_1, HOST_MAC_ADDR_2, 
                                              HOST_MAC_ADDR_3, HOST_MAC_ADDR_4, HOST_MAC_ADDR_5};
static bool host_response_pending = false;
static uint8_t host_response_value[4] = {0};

static esp_err_t ensure_wifi_stack_ready(wifi_mode_t requested_mode);
static wifi_mode_t merge_wifi_mode(wifi_mode_t current_mode, wifi_mode_t requested_mode);
static esp_err_t ensure_wifi_started(void);
static esp_err_t configure_channel_for_espnow(uint8_t requested_channel);
static esp_err_t ensure_host_peer_registered(void);
static void clear_host_response_locked(void);
static esp_err_t wait_for_host_response(uint32_t timeout_ms, uint8_t response[4]);
static bool is_self_check_command(const uint8_t *data, uint8_t len);
static bool is_host_self_check_response(const uint8_t *data, int len);
static void set_last_self_check_status(espnow_self_check_status_t status);
static esp_err_t send_to_host_raw(const uint8_t *data, uint8_t len);

#define SELF_CHECK_TIMEOUT_MS 500

// ESP-NOW 发送回调函数
static void espnow_send_cb(const uint8_t *mac_addr, esp_now_send_status_t status)
{
    static uint32_t send_count = 0;
    static uint32_t success_count = 0;
    static uint32_t fail_count = 0;
    
    send_count++;
    
    if (status == ESP_NOW_SEND_SUCCESS) {
        success_count++;
        ESP_LOGI(TAG, "ESPNOW: [%lu] SUCCESS - Sent to %02X:%02X:%02X:%02X:%02X:%02X", 
                 send_count, mac_addr[0], mac_addr[1], mac_addr[2], mac_addr[3], mac_addr[4], mac_addr[5]);
        ESP_LOGI(TAG, "ESPNOW: Stats - Success: %lu/%lu (%.1f%%), Fail: %lu", 
                 success_count, send_count, (float)success_count * 100 / send_count, fail_count);
    } else {
        fail_count++;
        ESP_LOGE(TAG, "ESPNOW: [%lu] FAILED - Send to %02X:%02X:%02X:%02X:%02X:%02X (Status: %d)", 
                 send_count, mac_addr[0], mac_addr[1], mac_addr[2], mac_addr[3], mac_addr[4], mac_addr[5], status);
        ESP_LOGE(TAG, "ESPNOW: Stats - Success: %lu/%lu (%.1f%%), Fail: %lu", 
                 success_count, send_count, (float)success_count * 100 / send_count, fail_count);
    }
}

// ESP-NOW接收回调函数
static void espnow_recv_cb(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len)
{
    static uint32_t recv_count = 0;
    static uint32_t queue_full_count = 0;
    espnow_message_t msg;
    
    recv_count++;
    
    // 复制发送方MAC地址
    memcpy(msg.mac_addr, recv_info->src_addr, ESP_NOW_ETH_ALEN);
    
    // 复制数据
    msg.len = (len > 250) ? 250 : len;
    memcpy(msg.data, data, msg.len);
    
    // 获取信号强度信息
    int8_t rssi = -128; // 默认值
    if (recv_info->rx_ctrl) {
        rssi = recv_info->rx_ctrl->rssi;
    }
    
    // 打印详细的接收信息
    ESP_LOGI(TAG, "ESPNOW: [%lu] RECV - %d bytes from %02X:%02X:%02X:%02X:%02X:%02X (RSSI: %d dBm)", 
             recv_count, len, msg.mac_addr[0], msg.mac_addr[1], msg.mac_addr[2], 
             msg.mac_addr[3], msg.mac_addr[4], msg.mac_addr[5], rssi);

    if (memcmp(msg.mac_addr, host_mac, ESP_NOW_ETH_ALEN) == 0 &&
        is_host_self_check_response(data, len)) {
        portENTER_CRITICAL(&host_response_lock);
        memcpy(host_response_value, data, sizeof(host_response_value));
        host_response_pending = true;
        portEXIT_CRITICAL(&host_response_lock);
        ESP_LOGI(TAG, "ESPNOW: Host self-check response %02X %02X %02X %02X captured",
                 data[0], data[1], data[2], data[3]);
    }
    
    // 打印数据内容（十六进制格式）
    if (len > 0) {
        char hex_str[64] = {0};
        int hex_len = (len > 16) ? 16 : len; // 限制显示长度
        for (int i = 0; i < hex_len; i++) {
            snprintf(hex_str + i * 3, sizeof(hex_str) - i * 3, "%02X ", data[i]);
        }
        ESP_LOGI(TAG, "ESPNOW: Data[%d]: %s%s", len, hex_str, (len > 16) ? "..." : "");
        
        // 如果是ASCII可打印字符，也显示ASCII内容
        bool is_printable = true;
        for (int i = 0; i < len && i < 32; i++) {
            if (data[i] < 32 || data[i] > 126) {
                is_printable = false;
                break;
            }
        }
        if (is_printable) {
            char ascii_str[33] = {0};
            memcpy(ascii_str, data, (len > 32) ? 32 : len);
            ESP_LOGI(TAG, "ESPNOW: ASCII: \"%s\"", ascii_str);
        }
    }
    
    // 将消息添加到队列
    if (xQueueSend(espnow_recv_queue, &msg, pdMS_TO_TICKS(10)) != pdTRUE) {
        queue_full_count++;
        ESP_LOGW(TAG, "ESPNOW: Queue full! Message dropped (Queue full count: %lu)", queue_full_count);
        ESP_LOGW(TAG, "ESPNOW: Queue stats - Received: %lu, Dropped: %lu (%.1f%% drop rate)", 
                 recv_count, queue_full_count, (float)queue_full_count * 100 / recv_count);
    } else {
        ESP_LOGD(TAG, "ESPNOW: Message queued successfully (Queue items: %d)", 
                 uxQueueMessagesWaiting(espnow_recv_queue));
    }
}

static void clear_host_response_locked(void)
{
    host_response_pending = false;
    memset(host_response_value, 0, sizeof(host_response_value));
}

static esp_err_t wait_for_host_response(uint32_t timeout_ms, uint8_t response[4])
{
    TickType_t start_tick;
    TickType_t timeout_ticks;

    if (!espnow_initialized || response == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    start_tick = xTaskGetTickCount();
    timeout_ticks = pdMS_TO_TICKS(timeout_ms);

    while ((xTaskGetTickCount() - start_tick) < timeout_ticks) {
        bool pending = false;
        uint8_t value[4] = {0};

        portENTER_CRITICAL(&host_response_lock);
        pending = host_response_pending;
        memcpy(value, host_response_value, sizeof(value));
        if (pending) {
            clear_host_response_locked();
        }
        portEXIT_CRITICAL(&host_response_lock);

        if (pending) {
            memcpy(response, value, 4);
            return ESP_OK;
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }

    return ESP_ERR_TIMEOUT;
}

static bool is_self_check_command(const uint8_t *data, uint8_t len)
{
    return data != NULL && len == 1 && data[0] == 0xA4;
}

static bool is_host_self_check_response(const uint8_t *data, int len)
{
    if (data == NULL || len != 4) {
        return false;
    }

    return (data[0] == 0x00 || data[0] == 0x01) &&
           (data[1] == 0x00 || data[1] == 0x01) &&
           (data[2] == 0x00 || data[2] == 0x01) &&
           (data[3] == 0x00 || data[3] == 0x01);
}

static void set_last_self_check_status(espnow_self_check_status_t status)
{
    portENTER_CRITICAL(&host_response_lock);
    last_self_check_status = status;
    portEXIT_CRITICAL(&host_response_lock);
}

static wifi_mode_t merge_wifi_mode(wifi_mode_t current_mode, wifi_mode_t requested_mode)
{
    if (current_mode == WIFI_MODE_NULL) {
        return requested_mode;
    }

    if (current_mode == requested_mode || current_mode == WIFI_MODE_APSTA) {
        return current_mode;
    }

    if ((current_mode == WIFI_MODE_AP && requested_mode == WIFI_MODE_STA) ||
        (current_mode == WIFI_MODE_STA && requested_mode == WIFI_MODE_AP)) {
        return WIFI_MODE_APSTA;
    }

    return requested_mode;
}

static esp_err_t ensure_wifi_started(void)
{
    esp_err_t ret = esp_wifi_start();
    if (ret == ESP_OK) {
        return ESP_OK;
    }

    uint8_t primary = 0;
    wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
    esp_err_t channel_ret = esp_wifi_get_channel(&primary, &second);
    if (channel_ret == ESP_OK) {
        return ESP_OK;
    }

    return ret;
}

static esp_err_t ensure_wifi_stack_ready(wifi_mode_t requested_mode)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition error, erasing...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK) {
        return ret;
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        return ret;
    }

    wifi_mode_t current_mode = WIFI_MODE_NULL;
    ret = esp_wifi_get_mode(&current_mode);
    if (ret == ESP_ERR_WIFI_NOT_INIT) {
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        ret = esp_wifi_init(&cfg);
        if (ret != ESP_OK && ret != ESP_ERR_WIFI_INIT_STATE) {
            return ret;
        }
        current_mode = WIFI_MODE_NULL;
    } else if (ret != ESP_OK) {
        return ret;
    }

    wifi_mode_t target_mode = merge_wifi_mode(current_mode, requested_mode);
    ret = esp_wifi_set_mode(target_mode);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = ensure_wifi_started();
    if (ret != ESP_OK) {
        return ret;
    }

    return ESP_OK;
}

static esp_err_t configure_channel_for_espnow(uint8_t requested_channel)
{
    wifi_ap_record_t ap_info = {0};
    esp_err_t ret = esp_wifi_sta_get_ap_info(&ap_info);
    if (ret == ESP_OK) {
        if (ap_info.primary != requested_channel) {
            ESP_LOGW(TAG,
                     "STA connected on channel %d, requested ESP-NOW channel %d ignored",
                     ap_info.primary, requested_channel);
        } else {
            ESP_LOGI(TAG, "STA connected on channel %d, ESP-NOW will share this channel",
                     ap_info.primary);
        }
        return ESP_OK;
    }

    ret = esp_wifi_set_channel(requested_channel, WIFI_SECOND_CHAN_NONE);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "WiFi initialized in standalone mode on channel %d", requested_channel);
    }

    return ret;
}

static esp_err_t ensure_host_peer_registered(void)
{
    esp_now_peer_info_t peer_info = {0};
    esp_err_t ret = esp_now_get_peer(host_mac, &peer_info);

    if (ret == ESP_ERR_ESPNOW_NOT_FOUND) {
        memcpy(peer_info.peer_addr, host_mac, ESP_NOW_ETH_ALEN);
        peer_info.channel = 0;
        peer_info.ifidx = ESP_IF_WIFI_STA;
        peer_info.encrypt = false;
        return esp_now_add_peer(&peer_info);
    }

    if (ret != ESP_OK) {
        return ret;
    }

    peer_info.channel = 0;
    peer_info.ifidx = ESP_IF_WIFI_STA;
    peer_info.encrypt = false;
    return esp_now_mod_peer(&peer_info);
}

esp_err_t espnow_comm_init(const espnow_comm_config_t* config)
{
    if (!config) {
        ESP_LOGE(TAG, "Invalid configuration");
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = ensure_wifi_stack_ready(config->mode);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to prepare WiFi stack: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = configure_channel_for_espnow(config->channel);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set WiFi channel: %s", esp_err_to_name(ret));
        return ret;
    }

    // 初始化ESP-NOW
    ret = esp_now_init();
    if (ret != ESP_OK && ret != ESP_ERR_ESPNOW_EXIST) {
        ESP_LOGE(TAG, "Failed to initialize ESP-NOW: %s", esp_err_to_name(ret));
        return ret;
    }

    // 注册发送回调函数
    ret = esp_now_register_send_cb(espnow_send_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register send callback: %s", esp_err_to_name(ret));
        esp_now_deinit();
        return ret;
    }

    // 注册接收回调函数
    ret = esp_now_register_recv_cb(espnow_recv_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register receive callback: %s", esp_err_to_name(ret));
        esp_now_deinit();
        return ret;
    }

    ret = ensure_host_peer_registered();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add host peer: %s", esp_err_to_name(ret));
        esp_now_deinit();
        return ret;
    }

    // 创建接收消息队列
    espnow_recv_queue = xQueueCreate(10, sizeof(espnow_message_t));
    if (espnow_recv_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create receive queue");
        esp_now_deinit();
        return ESP_ERR_NO_MEM;
    }

    espnow_initialized = true;
    ESP_LOGI(TAG, "ESP-NOW communication initialized successfully");
    ESP_LOGI(TAG, "Requested WiFi Channel: %d, Mode: %s", config->channel, 
             (config->mode == WIFI_MODE_STA) ? "STA" : "AP");
    
    return ESP_OK;
}

esp_err_t espnow_comm_send_unicast(const uint8_t* mac_addr, const uint8_t* data, uint8_t len)
{
    static uint32_t unicast_count = 0;
    
    if (!mac_addr || !data || len == 0 || !espnow_initialized) {
        return ESP_ERR_INVALID_ARG;
    }

    if (len > 250) {
        ESP_LOGE(TAG, "Data length exceeds ESP-NOW limit (250 bytes)");
        return ESP_ERR_INVALID_ARG;
    }

    unicast_count++;
    
    // 打印发送前的详细信息
    ESP_LOGI(TAG, "ESPNOW: [%lu] UNICAST TX - %d bytes to %02X:%02X:%02X:%02X:%02X:%02X", 
             unicast_count, len, mac_addr[0], mac_addr[1], mac_addr[2], 
             mac_addr[3], mac_addr[4], mac_addr[5]);
    
    // 打印数据内容（十六进制格式）
    if (len > 0) {
        char hex_str[64] = {0};
        int hex_len = (len > 16) ? 16 : len;
        for (int i = 0; i < hex_len; i++) {
            snprintf(hex_str + i * 3, sizeof(hex_str) - i * 3, "%02X ", data[i]);
        }
        ESP_LOGI(TAG, "ESPNOW: TX Data[%d]: %s%s", len, hex_str, (len > 16) ? "..." : "");
    }

    // 检查并添加/修改对等设备
    esp_now_peer_info_t peer_info = {0};
    esp_err_t peer_ret = esp_now_get_peer(mac_addr, &peer_info);
    
    if (peer_ret == ESP_ERR_ESPNOW_NOT_FOUND) {
        // 对等设备不存在，添加新的
        memset(&peer_info, 0, sizeof(peer_info));
        memcpy(peer_info.peer_addr, mac_addr, ESP_NOW_ETH_ALEN);
        peer_info.channel = 0;  // 使用当前信道
        peer_info.ifidx = ESP_IF_WIFI_STA;
        peer_info.encrypt = false;
        
        esp_err_t ret = esp_now_add_peer(&peer_info);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "ESPNOW: Failed to add peer: %s", esp_err_to_name(ret));
            return ret;
        }
        ESP_LOGD(TAG, "ESPNOW: New peer added");
    } else {
        // 对等设备已存在，使用mod_peer更新（避免警告）
        peer_info.channel = 0;
        peer_info.ifidx = ESP_IF_WIFI_STA;
        peer_info.encrypt = false;
        
        esp_err_t ret = esp_now_mod_peer(&peer_info);
        if (ret != ESP_OK) {
            ESP_LOGD(TAG, "ESPNOW: Failed to mod peer: %s", esp_err_to_name(ret));
        }
    }

    esp_err_t ret = esp_now_send(mac_addr, data, len);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ESPNOW: Unicast send failed: %s", esp_err_to_name(ret));
    } else {
        ESP_LOGD(TAG, "ESPNOW: Unicast sent successfully");
    }
    
    return ret;
}

static esp_err_t send_to_host_raw(const uint8_t* data, uint8_t len)
{
    static uint32_t send_count = 0;
    
    if (!data || len == 0 || !espnow_initialized) {
        return ESP_ERR_INVALID_ARG;
    }

    if (len > 250) {
        ESP_LOGE(TAG, "Data length exceeds ESP-NOW limit (250 bytes)");
        return ESP_ERR_INVALID_ARG;
    }

    send_count++;
    
    // 打印发送前的详细信息
    ESP_LOGI(TAG, "ESPNOW: [%lu] UNICAST TX - %d bytes to %02X:%02X:%02X:%02X:%02X:%02X", 
             send_count, len, host_mac[0], host_mac[1], host_mac[2], 
             host_mac[3], host_mac[4], host_mac[5]);
    
    // 打印数据内容（十六进制格式）
    if (len > 0) {
        char hex_str[64] = {0};
        int hex_len = (len > 16) ? 16 : len;
        for (int i = 0; i < hex_len; i++) {
            snprintf(hex_str + i * 3, sizeof(hex_str) - i * 3, "%02X ", data[i]);
        }
        ESP_LOGI(TAG, "ESPNOW: TX Data[%d]: %s%s", len, hex_str, (len > 16) ? "..." : "");
    }

    esp_err_t peer_ret = ensure_host_peer_registered();
    if (peer_ret != ESP_OK) {
        ESP_LOGE(TAG, "ESPNOW: Host peer update failed: %s", esp_err_to_name(peer_ret));
        return peer_ret;
    }

    esp_err_t ret = esp_now_send(host_mac, data, len);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ESPNOW: Send to host failed: %s", esp_err_to_name(ret));
    } else {
        ESP_LOGD(TAG, "ESPNOW: Sent to host successfully");
    }
    
    return ret;
}

esp_err_t espnow_comm_send_to_host(const uint8_t* data, uint8_t len)
{
    esp_err_t ret;

    if (!is_self_check_command(data, len)) {
        return send_to_host_raw(data, len);
    }

    set_last_self_check_status(ESPNOW_SELF_CHECK_WAITING);

    portENTER_CRITICAL(&host_response_lock);
    clear_host_response_locked();
    portEXIT_CRITICAL(&host_response_lock);

    ret = send_to_host_raw(data, len);

    if (ret != ESP_OK) {
        set_last_self_check_status(ESPNOW_SELF_CHECK_HOST_OFFLINE);
        ble_manager_notify_status_message("主机离线");
        return ret;
    }

    uint8_t response[4] = {0};
    if (wait_for_host_response(SELF_CHECK_TIMEOUT_MS, response) == ESP_OK) {
        if (response[0] == 0x01 && response[1] == 0x01) {
            set_last_self_check_status(ESPNOW_SELF_CHECK_PASS);
            ble_manager_notify_status_message("自检通过");
        } else if (response[0] == 0x00 && response[1] == 0x01) {
            set_last_self_check_status(ESPNOW_SELF_CHECK_MODULE1_OFFLINE);
            ble_manager_notify_status_message("模块一离线");
        } else if (response[0] == 0x01 && response[1] == 0x00) {
            set_last_self_check_status(ESPNOW_SELF_CHECK_MODULE2_OFFLINE);
            ble_manager_notify_status_message("模块二离线");
        } else if (response[0] == 0x00 && response[1] == 0x00) {
            set_last_self_check_status(ESPNOW_SELF_CHECK_ALL_MODULES_OFFLINE);
            ble_manager_notify_status_message("模块全离线");
        } else {
            set_last_self_check_status(ESPNOW_SELF_CHECK_ALL_MODULES_OFFLINE);
            ble_manager_notify_status_message("自检未通过");
        }
        ESP_LOGI(TAG, "ESPNOW: Self-check bitmap slave1=%u slave2=%u slave3=%u slave4=%u",
                 response[0], response[1], response[2], response[3]);
        return ret;
    }

    set_last_self_check_status(ESPNOW_SELF_CHECK_HOST_OFFLINE);
    ble_manager_notify_status_message("主机离线");
    return ret;
}

esp_err_t espnow_comm_receive(espnow_message_t* msg)
{
    if (!msg || !espnow_initialized) {
        return ESP_ERR_INVALID_ARG;
    }

    if (xQueueReceive(espnow_recv_queue, msg, 0) == pdTRUE) {
        return ESP_OK;
    }
    
    return ESP_ERR_TIMEOUT;
}

espnow_self_check_status_t espnow_comm_get_last_self_check_status(void)
{
    espnow_self_check_status_t status;

    portENTER_CRITICAL(&host_response_lock);
    status = last_self_check_status;
    portEXIT_CRITICAL(&host_response_lock);

    return status;
}

bool espnow_comm_is_ready(void)
{
    return espnow_initialized;
}

esp_err_t espnow_comm_stop(void)
{
    if (espnow_initialized) {
        esp_now_deinit();
        
        if (espnow_recv_queue) {
            vQueueDelete(espnow_recv_queue);
            espnow_recv_queue = NULL;
        }
        
        espnow_initialized = false;
        ESP_LOGI(TAG, "ESP-NOW communication stopped");
    }
    
    return ESP_OK;
}
