/*
 * 天气获取实现（network 组件内部模块）
 *
 * 链路：城市名 -> Open-Meteo 地理编码（经纬度，结果缓存）-> 实时天气 -> 解析。
 * HTTP 使用 esp_http_client（HTTPS + 根证书包）。
 * 线程约束：weather_refresh 只允许串行执行（内部互斥），由 network 任务周期调用，
 *           或由控制台命令触发。
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "network.h"
#include "weather_code.h"
#include "weather_parse.h"

#include "app_config.h"
#include "storage.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "weather";

static SemaphoreHandle_t s_lock;
static weather_info_t    s_info;
static portMUX_TYPE s_info_mux = portMUX_INITIALIZER_UNLOCKED;

/* 地理编码缓存（城市不变则不重复查询） */
static bool s_geo_valid;
static float s_geo_lat;
static float s_geo_lon;
static char s_geo_city[33];

void weather_service_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
}

/* 简单 URL 编码（保留字母数字与 -_.，其余 percent 编码；支持 UTF-8 中文城市名） */
static void url_encode(const char *in, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p != '\0' && o + 4 < cap; p++) {
        const unsigned char c = *p;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out[o++] = (char)c;
        } else {
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 0x0F];
        }
    }
    out[o] = '\0';
}

/* 同步 HTTP GET，读到 buf 中（NUL 结尾）。 */
static esp_err_t http_get_text(const char *url, char *buf, size_t cap)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = APP_WEATHER_HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HTTP 打开失败：%s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return err;
    }
    esp_http_client_fetch_headers(client);
    const int status = esp_http_client_get_status_code(client);
    if (status != 200) {
        ESP_LOGW(TAG, "HTTP 状态码 %d", status);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    size_t total = 0;
    while (total < cap - 1) {
        const int r = esp_http_client_read(client, buf + total, cap - 1 - total);
        if (r < 0) { esp_http_client_cleanup(client); return ESP_FAIL; }
        if (r == 0) break;
        total += (size_t)r;
    }
    buf[total] = '\0';

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return (total > 0) ? ESP_OK : ESP_FAIL;
}

static esp_err_t geocode_city(const char *city)
{
    char enc[128];
    char url[288];
    static char body[1024];

    url_encode(city, enc, sizeof(enc));
    /* 使用 HTTP：Open-Meteo 的 HTTPS 证书已切换到 Let's Encrypt 新一代中间证书（YE2），
     * ESP-IDF v5.4.5 内置根证书包不含该链，TLS 验证失败（Certificate matched but
     * signature verification failed）。该接口为公开只读数据，HTTP 可接受；
     * 后续如需恢复 HTTPS，应升级证书包或改用该 CA 的 PEM。 */
    snprintf(url, sizeof(url),
             "http://geocoding-api.open-meteo.com/v1/search?name=%s&count=1&language=zh", enc);

    ESP_LOGI(TAG, "地理解码：%s", city);
    esp_err_t err = http_get_text(url, body, sizeof(body));
    if (err != ESP_OK) {
        return err;
    }

    char name[33];
    err = weather_parse_geocode(body, &s_geo_lat, &s_geo_lon, name, sizeof(name));
    if (err == ESP_OK) {
        s_geo_valid = true;
        strncpy(s_geo_city, city, sizeof(s_geo_city) - 1);
        ESP_LOGI(TAG, "地理编码成功：%s（%.4f, %.4f）", name, s_geo_lat, s_geo_lon);
    } else {
        ESP_LOGW(TAG, "地理解码失败：城市「%s」未找到", city);
    }
    return err;
}

esp_err_t weather_refresh(void)
{
    if (!network_is_connected()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_lock == NULL) {
        weather_service_init();
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        return ESP_ERR_INVALID_STATE; /* 上一次刷新尚未结束 */
    }

    esp_err_t err = ESP_OK;
    do {
        /* 城市：设置文件优先，回退编译期默认 */
        char city[33] = APP_CITY_DEFAULT;
        storage_settings_t st;
        if (storage_settings_read(&st) == ESP_OK && st.city_valid && st.city[0] != '\0') {
            strncpy(city, st.city, sizeof(city) - 1);
            city[sizeof(city) - 1] = '\0';
        }

        if (!s_geo_valid || strcmp(city, s_geo_city) != 0) {
            err = geocode_city(city);
            if (err != ESP_OK) {
                break;
            }
        }

        char url[512];
        static char body[4096];
        snprintf(url, sizeof(url),
                 "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                 "&current=temperature_2m,relative_humidity_2m,weather_code"
                 "&daily=temperature_2m_max,temperature_2m_min,weather_code&forecast_days=3&timezone=auto",
                 s_geo_lat, s_geo_lon);
        err = http_get_text(url, body, sizeof(body));
        if (err != ESP_OK) {
            break;
        }

        weather_info_t updated;
        err = weather_parse_forecast(body, &updated);
        if (err != ESP_OK) break;
        updated.icon_index = weather_wmo_to_icon(updated.wmo_code);
        strncpy(updated.city, city, sizeof(updated.city) - 1);
        updated.fetched_at_s = (int64_t)time(NULL);
        portENTER_CRITICAL(&s_info_mux); s_info = updated; portEXIT_CRITICAL(&s_info_mux);
        float temp = updated.temperature_c;
        uint8_t code = updated.wmo_code;
        ESP_LOGI(TAG, "天气：%s %.1f°C，%s（图标索引 %u，资源槽位 W%u）",
                 city, temp, weather_wmo_desc(code),
                 (unsigned)s_info.icon_index, (unsigned)s_info.icon_index);
    } while (0);

    xSemaphoreGive(s_lock);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "天气获取失败：%s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t weather_get(weather_info_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    portENTER_CRITICAL(&s_info_mux);
    *out = s_info;
    portEXIT_CRITICAL(&s_info_mux);
    return out->valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}

void weather_invalidate(void) {
    portENTER_CRITICAL(&s_info_mux); s_info.valid = false; portEXIT_CRITICAL(&s_info_mux);
}
