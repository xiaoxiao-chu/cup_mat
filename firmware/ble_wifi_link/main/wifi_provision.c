#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "wifi_provision.h"

#define GOT_IP_BIT BIT0
#define FAILED_BIT BIT1
#define STOPPED_BIT BIT2
#define STARTED_BIT BIT3

typedef struct {
    char ssid[33];
    char password[64];
    uint32_t session;
} wifi_job_t;

static const char *TAG = "coaster_wifi";
static QueueHandle_t jobs;
static SemaphoreHandle_t slot;
static EventGroupHandle_t events;
static wifi_provision_notify_t notify_status;
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
static wifi_provision_state_t state;
static int disconnect_reason;
static bool started;

wifi_provision_state_t wifi_provision_state(void)
{
    portENTER_CRITICAL(&state_lock);
    wifi_provision_state_t snapshot = state;
    portEXIT_CRITICAL(&state_lock);
    return snapshot;
}

/* 回调只更新快照和唤醒任务，连接、重试及保存均由配网任务串行处理。 */
static void on_network_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        xEventGroupSetBits(events, STARTED_BIT);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
        xEventGroupSetBits(events, STOPPED_BIT);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *event = data;
        portENTER_CRITICAL(&state_lock);
        state.connected = false;
        state.ip[0] = '\0';
        disconnect_reason = event->reason;
        portEXIT_CRITICAL(&state_lock);
        ESP_LOGW(TAG, "Wi-Fi disconnected reason=%u", event->reason);
        xEventGroupClearBits(events, GOT_IP_BIT);
        xEventGroupSetBits(events, FAILED_BIT);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = data;
        char ip[16] = {0};
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&event->ip_info.ip));
        portENTER_CRITICAL(&state_lock);
        state.connected = true;
        memcpy(state.ip, ip, sizeof(state.ip));
        portEXIT_CRITICAL(&state_lock);
        ESP_LOGI(TAG, "Wi-Fi connected, IPv4=%s", ip);
        xEventGroupSetBits(events, GOT_IP_BIT);
    }
}

static void publish(const wifi_job_t *job, const char *stage, int error, const char *message)
{
    wifi_provision_state_t current = wifi_provision_state();
    if (job->session != 0) {
        notify_status(job->session, stage, job->ssid, current.ip, error, message);
    }
}

static esp_err_t stop_station(void)
{
    if (!started) {
        return ESP_OK;
    }
    xEventGroupClearBits(events, STOPPED_BIT);
    esp_err_t result = esp_wifi_stop();
    if (result != ESP_OK) {
        return result;
    }
    started = false;
    /* 等待停止事件，隔离上一轮的断开和获取 IP 事件。 */
    EventBits_t bits = xEventGroupWaitBits(events, STOPPED_BIT, pdTRUE, pdFALSE, pdMS_TO_TICKS(1500));
    portENTER_CRITICAL(&state_lock);
    state.connected = false;
    state.ip[0] = '\0';
    portEXIT_CRITICAL(&state_lock);
    return (bits & STOPPED_BIT) ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t save_credentials(const wifi_job_t *job)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open("coaster_wifi", NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        /* 连接成功后再提交一个完整配置块，失败的密码不会覆盖上次可用配置。 */
        wifi_job_t saved = *job;
        saved.session = 0;
        result = nvs_set_blob(handle, "station", &saved, sizeof(saved));
        if (result == ESP_OK) {
            result = nvs_commit(handle);
        }
        nvs_close(handle);
        memset(&saved, 0, sizeof(saved));
    }
    return result;
}

static esp_err_t connect_station(const wifi_job_t *job)
{
    esp_err_t result = stop_station();
    if (result != ESP_OK) {
        return result;
    }
    xEventGroupClearBits(events, GOT_IP_BIT | FAILED_BIT | STARTED_BIT);
    portENTER_CRITICAL(&state_lock);
    memset(&state, 0, sizeof(state));
    memcpy(state.ssid, job->ssid, sizeof(state.ssid));
    disconnect_reason = 0;
    portEXIT_CRITICAL(&state_lock);

    wifi_config_t config = {0};
    memcpy(config.sta.ssid, job->ssid, strlen(job->ssid));
    memcpy(config.sta.password, job->password, strlen(job->password));
    config.sta.threshold.authmode = job->password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    config.sta.pmf_cfg.required = false;
    config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    result = esp_wifi_set_config(WIFI_IF_STA, &config);
    memset(&config, 0, sizeof(config));
    if (result != ESP_OK) {
        return result;
    }
    result = esp_wifi_start();
    if (result != ESP_OK) {
        return result;
    }
    started = true;
    EventBits_t bits = xEventGroupWaitBits(events, STARTED_BIT, pdTRUE, pdFALSE, pdMS_TO_TICKS(1500));
    if (!(bits & STARTED_BIT)) {
        return ESP_ERR_TIMEOUT;
    }

    /* App 最多等待 20 秒，两次连接尝试控制在约 14 秒内，给反馈和保存留出时间。 */
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        xEventGroupClearBits(events, GOT_IP_BIT | FAILED_BIT);
        result = esp_wifi_connect();
        if (result != ESP_OK) {
            return result;
        }
        bits = xEventGroupWaitBits(events, GOT_IP_BIT | FAILED_BIT, pdTRUE, pdFALSE, pdMS_TO_TICKS(6500));
        if ((bits & GOT_IP_BIT) && wifi_provision_state().connected) {
            return ESP_OK;
        }
        /* 未收到明确失败时不重复 connect，避免与仍在进行的认证或 DHCP 冲突。 */
        if (!(bits & FAILED_BIT)) {
            return ESP_ERR_TIMEOUT;
        }
    }
    return ESP_FAIL;
}

