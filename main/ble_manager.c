#include "ble_manager.h"

#include <stdio.h>
#include <string.h>

#include "espnow_comm.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_mbuf.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "store/config/ble_store_config.h"

static const char *TAG = "ble_manager";

#define BLE_DEVICE_NAME "ESP-C3-ESPNOW"
#define BLE_STATUS_TEXT_LEN 16
#define BLE_STATUS_PAYLOAD_LEN 160
#define BLE_CONFIG_LEN (ESP_NOW_MAX_DATA_LEN + 1)
#define BLE_CONFIG_STATUS_TEXT_LEN 32
#define BLE_DEVICE_APPEARANCE_TAG 0x0200

extern void ble_store_config_init(void);

static const ble_uuid128_t ble_service_uuid =
    BLE_UUID128_INIT(0x24, 0xee, 0x6b, 0x7a, 0x81, 0x10, 0x45, 0x8a,
                     0xb0, 0x65, 0x72, 0x4a, 0x50, 0x10, 0x00, 0x01);
static const ble_uuid128_t ble_status_uuid =
    BLE_UUID128_INIT(0x24, 0xee, 0x6b, 0x7a, 0x81, 0x10, 0x45, 0x8a,
                     0xb0, 0x65, 0x72, 0x4a, 0x50, 0x10, 0x00, 0x02);
static const ble_uuid128_t ble_config_uuid =
    BLE_UUID128_INIT(0x24, 0xee, 0x6b, 0x7a, 0x81, 0x10, 0x45, 0x8a,
                     0xb0, 0x65, 0x72, 0x4a, 0x50, 0x10, 0x00, 0x03);

static portMUX_TYPE ble_lock = portMUX_INITIALIZER_UNLOCKED;

static bool ble_initialized = false;
static bool ble_synced = false;
static bool ble_connected = false;
static bool ble_notify_enabled = false;
static bool ble_espnow_ready = false;
static uint16_t ble_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint8_t ble_addr_type = 0;
static uint16_t ble_status_val_handle = 0;
static uint16_t ble_config_val_handle = 0;
static uint32_t ble_button_count = 0;
static int ble_last_button = -1;
static bool ble_last_send_ok = false;
static char ble_status_text[BLE_STATUS_TEXT_LEN] = "BLE INIT";
static char ble_notify_text[BLE_STATUS_PAYLOAD_LEN] = "BLE INIT";
static char ble_status_payload[BLE_STATUS_PAYLOAD_LEN] = "ble=init;espnow=down";
static char ble_last_config[BLE_CONFIG_LEN] = "";
static uint16_t ble_last_config_len = 0;
static uint32_t ble_config_version = 0;

static void ble_manager_host_task(void *param);
static void ble_manager_on_reset(int reason);
static void ble_manager_on_sync(void);
static int ble_manager_gap_event(struct ble_gap_event *event, void *arg);
static int ble_manager_status_access(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt *ctxt, void *arg);
static int ble_manager_config_access(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt *ctxt, void *arg);
static void ble_manager_start_advertising(void);
static void ble_manager_compose_status_locked(void);
static void ble_manager_refresh_status(bool notify);
static void ble_manager_set_status_text_locked(const char *text);
static void ble_manager_set_notify_text_locked(const char *text);
static void ble_manager_notify_payload(const char *payload);
static bool ble_manager_is_self_check_command(const char *data, uint16_t len);

static const struct ble_gatt_svc_def ble_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &ble_service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &ble_status_uuid.u,
                .access_cb = ble_manager_status_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &ble_status_val_handle,
            },
            {
                .uuid = &ble_config_uuid.u,
                .access_cb = ble_manager_config_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
                .val_handle = &ble_config_val_handle,
            },
            {0},
        },
    },
    {0},
};

static void ble_manager_set_status_text_locked(const char *text)
{
    if (text == NULL) {
        return;
    }

    strncpy(ble_status_text, text, sizeof(ble_status_text) - 1);
    ble_status_text[sizeof(ble_status_text) - 1] = '\0';
}

static void ble_manager_set_notify_text_locked(const char *text)
{
    if (text == NULL) {
        return;
    }

    strncpy(ble_notify_text, text, sizeof(ble_notify_text) - 1);
    ble_notify_text[sizeof(ble_notify_text) - 1] = '\0';
}

