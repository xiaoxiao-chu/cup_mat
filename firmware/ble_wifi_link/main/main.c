#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "wifi_provision.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "coaster_ble";
static const char *DEVICE_NAME = "SmartCoaster-CAM";
static const ble_uuid16_t SERVICE_UUID = BLE_UUID16_INIT(0xfff0);
static const ble_uuid16_t CONTROL_UUID = BLE_UUID16_INIT(0xfff1);
static const ble_uuid16_t DATA_UUID = BLE_UUID16_INIT(0xfff2);
static const ble_uuid16_t NOTIFY_UUID = BLE_UUID16_INIT(0xfff3);
static uint16_t notify_handle;
static uint16_t connection = BLE_HS_CONN_HANDLE_NONE;
static uint8_t own_addr_type;
static bool subscribed;
static char device_id[24];
static uint8_t rx[1024];
static size_t rx_size;
static uint32_t session_generation = 1;

/* 分片通知由协议栈事件队列调度，避免在 GATT 回调中等待或阻塞蓝牙任务。 */
static struct ble_npl_callout tx_timer;
typedef struct {
    uint32_t session;
    uint8_t bytes[1024];
    size_t size;
} tx_message_t;
static QueueHandle_t outbox;
static tx_message_t tx;
static size_t tx_offset;
static unsigned tx_retries;

