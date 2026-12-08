/*
 * 蓝牙服务（服务层）：NimBLE GATT，帧协议与资源上传
 *
 * 设计要点：
 *   - GATT 写回调只做"流入 → 解析 → 入队"，真正的业务处理（Flash 写入、
 *     网络配置）在独立的 ble_work 任务中执行——NimBLE 回调在主机任务上下文，
 *     阻塞会导致整个协议栈停转；
 *   - 应答/通知通过统一的通知帧发送（命令字 | 0x80，载荷首字节错误码）；
 *   - 上传指令直接映射 storage 上传事务（begin/chunk/finish/abort）。
 */
#include "ble_service.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "ble_frame.h"
#include "ble_proto.h"
#include "network.h"
#include "storage.h"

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

/* GATT 访问上下文标识 */
typedef enum {
    CTX_DEV_INFO = 1,
    CTX_NET_CMD,
    CTX_NET_NTF,
    CTX_XFER_CMD,
    CTX_XFER_NTF,
} gatt_ctx_t;

static const ble_uuid16_t s_uuid_svc_info = BLE_UUID16_INIT(0xFFE0);
static const ble_uuid16_t s_uuid_chr_info = BLE_UUID16_INIT(0xFFE1);
static const ble_uuid16_t s_uuid_svc_net  = BLE_UUID16_INIT(0xFFE5);
static const ble_uuid16_t s_uuid_chr_net_cmd = BLE_UUID16_INIT(0xFFE6);
static const ble_uuid16_t s_uuid_chr_net_ntf = BLE_UUID16_INIT(0xFFE7);
static const ble_uuid16_t s_uuid_svc_xfer = BLE_UUID16_INIT(0xFFF0);
static const ble_uuid16_t s_uuid_chr_xfer_cmd = BLE_UUID16_INIT(0xFFF1);
static const ble_uuid16_t s_uuid_chr_xfer_ntf = BLE_UUID16_INIT(0xFFF2);

static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg);

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_uuid_svc_info.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_uuid_chr_info.u,
                .access_cb = gatt_access,
                .arg = (void *)CTX_DEV_INFO,
                .flags = BLE_GATT_CHR_F_READ,
            },
            { 0 },
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_uuid_svc_net.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_uuid_chr_net_cmd.u,
                .access_cb = gatt_access,
                .arg = (void *)CTX_NET_CMD,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_uuid_chr_net_ntf.u,
                .access_cb = gatt_access,
                .arg = (void *)CTX_NET_NTF,
                .flags = BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 },
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_uuid_svc_xfer.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_uuid_chr_xfer_cmd.u,
                .access_cb = gatt_access,
                .arg = (void *)CTX_XFER_CMD,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_uuid_chr_xfer_ntf.u,
                .access_cb = gatt_access,
                .arg = (void *)CTX_XFER_NTF,
                .flags = BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 },
        },
    },
    { 0 },
};

static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_ntf_xfer;             /* 资源传输通知特征值句柄 */
static uint16_t s_ntf_net;              /* 网络配置通知特征值句柄 */
static char s_device_name[16] = "CupMat";
static ble_stream_t s_stream;
static QueueHandle_t s_frame_q;

/* 上传事务上下文（同一时刻仅一个上传） */
static storage_upload_t *s_upload_handle;
static uint32_t s_upload_recvd;

static esp_timer_handle_t s_net_result_timer;

static int gap_event(struct ble_gap_event *event, void *arg);

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

bool ble_is_connected(void)
{
    return s_conn != BLE_HS_CONN_HANDLE_NONE;
}

static uint8_t err_to_ec(esp_err_t err)
{
    switch (err) {
    case ESP_OK:               return BLE_EC_OK;
    case ESP_ERR_INVALID_ARG:  return BLE_EC_SLOT_INVALID;
    case ESP_ERR_INVALID_SIZE: return BLE_EC_TOO_LARGE;
    case ESP_ERR_NO_MEM:       return BLE_EC_NO_SPACE;
    case ESP_ERR_INVALID_CRC:  return BLE_EC_CRC_FAIL;
    case ESP_ERR_INVALID_RESPONSE: return BLE_EC_BAD_HEADER;
    case ESP_ERR_INVALID_STATE:    return BLE_EC_BUSY;
    default:                   return BLE_EC_WRITE_FAIL;
    }
}

