/*
 * 网络服务实现（WiFi STA + SNTP + 天气任务）
 *
 * 线程模型：
 *   - Wi-Fi 事件回调只做状态标记与 SNTP 启动，不做阻塞操作；
 *   - network 任务（周期 5 秒）负责断线重连与天气周期刷新（HTTP 在此上下文执行，
 *     任务栈 12KB 以容纳 TLS 握手）；
 *   - 控制台命令触发的 weather_refresh 与任务调用互斥（weather.c 内部锁）。
 */
#include "network.h"

#include <string.h>
#include <time.h>
#include <stdlib.h>

#include "app_config.h"
#include "storage.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

extern void weather_service_init(void); /* weather.c 内部初始化（创建互斥量） */

static const char *TAG = "network";

static volatile bool s_wifi_connected;
static bool s_creds_configured;
static char s_ssid[33];
static char s_password[65];
static bool s_sntp_started;
static char s_ip_str[16] = "";

/* 时间有效性的粗略判断：大于 2023-01-01 */
#define NET_TIME_VALID_EPOCH 1672531200

bool network_is_connected(void)
{
    return s_wifi_connected;
}

bool network_time_valid(void)
{
    return time(NULL) > NET_TIME_VALID_EPOCH;
}

const char *network_get_ip(void)
{
    return s_ip_str;
}

const char *network_get_ssid(void)
{
    return s_creds_configured ? s_ssid : "";
}

static void start_sntp(void)
{
    if (s_sntp_started) {
        return;
    }
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "cn.pool.ntp.org");
    esp_sntp_init();
    s_sntp_started = true;
    ESP_LOGI(TAG, "SNTP 对时已启动（ntp.aliyun.com / cn.pool.ntp.org）");
}

static void network_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "WiFi STA 已启动");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_wifi_connected) {
            ESP_LOGW(TAG, "WiFi 断开");
        }
        s_wifi_connected = false;
        s_ip_str[0] = '\0';
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        esp_ip4addr_ntoa(&e->ip_info.ip, s_ip_str, sizeof(s_ip_str));
        ESP_LOGI(TAG, "WiFi 已连接，IP: %s", s_ip_str);
        s_wifi_connected = true;
        start_sntp();
    }
}

/* 凭据加载：设置文件优先，回退编译期默认值 */
static void load_credentials(void)
{
    storage_settings_t st;
    if (storage_settings_read(&st) == ESP_OK && st.wifi_valid && st.wifi_ssid[0] != '\0') {
        strncpy(s_ssid, st.wifi_ssid, sizeof(s_ssid) - 1);
        strncpy(s_password, st.wifi_password, sizeof(s_password) - 1);
        s_creds_configured = true;
        ESP_LOGI(TAG, "WiFi 凭据来自设置文件（SSID: %s）", s_ssid);
        return;
    }
    if (APP_WIFI_SSID_DEFAULT[0] != '\0') {
        strncpy(s_ssid, APP_WIFI_SSID_DEFAULT, sizeof(s_ssid) - 1);
        strncpy(s_password, APP_WIFI_PASSWORD_DEFAULT, sizeof(s_password) - 1);
        s_creds_configured = true;
        ESP_LOGI(TAG, "WiFi 凭据来自编译期默认值（SSID: %s）", s_ssid);
        return;
    }
    s_creds_configured = false;
    ESP_LOGI(TAG, "未配置 WiFi 凭据（设置文件与 app_config 均为空），网络功能关闭");
}

/* 周期任务：断线重连 + 天气刷新 */
static void network_task(void *arg)
{
    (void)arg;
    int64_t last_retry_ms = -APP_WIFI_RETRY_INTERVAL_MS;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        const int64_t now_ms = esp_timer_get_time() / 1000;

        if (s_creds_configured && !s_wifi_connected &&
            (now_ms - last_retry_ms) >= APP_WIFI_RETRY_INTERVAL_MS) {
            ESP_LOGI(TAG, "尝试连接 WiFi（%s）……", s_ssid);
            esp_wifi_connect();
            last_retry_ms = now_ms;
        }

        if (s_wifi_connected && network_time_valid()) {
            weather_info_t wi;
            bool need = (weather_get(&wi) != ESP_OK);
            if (!need && wi.fetched_at_s > 0) {
                const time_t now = time(NULL);
                need = (now - (time_t)wi.fetched_at_s) >= (time_t)APP_WEATHER_REFRESH_MIN * 60;
            }
            if (need) {
                weather_refresh();
            }
        }
    }
}

esp_err_t network_init(void)
{
    weather_service_init();
    load_credentials();

    /* WiFi 协议栈始终初始化：无凭据时处于"待配网"状态，
     * BLE 配网（set_wifi）正是无凭据时的入口，不能跳过栈初始化。 */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS 空间不足/版本变更，重新格式化");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS 初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_cfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        network_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        network_event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    setenv("TZ", "CST-8", 1); tzset();

    if (s_creds_configured) {
        wifi_config_t wc = {0};
        strncpy((char *)wc.sta.ssid, s_ssid, sizeof(wc.sta.ssid) - 1);
        strncpy((char *)wc.sta.password, s_password, sizeof(wc.sta.password) - 1);
        wc.sta.threshold.authmode = WIFI_AUTH_OPEN; /* 开放/加密热点均可 */
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    }
    ESP_ERROR_CHECK(esp_wifi_start());

    xTaskCreate(network_task, "network", 12288, NULL, 3, NULL);
    if (s_creds_configured) {
        ESP_LOGI(TAG, "WiFi STA 已启动（SSID: %s），等待连接……", s_ssid);
    } else {
        ESP_LOGI(TAG, "WiFi 栈已就绪（无凭据），等待 App 蓝牙配网……");
    }
    return ESP_OK;
}

esp_err_t network_set_credentials(const char *ssid, const char *password)
{
    if (ssid == NULL || password == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    strncpy(s_ssid, ssid, sizeof(s_ssid) - 1);
    s_ssid[sizeof(s_ssid) - 1] = '\0';
    strncpy(s_password, password, sizeof(s_password) - 1);
    s_password[sizeof(s_password) - 1] = '\0';
    s_creds_configured = s_ssid[0] != '\0';
    s_wifi_connected = false;
    esp_wifi_disconnect();
    if (!s_creds_configured) return ESP_OK;

    wifi_config_t wc = {0};
    strncpy((char *)wc.sta.ssid, s_ssid, sizeof(wc.sta.ssid) - 1);
    strncpy((char *)wc.sta.password, s_password, sizeof(wc.sta.password) - 1);
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;

    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err == ESP_OK) {
        s_wifi_connected = false;
        esp_wifi_connect();    /* 立即发起连接（配网路径不等任务轮询） */
        ESP_LOGI(TAG, "WiFi 凭据已更新（SSID: %s），立即尝试连接", s_ssid);
    } else {
        ESP_LOGE(TAG, "WiFi 配置设置失败：%s", esp_err_to_name(err));
    }
    return err;
}

void network_get_status(network_status_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->creds_configured = s_creds_configured;
    out->wifi_connected = s_wifi_connected;
    out->time_valid = network_time_valid();
    if (weather_get(&out->weather) == ESP_OK) {
        out->weather_valid = true;
    }
}