static bool ble_manager_is_self_check_command(const char *data, uint16_t len)
{
    uint16_t start = 0;
    uint16_t end = len;

    if (data == NULL || len == 0) {
        return false;
    }

    while (start < end &&
           (data[start] == ' ' || data[start] == '\r' ||
            data[start] == '\n' || data[start] == '\t')) {
        start++;
    }

    while (end > start &&
           (data[end - 1] == ' ' || data[end - 1] == '\r' ||
            data[end - 1] == '\n' || data[end - 1] == '\t' || data[end - 1] == '\0')) {
        end--;
    }

    return (end - start) == 1 && (uint8_t)data[start] == 0xA4;
}

static void ble_manager_compose_status_locked(void)
{
    const char *ble_state;
    char last_button_str[12];
    int config_status_len = 1;
    const char *config_status_text = "-";

    if (!ble_synced) {
        ble_state = "init";
    } else if (ble_connected) {
        ble_state = ble_notify_enabled ? "notify" : "conn";
    } else {
        ble_state = "adv";
    }

    if (ble_last_button >= 0) {
        snprintf(last_button_str, sizeof(last_button_str), "%d", ble_last_button);
    } else {
        snprintf(last_button_str, sizeof(last_button_str), "none");
    }

    if (ble_last_config_len > 0) {
        config_status_text = ble_last_config;
        config_status_len = ble_last_config_len > BLE_CONFIG_STATUS_TEXT_LEN ?
            BLE_CONFIG_STATUS_TEXT_LEN : ble_last_config_len;
    }

    snprintf(ble_status_payload, sizeof(ble_status_payload),
             "ble=%s;espnow=%s;btn=%lu;last=%s;tx=%s;cfg=%.*s%s",
             ble_state,
             ble_espnow_ready ? "ready" : "down",
             ble_button_count,
             last_button_str,
             ble_last_send_ok ? "ok" : "fail",
             config_status_len,
             config_status_text,
             ble_last_config_len > BLE_CONFIG_STATUS_TEXT_LEN ? "..." : "");
}

static void ble_manager_refresh_status(bool notify)
{
    char notify_copy[BLE_STATUS_PAYLOAD_LEN];

    portENTER_CRITICAL(&ble_lock);
    ble_manager_compose_status_locked();
    strncpy(notify_copy, ble_notify_text, sizeof(notify_copy) - 1);
    notify_copy[sizeof(notify_copy) - 1] = '\0';
    portEXIT_CRITICAL(&ble_lock);

    if (!notify) {
        return;
    }

    ble_manager_notify_payload(notify_copy);
}

static void ble_manager_notify_payload(const char *payload)
{
    bool should_notify = false;
    uint16_t conn_handle = BLE_HS_CONN_HANDLE_NONE;

    if (payload == NULL || payload[0] == '\0') {
        return;
    }

    portENTER_CRITICAL(&ble_lock);
    should_notify = ble_connected && ble_notify_enabled;
    conn_handle = ble_conn_handle;
    portEXIT_CRITICAL(&ble_lock);

    if (!should_notify) {
        return;
    }

    struct os_mbuf *om = ble_hs_mbuf_from_flat(payload, strlen(payload));
    if (om == NULL) {
        ESP_LOGW(TAG, "Failed to allocate notify buffer");
        return;
    }

    int rc = ble_gatts_notify_custom(conn_handle, ble_status_val_handle, om);
    if (rc != 0) {
        ESP_LOGW(TAG, "Failed to notify BLE status: %d", rc);
    }
}