static void ble_notify(uint16_t val_handle, const uint8_t *data, size_t len)
{
    if (s_conn == BLE_HS_CONN_HANDLE_NONE || val_handle == 0) {
        return;
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
    if (om != NULL) {
        ble_gatts_notify_custom(s_conn, val_handle, om);
    }
}

static void send_resp(uint8_t cmd, uint8_t seq, uint8_t ec,
                      const void *extra, uint16_t extra_len, uint16_t ntf_handle)
{
    uint8_t payload[BLE_FRAME_MAX_PAYLOAD];
    payload[0] = ec;
    uint16_t len = 1;
    if (extra != NULL && extra_len > 0 && (size_t)(1 + extra_len) <= sizeof(payload)) {
        memcpy(payload + 1, extra, extra_len);
        len = (uint16_t)(1 + extra_len);
    }

    uint8_t frame[BLE_FRAME_OVERHEAD + BLE_FRAME_MAX_PAYLOAD];
    const size_t n = ble_frame_encode(frame, sizeof(frame),
                                      (uint8_t)(cmd | BLE_CMD_RESP_FLAG), seq, payload, len);
    if (n > 0) {
        ble_notify(ntf_handle, frame, n);
    }
}

static void build_dev_info(uint8_t *out)
{
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_BT);
    memcpy(out, mac, 6);
    out[6] = APP_FW_VERSION_MAJOR;
    out[7] = APP_FW_VERSION_MINOR;
    out[8] = 1; /* 槽位表版本 */
    uint64_t free_bytes = 0;
    storage_get_free_bytes(&free_bytes);
    wr32(out + 9, (uint32_t)(free_bytes > 0xFFFFFFFFu ? 0xFFFFFFFFu : free_bytes));
}

/* 网络配置命令处理：payload = [ssid_len][ssid][pass_len][pass][city_len][city] */
static uint8_t handle_cfg_network(const ble_frame_t *f)
{
    char ssid[33] = { 0 };
    char pass[65] = { 0 };
    char city[33] = { 0 };
    size_t off = 0;

    if (f->payload_len < 2) {
        return BLE_EC_BAD_FRAME;
    }
    uint8_t l = f->payload[off++];
    if (l == 0 || l > 32 || off + l > f->payload_len) {
        return BLE_EC_BAD_FRAME;
    }
    memcpy(ssid, f->payload + off, l);
    off += l;

    if (off >= f->payload_len) {
        return BLE_EC_BAD_FRAME;
    }
    l = f->payload[off++];
    if (l > 64 || off + l > f->payload_len) {
        return BLE_EC_BAD_FRAME;
    }
    memcpy(pass, f->payload + off, l);
    off += l;

    if (off < f->payload_len) {
        l = f->payload[off++];
        if (l > 32 || off + l > f->payload_len) {
            return BLE_EC_BAD_FRAME;
        }
        memcpy(city, f->payload + off, l);
    }

    /* 保存设置（读-改-写）并触发连接 */
    storage_settings_t st;
    if (storage_settings_read(&st) != ESP_OK) {
        memset(&st, 0, sizeof(st));
    }
    strncpy(st.wifi_ssid, ssid, sizeof(st.wifi_ssid) - 1);
    strncpy(st.wifi_password, pass, sizeof(st.wifi_password) - 1);
    st.wifi_valid = true;
    if (city[0] != '\0') {
        strncpy(st.city, city, sizeof(st.city) - 1);
        st.city_valid = true;
    }
    if (storage_settings_write(&st) != ESP_OK) {
        return BLE_EC_WRITE_FAIL;
    }
    if (network_set_credentials(ssid, pass) != ESP_OK) {
        return BLE_EC_WRITE_FAIL;
    }
    return BLE_EC_OK;
}

