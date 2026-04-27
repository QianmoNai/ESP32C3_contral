#ifndef ESPNOW_COMM_H
#define ESPNOW_COMM_H

#include "esp_err.h"
#include "esp_now.h"
#include "esp_wifi.h"

/**
 * @brief ESP-NOW通信配置结构体
 * 
 * 该结构体用于配置ESP-NOW通信的基本参数。
 * 使用示例：
 * espnow_comm_config_t config = {
 *     .channel = 6,
 *     .mode = WIFI_MODE_STA
 * };
 */
typedef struct {
    uint8_t channel;         // WiFi信道，范围1-14，与主机保持一致
    wifi_mode_t mode;        // WiFi模式，通常为STA模式
} espnow_comm_config_t;

/**
 * @brief ESP-NOW消息结构体
 */
typedef struct {
    uint8_t mac_addr[ESP_NOW_ETH_ALEN];  // 发送方MAC地址
    uint8_t data[250];                    // 数据内容，最大250字节
    uint8_t len;                          // 数据长度
} espnow_message_t;

typedef enum {
    ESPNOW_SELF_CHECK_IDLE = 0,
    ESPNOW_SELF_CHECK_WAITING,
    ESPNOW_SELF_CHECK_PASS,
    ESPNOW_SELF_CHECK_MODULE1_OFFLINE,
    ESPNOW_SELF_CHECK_MODULE2_OFFLINE,
    ESPNOW_SELF_CHECK_ALL_MODULES_OFFLINE,
    ESPNOW_SELF_CHECK_HOST_OFFLINE,
} espnow_self_check_status_t;

/**
 * @brief 初始化ESP-NOW通信
 * 
 * 该函数初始化ESP-NOW通信模块，配置WiFi并设置ESP-NOW参数。
 * 
 * @param config 指向espnow_comm_config_t结构体的指针，包含通信配置参数
 * @return esp_err_t 返回ESP_OK表示初始化成功，其他值表示失败
 */
esp_err_t espnow_comm_init(const espnow_comm_config_t* config);

/**
 * @brief 发送 ESP-NOW 单播数据包到主机
 * 
 * 通过 ESP-NOW 发送单播数据到配置的主机设备。
 * 
 * @param data 要发送的数据缓冲区指针，不能为 NULL
 * @param len 要发送的数据长度，以字节为单位，最大 250 字节
 * @return esp_err_t 返回 ESP_OK 表示数据已成功发送，其他值表示失败
 */
esp_err_t espnow_comm_send_to_host(const uint8_t* data, uint8_t len);

/**
 * @brief 发送 ESP-NOW 单播数据包到指定 MAC 地址
 * 
 * 通过 ESP-NOW 发送单播数据到任意指定 MAC 地址的设备。
 * 
 * @param mac_addr 目标设备 MAC 地址，不能为 NULL
 * @param data 要发送的数据缓冲区指针，不能为 NULL
 * @param len 要发送的数据长度，以字节为单位，最大 250 字节
 * @return esp_err_t 返回 ESP_OK 表示数据已成功发送，其他值表示失败
 */
esp_err_t espnow_comm_send_unicast(const uint8_t* mac_addr, const uint8_t* data, uint8_t len);

/**
 * @brief 获取接收到的消息
 * 
 * 从接收队列中获取消息。此函数是非阻塞的。
 * 
 * @param msg 指向espnow_message_t结构体的指针，用于存储接收到的消息
 * @return esp_err_t 返回ESP_OK表示成功接收到消息，其他值表示失败
 *         - ESP_ERR_TIMEOUT: 队列为空，没有新消息
 *         - ESP_ERR_INVALID_ARG: 参数无效
 */
esp_err_t espnow_comm_receive(espnow_message_t* msg);

espnow_self_check_status_t espnow_comm_get_last_self_check_status(void);

/**
 * @brief 检查ESP-NOW通信状态
 * 
 * @return bool 返回true表示ESP-NOW通信正常，false表示异常
 */
bool espnow_comm_is_ready(void);

/**
 * @brief 停止ESP-NOW通信
 * 
 * 停止ESP-NOW通信并释放相关资源。
 * 
 * @return esp_err_t 返回ESP_OK表示成功停止，其他值表示停止过程中发生错误
 */
esp_err_t espnow_comm_stop(void);

#endif // ESPNOW_COMM_H