static uint16_t crc16(const uint8_t *bytes, size_t size)
{
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < size; ++i) {
        crc ^= (uint16_t)bytes[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static void schedule_tx(unsigned milliseconds)
{
    ble_npl_callout_reset(&tx_timer, ble_npl_time_ms_to_ticks32(milliseconds));
}

static void transmit_fragment(struct ble_npl_event *event)
{
    (void)event;
    schedule_tx(10);
    if (!subscribed || connection == BLE_HS_CONN_HANDLE_NONE) {
        return;
    }
    /* 配网任务和 BLE 回调都只入队，只有蓝牙任务实际分片发送；旧连接的事件直接丢弃。 */
    while (tx_offset >= tx.size || tx.session != session_generation) {
        if (xQueueReceive(outbox, &tx, 0) != pdTRUE) {
            tx.size = tx_offset = 0;
            return;
        }
        tx_offset = 0;
        tx_retries = 0;
    }
    uint16_t mtu = ble_att_mtu(connection);
    size_t count = mtu > 3 ? mtu - 3 : 20;
    if (count > tx.size - tx_offset) {
        count = tx.size - tx_offset;
    }
    struct os_mbuf *packet = ble_hs_mbuf_from_flat(tx.bytes + tx_offset, count);
    int rc = packet ? ble_gatts_notify_custom(connection, notify_handle, packet) : BLE_HS_ENOMEM;
    if (rc != 0) {
        if (++tx_retries <= 10) {
            schedule_tx(25);
        } else {
            ESP_LOGW(TAG, "Notify failed rc=%d", rc);
            tx.size = tx_offset = 0;
        }
        return;
    }
    tx_retries = 0;
    tx_offset += count;
    if (tx_offset < tx.size) {
        schedule_tx(15);
    } else {
        ESP_LOGI(TAG, "Response sent bytes=%u", (unsigned)tx.size);
    }
}

/* 帧头、请求编号、长度和 CRC 与现有安卓 App 的 BleProtocolCodec 保持一致。 */
static void send_frame(uint32_t session, uint8_t type, uint16_t request_id, const char *json)
{
    tx_message_t message = {.session = session};
    size_t length = strlen(json);
    if (length + 10 > sizeof(message.bytes)) {
        ESP_LOGW(TAG, "Response too large: length=%u", (unsigned)length);
        return;
    }
    message.bytes[0] = 0xaa;
    message.bytes[1] = 0x55;
    message.bytes[2] = 1;
    message.bytes[3] = type;
    message.bytes[4] = request_id >> 8;
    message.bytes[5] = request_id & 0xff;
    message.bytes[6] = length >> 8;
    message.bytes[7] = length & 0xff;
    memcpy(message.bytes + 8, json, length);
    uint16_t crc = crc16(message.bytes, length + 8);
    message.bytes[length + 8] = crc >> 8;
    message.bytes[length + 9] = crc & 0xff;
    message.size = length + 10;
    if (xQueueSend(outbox, &message, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Response queue full; request=%u", request_id);
    }
}

static void send_response(uint16_t request_id, const char *json)
{
    send_frame(session_generation, 2, request_id, json);
}

/* 异步配网结果沿用 App 的 wifi_status 事件格式，不记录包含密码的请求内容。 */
static void wifi_notify(uint32_t session, const char *stage, const char *ssid,
                        const char *ip, int error, const char *message)
{
    cJSON *event = cJSON_CreateObject();
    cJSON_AddStringToObject(event, "event", "wifi_status");
    cJSON_AddStringToObject(event, "stage", stage);
    cJSON_AddStringToObject(event, "ssid", ssid);
    cJSON_AddStringToObject(event, "message", message);
    if (ip[0]) {
        cJSON_AddStringToObject(event, "ipAddress", ip);
    }
    if (error) {
        cJSON_AddNumberToObject(event, "errorCode", error);
    }
    char *json = cJSON_PrintUnformatted(event);
    if (json) {
        send_frame(session, 3, 0, json);
        cJSON_free(json);
    }
    cJSON_Delete(event);
}

static void handle_frame(const uint8_t *frame, size_t payload_length)
{
    uint16_t request_id = ((uint16_t)frame[4] << 8) | frame[5];
    cJSON *request = cJSON_ParseWithLength((const char *)frame + 8, payload_length);
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(request, "cmd");
    if (!cJSON_IsString(cmd)) {
        send_response(request_id, "{\"cmd\":\"\",\"ok\":false,\"code\":1001,\"message\":\"Invalid command\"}");
        cJSON_Delete(request);
        return;
    }

    /* 仅上报实际实现的 BLE 和 Wi-Fi 能力，外部屏幕、音频与资源存储仍标记为不可用。 */
    if (strcmp(cmd->valuestring, "get_device_info") == 0) {
        char response[850];
        snprintf(response, sizeof(response),
            "{\"cmd\":\"get_device_info\",\"ok\":true,\"code\":0,\"message\":\"OK\",\"data\":{"
            "\"deviceId\":\"%s\",\"deviceName\":\"%s\",\"firmwareVersion\":\"ble-wifi-0.2.0\","
            "\"storageTotalBytes\":0,\"storageFreeBytes\":0,\"wifiConnected\":false,"
            "\"imageSpec\":{\"widthPx\":0,\"heightPx\":0,\"format\":\"RGB565\",\"maxBytes\":0},"
            "\"audioSpec\":{\"format\":\"PCM_WAV\",\"sampleRateHz\":22050,\"bitsPerSample\":16,"
            "\"channels\":1,\"maxDurationMs\":0,\"maxBytes\":0},"
            "\"capabilities\":{\"minReminderMinutes\":5,\"maxReminderMinutes\":180,"
            "\"reminderStepMinutes\":5,\"imageSlotCount\":0,\"audioSlotCount\":0,"
            "\"supportsWifiProvisioning\":true,\"wifi24GhzOnly\":true,\"maxChunkBytes\":180}}}",
            device_id, DEVICE_NAME);
        ESP_LOGI(TAG, "get_device_info request=%u", request_id);
        cJSON *envelope = cJSON_Parse(response);
        cJSON *data = cJSON_GetObjectItemCaseSensitive(envelope, "data");
        wifi_provision_state_t current = wifi_provision_state();
        cJSON_ReplaceItemInObjectCaseSensitive(data, "wifiConnected", cJSON_CreateBool(current.connected));
        if (current.ssid[0]) {
            cJSON_AddStringToObject(data, "wifiSsid", current.ssid);
        }
        if (current.ip[0]) {
            cJSON_AddStringToObject(data, "ipAddress", current.ip);
        }
        char *json = cJSON_PrintUnformatted(envelope);
        if (json) {
            send_response(request_id, json);
            cJSON_free(json);
        }
        cJSON_Delete(envelope);
    } else if (strcmp(cmd->valuestring, "set_wifi") == 0) {
        const cJSON *ssid = cJSON_GetObjectItemCaseSensitive(request, "ssid");
        const cJSON *password = cJSON_GetObjectItemCaseSensitive(request, "password");
        esp_err_t result = ESP_ERR_INVALID_ARG;
        if (cJSON_IsString(ssid) && cJSON_IsString(password)) {
            result = wifi_provision_submit(ssid->valuestring, password->valuestring, session_generation);
        }
        if (result == ESP_OK) {
            send_response(request_id, "{\"cmd\":\"set_wifi\",\"ok\":true,\"code\":0,\"message\":\"Accepted\"}");
            ESP_LOGI(TAG, "Wi-Fi provisioning request accepted");
        } else if (result == ESP_ERR_INVALID_STATE) {
            send_response(request_id, "{\"cmd\":\"set_wifi\",\"ok\":false,\"code\":1004,\"message\":\"正在配网，请稍后重试\"}");
        } else {
            send_response(request_id, "{\"cmd\":\"set_wifi\",\"ok\":false,\"code\":1001,\"message\":\"网络名称须为1-32字节，密码须为8-63字节，开放网络可留空\"}");
        }
    } else {
        cJSON *response = cJSON_CreateObject();
        cJSON_AddStringToObject(response, "cmd", cmd->valuestring);
        cJSON_AddBoolToObject(response, "ok", false);
        cJSON_AddNumberToObject(response, "code", 1008);
        cJSON_AddStringToObject(response, "message", "Command not supported by BLE/Wi-Fi firmware");
        char *json = cJSON_PrintUnformatted(response);
        if (json != NULL) {
            send_response(request_id, json);
            cJSON_free(json);
        }
        cJSON_Delete(response);
    }
    cJSON_Delete(request);
}

/* 安卓可能把同一应用帧拆成多次写入；限制缓存长度并在错误后重新寻找帧头。 */
static int receive_write(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr;
    (void)arg;
    if (conn != connection || ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
    size_t count = OS_MBUF_PKTLEN(ctxt->om);
    if (count > sizeof(rx) - rx_size) {
        rx_size = 0;
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (os_mbuf_copydata(ctxt->om, 0, count, rx + rx_size) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    rx_size += count;
    while (rx_size >= 8) {
        if (rx[0] != 0xaa || rx[1] != 0x55 || rx[2] != 1) {
            memmove(rx, rx + 1, --rx_size);
            continue;
        }
        size_t payload_length = ((size_t)rx[6] << 8) | rx[7];
        size_t total = payload_length + 10;
        if (total > sizeof(rx)) {
            rx_size = 0;
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        if (rx_size < total) {
            break;
        }
        uint16_t expected = ((uint16_t)rx[total - 2] << 8) | rx[total - 1];
        if (crc16(rx, total - 2) == expected && rx[3] == 1) {
            handle_frame(rx, payload_length);
        } else {
            ESP_LOGW(TAG, "Frame rejected: CRC or message type");
        }
        rx_size -= total;
        memmove(rx, rx + total, rx_size);
    }
    return 0;
}

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {.uuid = &CONTROL_UUID.u, .access_cb = receive_write, .flags = BLE_GATT_CHR_F_WRITE},
            {.uuid = &DATA_UUID.u, .access_cb = receive_write,
             .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP},
            {.uuid = &NOTIFY_UUID.u, .access_cb = receive_write,
             .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &notify_handle},
            {0}
        }
    },
    {0}
};

static void advertise(void);

/* 单连接期间停止广播；断开后清空半帧和待发送响应，再恢复可发现状态。 */
static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ++session_generation;
            connection = event->connect.conn_handle;
            ESP_LOGI(TAG, "BLE connected handle=%u", connection);
        } else {
            ESP_LOGW(TAG, "Connect failed status=%d", event->connect.status);
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "BLE disconnected reason=%d", event->disconnect.reason);
        connection = BLE_HS_CONN_HANDLE_NONE;
        ++session_generation;
        subscribed = false;
        rx_size = 0;
        tx.size = tx_offset = 0;
        xQueueReset(outbox);
        advertise();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == notify_handle) {
            subscribed = event->subscribe.cur_notify;
            ESP_LOGI(TAG, "Notify subscription=%d", subscribed);
        }
        break;
    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU=%u", event->mtu.value);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    default:
        break;
    }
    return 0;
}