static void handle_frame(const ble_frame_t *f)
{
    switch (f->cmd) {
    case BLE_CMD_GET_DEV_INFO: {
        uint8_t info[BLE_DEV_INFO_PAYLOAD_LEN];
        build_dev_info(info);
        send_resp(BLE_CMD_GET_DEV_INFO, f->seq, BLE_EC_OK, info, sizeof(info), s_ntf_xfer);
        break;
    }

    case BLE_CMD_CFG_NETWORK: {
        const uint8_t ec = handle_cfg_network(f);
        send_resp(BLE_CMD_CFG_NETWORK, f->seq, ec, NULL, 0, s_ntf_net);
        if (ec == BLE_EC_OK) {
            /* 5 秒后通过通知汇报连接结果（内部伪命令 0x00） */
            esp_timer_start_once(s_net_result_timer, 5 * 1000 * 1000);
        }
        break;
    }

    case BLE_CMD_UPLOAD_BEGIN: {
        uint8_t ec = BLE_EC_OK;
        if (f->payload_len < 6) {
            ec = BLE_EC_BAD_FRAME;
        } else {
            const uint16_t slot = rd16(f->payload);
            const uint32_t total = rd32(f->payload + 2);
            if (s_upload_handle != NULL) { /* 上一个上传未完：先清理 */
                storage_upload_abort(s_upload_handle);
                s_upload_handle = NULL;
            }
            ec = err_to_ec(storage_upload_begin(slot, total, &s_upload_handle));
            s_upload_recvd = 0;
            ESP_LOGI(TAG, "上传开始：槽位 %u，总长 %u 字节（错误码 %u）",
                     (unsigned)slot, (unsigned)total, ec);
        }
        send_resp(BLE_CMD_UPLOAD_BEGIN, f->seq, ec, NULL, 0, s_ntf_xfer);
        break;
    }

    case BLE_CMD_UPLOAD_CHUNK: {
        uint8_t ec = BLE_EC_OK;
        uint32_t offset = 0;
        if (s_upload_handle == NULL) {
            ec = BLE_EC_BAD_FRAME;
        } else if (f->payload_len < 5) {
            ec = BLE_EC_BAD_FRAME;
        } else {
            offset = rd32(f->payload);
            ec = err_to_ec(storage_upload_write(s_upload_handle, offset,
                                                f->payload + 4, f->payload_len - 4));
            if (ec == BLE_EC_OK) {
                s_upload_recvd = offset + (f->payload_len - 4);
            }
        }
        uint8_t extra[4];
        wr32(extra, s_upload_recvd);
        send_resp(BLE_CMD_UPLOAD_CHUNK, f->seq, ec, extra, sizeof(extra), s_ntf_xfer);
        break;
    }

    case BLE_CMD_UPLOAD_FINISH: {
        uint8_t ec = BLE_EC_OK;
        if (s_upload_handle == NULL) {
            ec = BLE_EC_BAD_FRAME;
        } else {
            ec = err_to_ec(storage_upload_finish(s_upload_handle));
            s_upload_handle = NULL;
            ESP_LOGI(TAG, "上传完成校验：错误码 %u（0=成功生效）", ec);
        }
        send_resp(BLE_CMD_UPLOAD_FINISH, f->seq, ec, NULL, 0, s_ntf_xfer);
        break;
    }

    case BLE_CMD_UPLOAD_ABORT: {
        uint8_t ec = BLE_EC_OK;
        if (s_upload_handle != NULL) {
            storage_upload_abort(s_upload_handle);
            s_upload_handle = NULL;
            s_upload_recvd = 0;
        }
        send_resp(BLE_CMD_UPLOAD_ABORT, f->seq, ec, NULL, 0, s_ntf_xfer);
        break;
    }

    case 0x00: { /* 内部伪命令：网络连接结果通知 */
        send_resp(BLE_CMD_CFG_NETWORK, 0,
                  network_is_connected() ? BLE_EC_OK : BLE_EC_NOT_CONNECTED,
                  NULL, 0, s_ntf_net);
        break;
    }

    default:
        ESP_LOGW(TAG, "未知命令 0x%02X", f->cmd);
        send_resp(f->cmd, f->seq, BLE_EC_BAD_FRAME, NULL, 0, s_ntf_xfer);
        break;
    }
}

