/*
 * 蓝牙服务（服务层）：GATT + 帧协议 + 全部业务指令
 *
 * 协议对齐说明（2026-12-10）：
 *   本实现与 Android App（app/SmartWaterCoaster 的 BleProtocolCodec.kt）字节级一致，
 *   该协议已由固件侧联调工程 ble_wifi_link 完成真机验证，自此成为两端唯一协议。
 *   - 服务 0xFFF0：0xFFF1 控制写 / 0xFFF2 数据写 / 0xFFF3 通知
 *   - 帧：AA 55 | 版本 | 类型 | 请求号(2BE) | 长度(2BE) | 载荷 | CRC16(2BE)
 *   - 命令：get_device_info / get_reminder / set_reminder / set_wifi / get_slots /
 *           upload_start / upload_chunk(数据块帧) / upload_verify / upload_commit / upload_cancel
 *   - 事件：wifi_status（accepted/connecting/connected/saved/failed）
 *
 * 线程模型：
 *   - GATT 写回调只做流解析与入队（NimBLE 主机任务栈有限且不可阻塞）；
 *   - 命令在 ble_work 任务执行（含 Flash 写、配网等阻塞操作）；
 *   - 通知由 ble_tx 任务分片发送（帧可长于 MTU 单包）；
 *   - 配网进度由 1 秒周期定时器查询网络状态并推送事件。
 */
#include "ble_service.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "ble_frame.h"
#include "ble_proto.h"
#include "network.h"
#include "storage.h"

#include "cJSON.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "host/ble_att.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "ble";

static const ble_uuid16_t s_svc_uuid     = BLE_UUID16_INIT(BLE_SERVICE_UUID);
static const ble_uuid16_t s_chr_ctrl_uuid = BLE_UUID16_INIT(BLE_CHR_CONTROL_UUID);
static const ble_uuid16_t s_chr_data_uuid = BLE_UUID16_INIT(BLE_CHR_DATA_UUID);
static const ble_uuid16_t s_chr_ntf_uuid  = BLE_UUID16_INIT(BLE_CHR_NOTIFY_UUID);

/* ---------- 全局状态 ---------- */

static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_notify_handle;
static uint8_t  s_own_addr_type;
static bool     s_subscribed;
static uint32_t s_session = 1; /* 连接代数：断连后丢弃旧会话的发送 */
static ble_stream_t s_stream;

typedef struct {
    uint32_t session;
    uint16_t size;
    uint8_t  bytes[BLE_FRAME_OVERHEAD + BLE_FRAME_MAX_PAYLOAD];
} tx_msg_t;

static QueueHandle_t s_work_q; /* ble_frame_t */
static QueueHandle_t s_out_q;  /* tx_msg_t */

static char s_device_id[24];

/* 上传事务（同一时刻一个；App 重开时自动中止旧的） */
static storage_upload_t *s_upload;
static char     s_upload_task[33];
static uint32_t s_upload_written;

/* 配网进度事件（1 秒周期轮询） */
static esp_timer_handle_t s_wifi_timer;
static volatile int s_wifi_waiting;
static int s_wifi_ticks;

static int gap_event(struct ble_gap_event *event, void *arg);

bool ble_is_connected(void)
{
    return s_conn != BLE_HS_CONN_HANDLE_NONE;
}

/* ---------- 发送：帧入队与分片通知 ---------- */

static void enqueue_frame(uint32_t session, uint8_t type, uint16_t req_id,
                          const void *payload, uint16_t len)
{
    static tx_msg_t m; /* 仅由 ble_work / timer / tx 路径串行产生，静态省栈 */
    if (s_out_q == NULL) {
        return;
    }
    m.session = session;
    m.size = (uint16_t)ble_frame_encode(m.bytes, sizeof(m.bytes), type, req_id, payload, len);
    if (m.size == 0) {
        ESP_LOGW(TAG, "帧编码失败（载荷 %u 字节超限）", (unsigned)len);
        return;
    }
    if (xQueueSend(s_out_q, &m, 0) != pdTRUE) {
        ESP_LOGW(TAG, "发送队列已满，丢弃一帧");
    }
}