static void advertise(void)
{
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids16 = (ble_uuid16_t *)&SERVICE_UUID;
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;
    fields.name = (const uint8_t *)DEVICE_NAME;
    fields.name_len = strlen(DEVICE_NAME);
    fields.name_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc == 0) {
        struct ble_gap_adv_params params = {0};
        params.conn_mode = BLE_GAP_CONN_MODE_UND;
        params.disc_mode = BLE_GAP_DISC_MODE_GEN;
        rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    }
    ESP_LOGI(TAG, "Advertising %s service=FFF0 rc=%d", DEVICE_NAME, rc);
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "BLE address initialization failed rc=%d", rc);
        return;
    }
    advertise();
    schedule_tx(10);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void app_main(void)
{
    /* 保留板上既有 NVS；初始化异常时停止启动，避免自动擦除原固件的数据。 */
    ESP_ERROR_CHECK(nvs_flash_init());
    outbox = xQueueCreate(8, sizeof(tx_message_t));
    if (outbox == NULL) {
        ESP_LOGE(TAG, "Cannot allocate BLE response queue");
        return;
    }
    ESP_ERROR_CHECK(wifi_provision_init(wifi_notify));
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_BT));
    snprintf(device_id, sizeof(device_id), "CAM-%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_ERROR_CHECK(nimble_port_init());
    ble_svc_gap_init();
    ble_svc_gatt_init();
    assert(ble_gatts_count_cfg(services) == 0);
    assert(ble_gatts_add_svcs(services) == 0);
    assert(ble_svc_gap_device_name_set(DEVICE_NAME) == 0);
    assert(ble_att_set_preferred_mtu(247) == 0);
    ble_hs_cfg.sync_cb = on_sync;
    ble_npl_callout_init(&tx_timer, nimble_port_get_dflt_eventq(), transmit_fragment, NULL);
    ESP_LOGI(TAG, "BLE link firmware ready: %s id=%s", DEVICE_NAME, device_id);
    nimble_port_freertos_init(host_task);
}