static int ble_manager_status_access(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    char payload_copy[BLE_STATUS_PAYLOAD_LEN];

    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR || attr_handle != ble_status_val_handle) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    portENTER_CRITICAL(&ble_lock);
    ble_manager_compose_status_locked();
    strncpy(payload_copy, ble_status_payload, sizeof(payload_copy) - 1);
    payload_copy[sizeof(payload_copy) - 1] = '\0';
    portEXIT_CRITICAL(&ble_lock);

    int rc = os_mbuf_append(ctxt->om, payload_copy, strlen(payload_copy));
    return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int ble_manager_config_access(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (attr_handle != ble_config_val_handle) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        char config_copy[BLE_CONFIG_LEN];
        uint16_t config_len = 0;

        portENTER_CRITICAL(&ble_lock);
        config_len = ble_last_config_len;
        memcpy(config_copy, ble_last_config, config_len);
        portEXIT_CRITICAL(&ble_lock);

        int rc = os_mbuf_append(ctxt->om, config_copy, config_len);
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        char config_copy[BLE_CONFIG_LEN];
        const uint8_t *send_data = NULL;
        uint16_t send_len = 0;
        bool is_self_check = false;
        uint16_t out_len = 0;
        int rc = ble_hs_mbuf_to_flat(ctxt->om, config_copy, sizeof(config_copy) - 1, &out_len);
        if (rc != 0) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }

        config_copy[out_len] = '\0';
        is_self_check = ble_manager_is_self_check_command(config_copy, out_len);
        if (is_self_check) {
            static const uint8_t self_check_command = 0xA4;
            send_data = &self_check_command;
            send_len = 1;
        } else {
            send_data = (const uint8_t *)config_copy;
            send_len = out_len;
        }

        esp_err_t send_ret = ESP_ERR_INVALID_SIZE;
        if (send_len > 0) {
            send_ret = espnow_comm_send_to_host(send_data, (uint8_t)send_len);
        }

        portENTER_CRITICAL(&ble_lock);
        memcpy(ble_last_config, config_copy, out_len);
        ble_last_config[out_len] = '\0';
        ble_last_config_len = out_len;
        ble_config_version++;
        ble_last_send_ok = (send_ret == ESP_OK);
        if (!is_self_check) {
            ble_manager_set_notify_text_locked(send_ret == ESP_OK ? "发送成功" : "发送失败");
        }
        portEXIT_CRITICAL(&ble_lock);

        ESP_LOGI(TAG, "BLE write %u bytes -> ESP-NOW host: %s", out_len, esp_err_to_name(send_ret));
        if (!is_self_check) {
            ble_manager_refresh_status(true);
        }
        return 0;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static void ble_manager_start_advertising(void)
{
    struct ble_hs_adv_fields adv_fields = {0};
    struct ble_hs_adv_fields rsp_fields = {0};
    struct ble_gap_adv_params adv_params = {0};
    const char *device_name = ble_svc_gap_device_name();

    adv_fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    adv_fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
    adv_fields.tx_pwr_lvl_is_present = 1;
    adv_fields.name = (uint8_t *)device_name;
    adv_fields.name_len = strlen(device_name);
    adv_fields.name_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&adv_fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to set advertising data: %d", rc);
        return;
    }

    rsp_fields.uuids128 = (ble_uuid128_t *)&ble_service_uuid;
    rsp_fields.num_uuids128 = 1;
    rsp_fields.uuids128_is_complete = 1;

    rc = ble_gap_adv_rsp_set_fields(&rsp_fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to set scan response data: %d", rc);
        return;
    }

    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(ble_addr_type, NULL, BLE_HS_FOREVER, &adv_params,
                           ble_manager_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to start advertising: %d", rc);
        return;
    }

    portENTER_CRITICAL(&ble_lock);
    ble_manager_set_status_text_locked("BLE ADV");
    portEXIT_CRITICAL(&ble_lock);
    ble_manager_refresh_status(false);
    ESP_LOGI(TAG, "BLE advertising started");
}

static void ble_manager_on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE reset, reason=%d", reason);
}

static void ble_manager_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to ensure BLE address: %d", rc);
        return;
    }

    rc = ble_hs_id_infer_auto(0, &ble_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to infer BLE address type: %d", rc);
        return;
    }

    portENTER_CRITICAL(&ble_lock);
    ble_synced = true;
    portEXIT_CRITICAL(&ble_lock);

    ble_manager_start_advertising();
}

static int ble_manager_gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                portENTER_CRITICAL(&ble_lock);
                ble_connected = true;
                ble_conn_handle = event->connect.conn_handle;
                ble_notify_enabled = false;
                ble_manager_set_status_text_locked("BLE CONN");
                portEXIT_CRITICAL(&ble_lock);
                ESP_LOGI(TAG, "BLE connected, handle=%d", event->connect.conn_handle);
                ble_manager_refresh_status(false);
            } else {
                ESP_LOGW(TAG, "BLE connect failed, status=%d", event->connect.status);
                ble_manager_start_advertising();
            }
            return 0;

        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "BLE disconnected, reason=%d", event->disconnect.reason);
            portENTER_CRITICAL(&ble_lock);
            ble_connected = false;
            ble_notify_enabled = false;
            ble_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            ble_manager_set_status_text_locked("BLE ADV");
            portEXIT_CRITICAL(&ble_lock);
            ble_manager_refresh_status(false);
            ble_manager_start_advertising();
            return 0;

        case BLE_GAP_EVENT_SUBSCRIBE:
            if (event->subscribe.attr_handle == ble_status_val_handle) {
                portENTER_CRITICAL(&ble_lock);
                ble_notify_enabled = event->subscribe.cur_notify != 0;
                if (ble_connected) {
                    ble_manager_set_status_text_locked(ble_notify_enabled ? "BLE NTFY" : "BLE CONN");
                }
                portEXIT_CRITICAL(&ble_lock);
                ESP_LOGI(TAG, "BLE status notify %s",
                         event->subscribe.cur_notify ? "enabled" : "disabled");
                ble_manager_refresh_status(false);
            }
            return 0;

        default:
            return 0;
    }
}