/* 业务处理任务（Flash 写入/网络配置等阻塞操作在此执行） */
static void ble_work_task(void *arg)
{
    (void)arg;
    ble_frame_t f;
    for (;;) {
        if (xQueueReceive(s_frame_q, &f, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        handle_frame(&f);
    }
}

/* GATT 访问回调：读设备信息；写命令流入流缓冲并入队 */
static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    const gatt_ctx_t ctx = (gatt_ctx_t)(uintptr_t)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR && ctx == CTX_DEV_INFO) {
        uint8_t info[BLE_DEV_INFO_PAYLOAD_LEN];
        build_dev_info(info);
        if (os_mbuf_append(ctxt->om, info, sizeof(info)) != 0) {
            return BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
        (ctx == CTX_NET_CMD || ctx == CTX_XFER_CMD)) {
        /* 静态缓冲：NimBLE 主机任务栈空间有限（默认 4KB），避免大栈数组 */
        static uint8_t data[512];
        uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
        if (len > sizeof(data)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        if (ble_hs_mbuf_to_flat(ctxt->om, data, sizeof(data), &len) != 0) {
            return BLE_ATT_ERR_UNLIKELY;
        }

        ble_frame_t f;
        int r = ble_stream_feed(&s_stream, data, len, &f);
        while (r == 1) {
            if (xQueueSend(s_frame_q, &f, 0) != pdTRUE) {
                ESP_LOGW(TAG, "命令队列已满，丢弃一帧");
            }
            r = ble_stream_feed(&s_stream, NULL, 0, &f);
        }
        return 0;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static void net_result_timer_cb(void *arg)
{
    (void)arg;
    ble_frame_t f;
    memset(&f, 0, sizeof(f));
    f.cmd = 0x00; /* 内部伪命令 */
    xQueueSend(s_frame_q, &f, 0);
}

static void ble_advertise(void)
{
    struct ble_gap_adv_params adv_params;
    struct ble_hs_adv_fields fields;
    int rc;

    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (uint8_t *)s_device_name;
    fields.name_len = (uint8_t)strlen(s_device_name);
    fields.name_is_complete = 1;
    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "广播字段设置失败 rc=%d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &adv_params,
                           gap_event, NULL);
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
            ESP_LOGI(TAG, "App 已连接（句柄 %u）", (unsigned)s_conn);
        } else {
            ble_advertise();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "App 已断开（原因 0x%X）", event->disconnect.reason);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        if (s_upload_handle != NULL) {
            storage_upload_abort(s_upload_handle); /* 断连清理未完成上传 */
            s_upload_handle = NULL;
        }
        ble_advertise();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ble_advertise();
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU 协商完成：%u", event->mtu.value);
        return 0;

    default:
        return 0;
    }
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_advertise();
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
    /* 设备名：CupMat-XXXX（MAC 后两字节） */
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_BT);
    snprintf(s_device_name, sizeof(s_device_name), "CupMat-%02X%02X", mac[4], mac[5]);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS 初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    s_frame_q = xQueueCreate(4, sizeof(ble_frame_t));
    if (s_frame_q == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t targs = {
        .callback = net_result_timer_cb,
        .name = "net_result",
    };
    esp_timer_create(&targs, &s_net_result_timer);

    err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NimBLE 初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    /* 接受 App 的大 MTU 协商请求（默认 23 字节，帧载荷只能 20B 分块） */
    ble_att_set_preferred_mtu(517);

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(s_device_name);

    const int rc = ble_gatts_count_cfg(s_gatt_svcs) | ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT 服务注册失败 rc=%d", rc);
        return ESP_FAIL;
    }

    /* 查找通知特征值句柄（注册完成后有效） */
    ble_gatts_find_chr(&s_uuid_svc_xfer.u, &s_uuid_chr_xfer_ntf.u, NULL, &s_ntf_xfer);
    ble_gatts_find_chr(&s_uuid_svc_net.u, &s_uuid_chr_net_ntf.u, NULL, &s_ntf_net);

    xTaskCreate(ble_work_task, "ble_work", 8192, NULL, 4, NULL);
    nimble_port_freertos_init(host_task);

    ESP_LOGI(TAG, "蓝牙已启动：广播名 %s（MTU 上限 517）", s_device_name);
    return ESP_OK;
}