static void provisioning_task(void *arg)
{
    (void)arg;
    wifi_job_t job;
    while (xQueueReceive(jobs, &job, portMAX_DELAY) == pdTRUE) {
        publish(&job, "accepted", 0, "Credentials received");
        publish(&job, "connecting", 0, "Connecting to 2.4 GHz Wi-Fi");
        esp_err_t result = connect_station(&job);
        if (result == ESP_OK) {
            publish(&job, "connected", 0, "IPv4 acquired");
            result = save_credentials(&job);
            if (result == ESP_OK) {
                ESP_LOGI(TAG, "Wi-Fi credentials saved");
                publish(&job, "saved", 0, "Wi-Fi connected and saved");
            } else {
                publish(&job, "failed", result, "已连接网络，但配置保存失败，请重试");
            }
        } else {
            portENTER_CRITICAL(&state_lock);
            int reason = disconnect_reason;
            portEXIT_CRITICAL(&state_lock);
            stop_station();
            const char *message = result == ESP_ERR_TIMEOUT
                ? "连接或获取 IP 超时，请检查路由器和信号后重试"
                : "连接失败，请检查 2.4GHz 网络名称和密码";
            publish(&job, "failed", reason ? reason : result, message);
        }
        memset(&job, 0, sizeof(job));
        xSemaphoreGive(slot);
    }
}

esp_err_t wifi_provision_submit(const char *ssid, const char *password, uint32_t session)
{
    size_t ssid_length = strlen(ssid);
    size_t password_length = strlen(password);
    if (ssid_length == 0 || ssid_length > 32 || password_length > 63 ||
        (password_length != 0 && password_length < 8)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(slot, 0) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_job_t job = {.session = session};
    memcpy(job.ssid, ssid, ssid_length);
    memcpy(job.password, password, password_length);
    BaseType_t queued = xQueueSend(jobs, &job, 0);
    memset(&job, 0, sizeof(job));
    if (queued != pdTRUE) {
        xSemaphoreGive(slot);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t wifi_provision_init(wifi_provision_notify_t notify)
{
    notify_status = notify;
    jobs = xQueueCreate(1, sizeof(wifi_job_t));
    events = xEventGroupCreate();
    slot = xSemaphoreCreateBinary();
    if (!jobs || !events || !slot) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(slot);
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "Network initialization failed");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "Event loop initialization failed");
    if (!esp_netif_create_default_wifi_sta()) {
        return ESP_ERR_NO_MEM;
    }
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&config), TAG, "Wi-Fi initialization failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_network_event, NULL), TAG, "Wi-Fi events unavailable");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_network_event, NULL), TAG, "IP events unavailable");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "Wi-Fi storage setup failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "Wi-Fi station setup failed");
    if (xTaskCreate(provisioning_task, "wifi_provision", 6144, NULL, 4, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    /* 重启只读取本模块的配置，不触碰原固件其他命名空间中的数据。 */
    nvs_handle_t handle;
    if (nvs_open("coaster_wifi", NVS_READONLY, &handle) == ESP_OK) {
        wifi_job_t saved = {0};
        size_t length = sizeof(saved);
        esp_err_t result = nvs_get_blob(handle, "station", &saved, &length);
        nvs_close(handle);
        if (result == ESP_OK && length == sizeof(saved) &&
            memchr(saved.ssid, '\0', sizeof(saved.ssid)) &&
            memchr(saved.password, '\0', sizeof(saved.password))) {
            wifi_provision_submit(saved.ssid, saved.password, 0);
        }
        memset(&saved, 0, sizeof(saved));
    }
    ESP_LOGI(TAG, "Wi-Fi provisioning ready; send credentials through BLE");
    return ESP_OK;
}