/* JSON 响应：{cmd, ok, code, message, data?}；data 所有权转移（可为 NULL） */
static void send_json_resp(uint16_t req_id, const char *cmd, bool ok, int code,
                           const char *message, cJSON *data)
{
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        if (data != NULL) {
            cJSON_Delete(data);
        }
        return;
    }
    cJSON_AddStringToObject(root, "cmd", cmd);
    cJSON_AddBoolToObject(root, "ok", ok);
    cJSON_AddNumberToObject(root, "code", code);
    cJSON_AddStringToObject(root, "message", message);
    if (data != NULL) {
        cJSON_AddItemToObject(root, "data", data);
    }
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (json != NULL) {
        enqueue_frame(s_session, BLE_TYPE_CMD_RESP, req_id, json, (uint16_t)strlen(json));
        cJSON_free(json);
    }
}

static void send_ok(uint16_t req_id, const char *cmd, cJSON *data)
{
    send_json_resp(req_id, cmd, true, BLE_ERR_OK, "OK", data);
}

static void send_err(uint16_t req_id, const char *cmd, int code, const char *message)
{
    send_json_resp(req_id, cmd, false, code, message, NULL);
}

static void send_wifi_event(const char *stage, const char *ssid, const char *ip,
                            int error, const char *message)
{
    cJSON *ev = cJSON_CreateObject();
    if (ev == NULL) {
        return;
    }
    cJSON_AddStringToObject(ev, "event", "wifi_status");
    cJSON_AddStringToObject(ev, "stage", stage);
    if (ssid != NULL && ssid[0] != '\0') {
        cJSON_AddStringToObject(ev, "ssid", ssid);
    }
    if (ip != NULL && ip[0] != '\0') {
        cJSON_AddStringToObject(ev, "ipAddress", ip);
    }
    if (error != 0) {
        cJSON_AddNumberToObject(ev, "errorCode", error);
    }
    if (message != NULL) {
        cJSON_AddStringToObject(ev, "message", message);
    }
    char *json = cJSON_PrintUnformatted(ev);
    cJSON_Delete(ev);
    if (json != NULL) {
        enqueue_frame(s_session, BLE_TYPE_EVENT, 0, json, (uint16_t)strlen(json));
        cJSON_free(json);
    }
}