static void ble_manager_host_task(void *param)
{
    ESP_LOGI(TAG, "NimBLE host task started");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_manager_init(void)
{
    if (ble_initialized) {
        return ESP_OK;
    }

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK) {
        return ret;
    }

    ret = nimble_port_init();
    if (ret != ESP_OK) {
        portENTER_CRITICAL(&ble_lock);
        ble_manager_set_status_text_locked("BLE INIT ERR");
        portEXIT_CRITICAL(&ble_lock);
        return ret;
    }

    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_svc_gap_device_name_set(BLE_DEVICE_NAME);
    if (rc != 0) {
        return ESP_FAIL;
    }

    rc = ble_svc_gap_device_appearance_set(BLE_DEVICE_APPEARANCE_TAG);
    if (rc != 0) {
        return ESP_FAIL;
    }

    rc = ble_gatts_count_cfg(ble_gatt_svcs);
    if (rc != 0) {
        return ESP_FAIL;
    }

    rc = ble_gatts_add_svcs(ble_gatt_svcs);
    if (rc != 0) {
        return ESP_FAIL;
    }

    ble_hs_cfg.reset_cb = ble_manager_on_reset;
    ble_hs_cfg.sync_cb = ble_manager_on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();

    portENTER_CRITICAL(&ble_lock);
    ble_initialized = true;
    ble_manager_set_status_text_locked("BLE INIT");
    ble_manager_set_notify_text_locked("BLE INIT");
    portEXIT_CRITICAL(&ble_lock);
    ble_manager_refresh_status(false);

    nimble_port_freertos_init(ble_manager_host_task);
    ESP_LOGI(TAG, "BLE manager initialized");
    return ESP_OK;
}

bool ble_manager_is_ready(void)
{
    return ble_initialized;
}

const char *ble_manager_get_status_text(void)
{
    return ble_status_text;
}

uint16_t ble_manager_copy_last_config(char *buffer, size_t buffer_len)
{
    uint16_t config_len;
    size_t copy_len = 0;

    portENTER_CRITICAL(&ble_lock);
    config_len = ble_last_config_len;
    if (buffer != NULL && buffer_len > 0) {
        copy_len = config_len < (buffer_len - 1) ? config_len : (buffer_len - 1);
        memcpy(buffer, ble_last_config, copy_len);
    }
    portEXIT_CRITICAL(&ble_lock);

    if (buffer != NULL && buffer_len > 0) {
        buffer[copy_len] = '\0';
    }

    return config_len;
}

uint32_t ble_manager_get_config_version(void)
{
    uint32_t config_version;

    portENTER_CRITICAL(&ble_lock);
    config_version = ble_config_version;
    portEXIT_CRITICAL(&ble_lock);

    return config_version;
}

void ble_manager_set_espnow_ready(bool ready)
{
    portENTER_CRITICAL(&ble_lock);
    ble_espnow_ready = ready;
    ble_manager_set_notify_text_locked(ready ? "ESP-NOW就绪" : "ESP-NOW离线");
    portEXIT_CRITICAL(&ble_lock);
    ble_manager_refresh_status(true);
}

void ble_manager_update_button(uint32_t count, int last_button, bool send_ok)
{
    portENTER_CRITICAL(&ble_lock);
    ble_button_count = count;
    ble_last_button = last_button;
    ble_last_send_ok = send_ok;
    ble_manager_set_notify_text_locked(send_ok ? "发送成功" : "发送失败");
    portEXIT_CRITICAL(&ble_lock);
    ble_manager_refresh_status(true);
}

void ble_manager_notify_status_message(const char *message)
{
    portENTER_CRITICAL(&ble_lock);
    ble_manager_set_notify_text_locked(message);
    portEXIT_CRITICAL(&ble_lock);
    ble_manager_notify_payload(message);
}