/* 通知发送任务：按 MTU 分片，片间 15ms 节拍 */
static void ble_tx_task(void *arg)
{
    (void)arg;
    static tx_msg_t m;
    for (;;) {
        if (xQueueReceive(s_out_q, &m, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (m.session != s_session || s_conn == BLE_HS_CONN_HANDLE_NONE || !s_subscribed) {
            continue;
        }
        size_t off = 0;
        while (off < m.size) {
            if (m.session != s_session || s_conn == BLE_HS_CONN_HANDLE_NONE ||
                !s_subscribed) {
                break;
            }
            const uint16_t mtu = ble_att_mtu(s_conn);
            size_t piece = (mtu > 3) ? (size_t)(mtu - 3) : 20;
            if (piece > m.size - off) {
                piece = m.size - off;
            }
            struct os_mbuf *om = ble_hs_mbuf_from_flat(m.bytes + off, (uint16_t)piece);
            if (om == NULL) {
                break;
            }
            if (ble_gatts_notify_custom(s_conn, s_notify_handle, om) != 0) {
                ESP_LOGW(TAG, "通知发送失败（已发 %u/%u）", (unsigned)off, (unsigned)m.size);
                break;
            }
            off += piece;
            if (off < m.size) {
                vTaskDelay(pdMS_TO_TICKS(15));
            }
        }
    }
}

/* ---------- 命令实现 ---------- */

static int code_from_err(esp_err_t e)
{
    switch (e) {
    case ESP_OK:               return BLE_ERR_OK;
    case ESP_ERR_INVALID_ARG:  return BLE_ERR_SLOT_INVALID;
    case ESP_ERR_INVALID_SIZE: return BLE_ERR_INVALID_PARAM;
    case ESP_ERR_NO_MEM:       return BLE_ERR_INSUFFICIENT_STORAGE;
    case ESP_ERR_INVALID_CRC:  return BLE_ERR_VERIFICATION_FAILED;
    case ESP_ERR_INVALID_STATE: return BLE_ERR_TRANSFER_BUSY;
    default:                   return BLE_ERR_DEVICE_REJECTED;
    }
}

static cJSON *json_data(void)
{
    return cJSON_CreateObject();
}

static void cmd_device_info(uint16_t req_id)
{
    cJSON *data = json_data();
    if (data == NULL) {
        return;
    }
    uint64_t free_bytes = 0;
    storage_get_free_bytes(&free_bytes);

    cJSON_AddStringToObject(data, "deviceId", s_device_id);
    cJSON_AddStringToObject(data, "deviceName", BLE_DEVICE_NAME);
    char ver[24];
    snprintf(ver, sizeof(ver), "%d.%d.0", APP_FW_VERSION_MAJOR, APP_FW_VERSION_MINOR);
    cJSON_AddStringToObject(data, "firmwareVersion", ver);
    cJSON_AddNumberToObject(data, "storageTotalBytes", 8.0 * 1024 * 1024);
    cJSON_AddNumberToObject(data, "storageFreeBytes", (double)free_bytes);
    cJSON_AddBoolToObject(data, "wifiConnected", network_is_connected());
    if (network_is_connected()) {
        if (network_get_ssid()[0] != '\0') {
            cJSON_AddStringToObject(data, "wifiSsid", network_get_ssid());
        }
        if (network_get_ip()[0] != '\0') {
            cJSON_AddStringToObject(data, "ipAddress", network_get_ip());
        }
    }

    cJSON *img = json_data();
    if (img != NULL) {
        cJSON_AddNumberToObject(img, "widthPx", 428);
        cJSON_AddNumberToObject(img, "heightPx", 142);
        cJSON_AddStringToObject(img, "format", "RGB565");
        cJSON_AddNumberToObject(img, "maxBytes", 121680);
        cJSON_AddItemToObject(data, "imageSpec", img);
    }
    cJSON *aud = json_data();
    if (aud != NULL) {
        cJSON_AddStringToObject(aud, "format", "PCM_WAV");
        cJSON_AddNumberToObject(aud, "sampleRateHz", 22050);
        cJSON_AddNumberToObject(aud, "bitsPerSample", 16);
        cJSON_AddNumberToObject(aud, "channels", 1);
        cJSON_AddNumberToObject(aud, "maxDurationMs", 12000);
        cJSON_AddNumberToObject(aud, "maxBytes", 529372);
        cJSON_AddItemToObject(data, "audioSpec", aud);
    }
    cJSON *cap = json_data();
    if (cap != NULL) {
        cJSON_AddNumberToObject(cap, "minReminderMinutes", 5);
        cJSON_AddNumberToObject(cap, "maxReminderMinutes", 180);
        cJSON_AddNumberToObject(cap, "reminderStepMinutes", 5);
        cJSON_AddNumberToObject(cap, "imageSlotCount", 4);
        cJSON_AddNumberToObject(cap, "audioSlotCount", 10);
        cJSON_AddBoolToObject(cap, "supportsWifiProvisioning", true);
        cJSON_AddBoolToObject(cap, "wifi24GhzOnly", true);
        cJSON_AddNumberToObject(cap, "maxChunkBytes", BLE_DEFAULT_CHUNK_BYTES);
        cJSON_AddItemToObject(data, "capabilities", cap);
    }

    send_ok(req_id, "get_device_info", data);
}

static void cmd_get_reminder(uint16_t req_id)
{
    storage_settings_t st;
    uint16_t interval = 30;
    if (storage_settings_read(&st) == ESP_OK && st.interval_valid) {
        interval = st.interval_minutes;
    }
    cJSON *data = json_data();
    if (data != NULL) {
        cJSON_AddNumberToObject(data, "intervalMinutes", interval);
    }
    send_ok(req_id, "get_reminder", data);
}

static void cmd_set_reminder(uint16_t req_id, const cJSON *req)
{
    const cJSON *jv = cJSON_GetObjectItemCaseSensitive(req, "intervalMinutes");
    if (!cJSON_IsNumber(jv)) {
        send_err(req_id, "set_reminder", BLE_ERR_INVALID_PARAM, "缺少 intervalMinutes");
        return;
    }
    const int interval = jv->valueint;
    if (interval < 5 || interval > 180) {
        send_err(req_id, "set_reminder", BLE_ERR_INVALID_PARAM, "提醒间隔须在 5~180 分钟");
        return;
    }

    storage_settings_t st;
    if (storage_settings_read(&st) != ESP_OK) {
        memset(&st, 0, sizeof(st));
    }
    st.interval_minutes = (uint16_t)interval;
    st.interval_valid = true;
    esp_err_t err = storage_settings_write(&st);
    if (err != ESP_OK) {
        send_err(req_id, "set_reminder", BLE_ERR_DEVICE_REJECTED, "设备存储不可用");
        return;
    }
    cJSON *data = json_data();
    if (data != NULL) {
        cJSON_AddNumberToObject(data, "intervalMinutes", interval);
    }
    send_ok(req_id, "set_reminder", data);
}

static void cmd_set_wifi(uint16_t req_id, const cJSON *req)
{
    const cJSON *ssid = cJSON_GetObjectItemCaseSensitive(req, "ssid");
    const cJSON *pass = cJSON_GetObjectItemCaseSensitive(req, "password");
    if (!cJSON_IsString(ssid) || !cJSON_IsString(pass) ||
        ssid->valuestring[0] == '\0' || strlen(ssid->valuestring) > 32 ||
        strlen(pass->valuestring) > 63) {
        send_err(req_id, "set_wifi", BLE_ERR_INVALID_PARAM,
                 "网络名称须为 1-32 字节，密码须为 0-63 字节");
        return;
    }

    /* 持久化（读-改-写，保留其它设置）并触发连接 */
    storage_settings_t st;
    if (storage_settings_read(&st) != ESP_OK) {
        memset(&st, 0, sizeof(st));
    }
    strncpy(st.wifi_ssid, ssid->valuestring, sizeof(st.wifi_ssid) - 1);
    strncpy(st.wifi_password, pass->valuestring, sizeof(st.wifi_password) - 1);
    st.wifi_valid = true;
    const esp_err_t werr = storage_settings_write(&st);
    const esp_err_t nerr = network_set_credentials(ssid->valuestring, pass->valuestring);
    if (nerr != ESP_OK) {
        send_err(req_id, "set_wifi", BLE_ERR_DEVICE_REJECTED, "WiFi 模块未初始化");
        return;
    }
    if (werr != ESP_OK) {
        ESP_LOGW(TAG, "WiFi 凭据未能写入设置文件（存储不可用），本次连接仍将进行");
    }

    send_json_resp(req_id, "set_wifi", true, BLE_ERR_OK, "Accepted", NULL);
    send_wifi_event("accepted", ssid->valuestring, NULL, 0, "请求已接受");
    send_wifi_event("connecting", ssid->valuestring, NULL, 0, "正在连接");

    s_wifi_ticks = 0;
    s_wifi_waiting = 1;
    esp_timer_stop(s_wifi_timer);
    esp_timer_start_periodic(s_wifi_timer, 1000 * 1000);
}

static void cmd_get_slots(uint16_t req_id, const cJSON *req)
{
    const cJSON *jt = cJSON_GetObjectItemCaseSensitive(req, "resourceType");
    if (!cJSON_IsString(jt)) {
        send_err(req_id, "get_slots", BLE_ERR_INVALID_PARAM, "缺少 resourceType");
        return;
    }

    cJSON *data = json_data();
    cJSON *arr = cJSON_CreateArray();
    if (data == NULL || arr == NULL) {
        if (data) cJSON_Delete(data);
        if (arr) cJSON_Delete(arr);
        return;
    }

    if (strcmp(jt->valuestring, "IMAGE") == 0) {
        cJSON_AddStringToObject(data, "resourceType", "IMAGE");
        for (int i = 0; i < 4; i++) {
            const uint16_t slot_id = (uint16_t)(1 + i);
            bool exists = false;
            uint32_t len = 0;
            storage_slot_query(slot_id, &exists, &len);
            cJSON *item = json_data();
            cJSON_AddNumberToObject(item, "slotIndex", i);
            cJSON_AddStringToObject(item, "status", exists ? "OCCUPIED" : "EMPTY");
            cJSON_AddNumberToObject(item, "sizeBytes", (double)len);
            cJSON_AddItemToArray(arr, item);
        }
    } else if (strcmp(jt->valuestring, "AUDIO") == 0) {
        cJSON_AddStringToObject(data, "resourceType", "AUDIO");
        for (int i = 0; i < 10; i++) {
            const uint16_t slot_id = (uint16_t)(11 + i);
            bool exists = false;
            uint32_t len = 0;
            storage_slot_query(slot_id, &exists, &len);
            cJSON *item = json_data();
            char dname[20];
            snprintf(dname, sizeof(dname), "提示音 %d", i + 1);
            cJSON_AddNumberToObject(item, "slotIndex", i);
            cJSON_AddStringToObject(item, "displayName", dname);
            /* V1~V4 未上传时由内置提示音兜底 */
            const char *status = exists ? "OCCUPIED" : ((i < 4) ? "DEFAULT_BUILTIN" : "EMPTY");
            cJSON_AddStringToObject(item, "status", status);
            cJSON_AddNumberToObject(item, "durationMs", 0);
            cJSON_AddNumberToObject(item, "sizeBytes", (double)len);
            cJSON_AddItemToArray(arr, item);
        }
    } else {
        cJSON_Delete(arr);
        cJSON_Delete(data);
        send_err(req_id, "get_slots", BLE_ERR_INVALID_PARAM, "resourceType 须为 IMAGE 或 AUDIO");
        return;
    }

    cJSON_AddItemToObject(data, "slots", arr);
    send_ok(req_id, "get_slots", data);
}

/* 槽位映射：IMAGE slotIndex 0-3 -> 资源槽 1-4；AUDIO 0-9 -> 11-20 */
static bool slot_id_from_request(const char *res_type, int slot_index, uint16_t *slot_id)
{
    if (strcmp(res_type, "IMAGE") == 0) {
        if (slot_index < 0 || slot_index > 3) {
            return false;
        }
        *slot_id = (uint16_t)(1 + slot_index);
        return true;
    }
    if (strcmp(res_type, "AUDIO") == 0) {
        if (slot_index < 0 || slot_index > 9) {
            return false;
        }
        *slot_id = (uint16_t)(11 + slot_index);
        return true;
    }
    return false;
}

static const char *json_string(const cJSON *obj, const char *key)
{
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(j) ? j->valuestring : NULL;
}

static void cmd_upload_start(uint16_t req_id, const cJSON *req)
{
    const char *task_id = json_string(req, "taskId");
    const char *res_type = json_string(req, "resourceType");
    const cJSON *jslot = cJSON_GetObjectItemCaseSensitive(req, "slotIndex");
    const cJSON *jtotal = cJSON_GetObjectItemCaseSensitive(req, "totalBytes");

    if (task_id == NULL || strlen(task_id) == 0 || strlen(task_id) > 32 ||
        res_type == NULL || !cJSON_IsNumber(jslot) || !cJSON_IsNumber(jtotal)) {
        send_err(req_id, "upload_start", BLE_ERR_INVALID_PARAM, "上传参数不完整");
        return;
    }

    uint16_t slot_id = 0;
    if (!slot_id_from_request(res_type, jslot->valueint, &slot_id)) {
        send_err(req_id, "upload_start", BLE_ERR_SLOT_INVALID, "槽位编号无效");
        return;
    }
    const double total = jtotal->valuedouble;
    if (total < 128 || total > 2.0 * 1024 * 1024) {
        send_err(req_id, "upload_start", BLE_ERR_INVALID_PARAM, "文件长度无效");
        return;
    }

    /* 允许 App 重开上传：中止未完成事务 */
    if (s_upload != NULL) {
        storage_upload_abort(s_upload);
        s_upload = NULL;
    }

    esp_err_t err = storage_upload_begin(slot_id, (uint32_t)total, &s_upload);
    if (err != ESP_OK) {
        s_upload = NULL;
        send_err(req_id, "upload_start", code_from_err(err),
                 "无法开始上传（存储空间不足或未就绪）");
        return;
    }
    strncpy(s_upload_task, task_id, sizeof(s_upload_task) - 1);
    s_upload_task[sizeof(s_upload_task) - 1] = '\0';
    s_upload_written = 0;

    cJSON *data = json_data();
    if (data != NULL) {
        cJSON_AddStringToObject(data, "taskId", task_id);
        cJSON_AddNumberToObject(data, "chunkSize", BLE_DEFAULT_CHUNK_BYTES);
    }
    send_ok(req_id, "upload_start", data);
    ESP_LOGI(TAG, "上传开始：task=%s 槽位 %u 共 %u 字节", task_id, (unsigned)slot_id,
             (unsigned)(uint32_t)total);
}

/* DATA_CHUNK 帧处理 */
static void handle_data_chunk(const ble_frame_t *f)
{
    ble_data_chunk_t chunk;
    if (ble_frame_parse_data_chunk(f, &chunk) != ESP_OK) {
        send_err(f->req_id, "upload_chunk", BLE_ERR_INVALID_PARAM, "数据块格式错误");
        return;
    }
    if (s_upload == NULL || strcmp(chunk.task_id, s_upload_task) != 0) {
        send_err(f->req_id, "upload_chunk", BLE_ERR_TASK_NOT_FOUND, "上传任务不存在");
        return;
    }

    int code = BLE_ERR_OK;
    /* 幂等：重复到达的块直接确认 */
    if (chunk.offset + chunk.data_len <= s_upload_written) {
        ESP_LOGW(TAG, "重复数据块（offset=%u），已忽略", (unsigned)chunk.offset);
    } else if (chunk.offset != s_upload_written) {
        code = BLE_ERR_INVALID_PARAM;
    } else {
        const esp_err_t err = storage_upload_write(s_upload, chunk.offset, chunk.data,
                                                   chunk.data_len);
        if (err == ESP_OK) {
            s_upload_written += chunk.data_len;
        } else {
            code = code_from_err(err);
        }
    }

    cJSON *data = json_data();
    if (data != NULL) {
        cJSON_AddStringToObject(data, "taskId", chunk.task_id);
        cJSON_AddNumberToObject(data, "sequence", (double)chunk.sequence);
    }
    send_json_resp(f->req_id, "upload_chunk", code == BLE_ERR_OK, code,
                   (code == BLE_ERR_OK) ? "OK" : "写入失败", data);
}

static void cmd_upload_verify(uint16_t req_id, const cJSON *req)
{
    const char *task_id = json_string(req, "taskId");
    const cJSON *jcrc = cJSON_GetObjectItemCaseSensitive(req, "crc32");
    if (task_id == NULL || !cJSON_IsNumber(jcrc)) {
        send_err(req_id, "upload_verify", BLE_ERR_INVALID_PARAM, "校验参数不完整");
        return;
    }
    if (s_upload == NULL || strcmp(task_id, s_upload_task) != 0) {
        send_err(req_id, "upload_verify", BLE_ERR_TASK_NOT_FOUND, "上传任务不存在");
        return;
    }

    const uint32_t expected = (uint32_t)(uint64_t)jcrc->valuedouble;
    const esp_err_t err = storage_upload_verify(s_upload, expected);
    if (err != ESP_OK) {
        send_err(req_id, "upload_verify", code_from_err(err), "文件校验失败（CRC 不匹配）");
        return;
    }
    cJSON *data = json_data();
    if (data != NULL) {
        cJSON_AddStringToObject(data, "taskId", task_id);
    }
    send_ok(req_id, "upload_verify", data);
}

static void cmd_upload_commit(uint16_t req_id, const cJSON *req)
{
    const char *task_id = json_string(req, "taskId");
    if (task_id == NULL) {
        send_err(req_id, "upload_commit", BLE_ERR_INVALID_PARAM, "缺少 taskId");
        return;
    }
    if (s_upload == NULL || strcmp(task_id, s_upload_task) != 0) {
        send_err(req_id, "upload_commit", BLE_ERR_TASK_NOT_FOUND, "上传任务不存在");
        return;
    }

    const esp_err_t err = storage_upload_finish(s_upload);
    s_upload = NULL;
    s_upload_task[0] = '\0';
    if (err != ESP_OK) {
        send_err(req_id, "upload_commit", code_from_err(err),
                 "文件校验失败或写入失败，已回滚");
        return;
    }
    cJSON *data = json_data();
    if (data != NULL) {
        cJSON_AddStringToObject(data, "taskId", task_id);
    }
    send_ok(req_id, "upload_commit", data);
    ESP_LOGI(TAG, "上传完成并生效：task=%s", task_id);
}

static void cmd_upload_cancel(uint16_t req_id, const cJSON *req)
{
    const char *task_id = json_string(req, "taskId");
    if (task_id == NULL) {
        send_err(req_id, "upload_cancel", BLE_ERR_INVALID_PARAM, "缺少 taskId");
        return;
    }
    if (s_upload == NULL || strcmp(task_id, s_upload_task) != 0) {
        send_err(req_id, "upload_cancel", BLE_ERR_TASK_NOT_FOUND, "上传任务不存在");
        return;
    }
    storage_upload_abort(s_upload);
    s_upload = NULL;
    s_upload_task[0] = '\0';
    cJSON *data = json_data();
    if (data != NULL) {
        cJSON_AddStringToObject(data, "taskId", task_id);
    }
    send_ok(req_id, "upload_cancel", data);
}

/* ---------- 命令分发 ---------- */

static void handle_frame(const ble_frame_t *f)
{
    if (f->type == BLE_TYPE_DATA_CHUNK) {
        handle_data_chunk(f);
        return;
    }
    if (f->type != BLE_TYPE_CMD_REQ) {
        return; /* 设备只处理请求帧与数据块 */
    }

    cJSON *req = cJSON_ParseWithLength((const char *)f->payload, f->payload_len);
    if (req == NULL) {
        send_err(f->req_id, "", BLE_ERR_INVALID_PARAM, "Invalid JSON");
        return;
    }
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(req, "cmd");
    if (!cJSON_IsString(cmd)) {
        send_err(f->req_id, "", BLE_ERR_INVALID_PARAM, "Invalid command");
        cJSON_Delete(req);
        return;
    }

    const char *c = cmd->valuestring;
    if (strcmp(c, "get_device_info") == 0) {
        cmd_device_info(f->req_id);
    } else if (strcmp(c, "get_reminder") == 0) {
        cmd_get_reminder(f->req_id);
    } else if (strcmp(c, "set_reminder") == 0) {
        cmd_set_reminder(f->req_id, req);
    } else if (strcmp(c, "set_wifi") == 0) {
        cmd_set_wifi(f->req_id, req);
    } else if (strcmp(c, "get_slots") == 0) {
        cmd_get_slots(f->req_id, req);
    } else if (strcmp(c, "upload_start") == 0) {
        cmd_upload_start(f->req_id, req);
    } else if (strcmp(c, "upload_verify") == 0) {
        cmd_upload_verify(f->req_id, req);
    } else if (strcmp(c, "upload_commit") == 0) {
        cmd_upload_commit(f->req_id, req);
    } else if (strcmp(c, "upload_cancel") == 0) {
        cmd_upload_cancel(f->req_id, req);
    } else {
        send_err(f->req_id, c, BLE_ERR_DEVICE_REJECTED, "命令不受支持");
    }
    cJSON_Delete(req);
}

static void ble_work_task(void *arg)
{
    (void)arg;
    ble_frame_t f;
    for (;;) {
        if (xQueueReceive(s_work_q, &f, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        handle_frame(&f);
    }
}

static void wifi_timer_cb(void *arg)
{
    (void)arg;
    if (!s_wifi_waiting) {
        return;
    }
    if (network_is_connected()) {
        send_wifi_event("connected", network_get_ssid(), network_get_ip(), 0, "已连接");
        send_wifi_event("saved", network_get_ssid(), NULL, 0, "配置已保存");
        s_wifi_waiting = 0;
        esp_timer_stop(s_wifi_timer);
    } else if (++s_wifi_ticks >= 30) {
        send_wifi_event("failed", NULL, NULL, BLE_ERR_WIFI_FAILED,
                        "连接超时，请检查网络名称与密码");
        s_wifi_waiting = 0;
        esp_timer_stop(s_wifi_timer);
    }
}

/* ---------- GATT 与连接管理 ---------- */

static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    static uint8_t data[512];
    static ble_frame_t frame;
    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len > sizeof(data)) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (ble_hs_mbuf_to_flat(ctxt->om, data, sizeof(data), &len) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    int r = ble_stream_feed(&s_stream, data, len, &frame);
    while (r == 1) {
        if (xQueueSend(s_work_q, &frame, 0) != pdTRUE) {
            ESP_LOGW(TAG, "命令队列已满，丢弃一帧");
        }
        r = ble_stream_feed(&s_stream, NULL, 0, &frame);
    }
    return 0;
}

static const struct ble_gatt_svc_def s_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_chr_ctrl_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid = &s_chr_data_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_chr_ntf_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_notify_handle,
            },
            { 0 },
        },
    },
    { 0 },
};

static void disconnect_cleanup(void)
{
    s_conn = BLE_HS_CONN_HANDLE_NONE;
    s_subscribed = false;
    s_session++;
    s_stream.len = 0;
    if (s_out_q != NULL) {
        xQueueReset(s_out_q);
    }
    if (s_upload != NULL) {
        storage_upload_abort(s_upload); /* 断连丢弃未完成上传 */
        s_upload = NULL;
        s_upload_task[0] = '\0';
    }
    s_wifi_waiting = 0;
    if (s_wifi_timer != NULL) {
        esp_timer_stop(s_wifi_timer);
    }
}

static void advertise(void)
{
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids16 = (ble_uuid16_t *)&s_svc_uuid;
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;
    fields.name = (const uint8_t *)BLE_DEVICE_NAME;
    fields.name_len = (uint8_t)strlen(BLE_DEVICE_NAME);
    fields.name_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "广播字段设置失败 rc=%d", rc);
        return;
    }
    struct ble_gap_adv_params params;
    memset(&params, 0, sizeof(params));
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "广播启动失败 rc=%d", rc);
    }
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn = event->connect.conn_handle;
            s_session++;
            ESP_LOGI(TAG, "App 已连接（句柄 %u）", (unsigned)s_conn);
        } else {
            advertise();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "App 已断开（原因 0x%X）", event->disconnect.reason);
        disconnect_cleanup();
        advertise();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_notify_handle) {
            s_subscribed = event->subscribe.cur_notify;
            ESP_LOGI(TAG, "通知订阅=%d", s_subscribed);
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU 协商完成：%u", event->mtu.value);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        return 0;

    default:
        return 0;
    }
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "BLE 地址初始化失败 rc=%d", rc);
        return;
    }
    advertise();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "BLE 栈复位（原因 %d）", reason);
}

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_service_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS 初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_BT);
    snprintf(s_device_id, sizeof(s_device_id), "CAM-%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    s_work_q = xQueueCreate(4, sizeof(ble_frame_t));
    s_out_q = xQueueCreate(6, sizeof(tx_msg_t));
    if (s_work_q == NULL || s_out_q == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t targs = {
        .callback = wifi_timer_cb,
        .name = "ble_wifi_prog",
    };
    esp_timer_create(&targs, &s_wifi_timer);

    err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NimBLE 初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    /* 与 App/联调固件一致：MTU 247（帧最长约 860 字节，由发送任务分片） */
    ble_att_set_preferred_mtu(BLE_PREFERRED_MTU);
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(BLE_DEVICE_NAME);

    const int rc = ble_gatts_count_cfg(s_svcs) | ble_gatts_add_svcs(s_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT 服务注册失败 rc=%d", rc);
        return ESP_FAIL;
    }

    xTaskCreate(ble_work_task, "ble_work", 8192, NULL, 4, NULL);
    xTaskCreate(ble_tx_task, "ble_tx", 4096, NULL, 4, NULL);
    nimble_port_freertos_init(host_task);

    ESP_LOGI(TAG, "蓝牙已启动：广播名 %s（服务 FFF0，协议 v0.1 与 App 对齐），ID %s",
             BLE_DEVICE_NAME, s_device_id);
    return ESP_OK;
}