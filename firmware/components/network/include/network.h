/*
 * 网络服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图联网天气部分）：
 *   - Wi-Fi STA 连接管理（凭据优先来自设置文件，App 配网写入；回退编译期默认值）；
 *   - SNTP 对时（ntp.aliyun.com / cn.pool.ntp.org）；
 *   - 天气获取（Open-Meteo，免费无需 Key）：城市 -> 地理编码 -> 实时天气，
 *     结果按周期刷新并缓存，供界面显示与（规划中）语音播报使用。
 *
 * 无凭据 / 无网络时不阻塞系统：服务保持"未连接"状态，其余功能不受影响。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char date[11];
    float low_c, high_c;
    uint8_t wmo_code;
} weather_day_t;

/* 天气信息（WMO 代码 -> 图标索引的映射见 weather_code.h） */
typedef struct {
    bool     valid;
    float    temperature_c;
    float    humidity_percent;
    bool     humidity_valid;
    unsigned day_count;
    weather_day_t days[3];
    uint8_t  wmo_code;
    uint8_t  icon_index;   /* 0~39，对应资源槽位 W0~W39（ID 21~60） */
    char     city[33];
    int64_t  fetched_at_s; /* 获取时刻（UNIX 秒；时间未同步时为 0） */
} weather_info_t;

/* 网络服务综合状态（调试/自检用） */
typedef struct {
    bool creds_configured; /* 是否配置了 WiFi 凭据 */
    bool wifi_connected;
    bool time_valid;       /* SNTP 是否已同步 */
    bool weather_valid;
    weather_info_t weather;
} network_status_t;

/** @brief 初始化网络服务（凭据加载、Wi-Fi 启动、SNTP 与天气任务）。幂等。 */
esp_err_t network_init(void);

/** @brief Wi-Fi 是否已连接（已获得 IP） */
bool network_is_connected(void);

/** @brief 系统时间是否已由 SNTP 同步（粗略判断：大于 2023 年） */
bool network_time_valid(void);

/** @brief 当前连接 IP 字符串（未连接返回空串） */
const char *network_get_ip(void);

/** @brief 当前 WiFi SSID（未配置返回空串） */
const char *network_get_ssid(void);

/** @brief 设置 WiFi 凭据并立即尝试连接（App 配网接口）。 */
esp_err_t network_set_credentials(const char *ssid, const char *password);

/** @brief 同步刷新天气（需 Wi-Fi 已连接；阻塞 1~10 秒）。 */
esp_err_t weather_refresh(void);

/** @brief 读取天气缓存。未获取过返回 ESP_ERR_NOT_FOUND。 */
esp_err_t weather_get(weather_info_t *out);
void weather_invalidate(void);

/** @brief 读取网络服务综合状态。 */
void network_get_status(network_status_t *out);

#ifdef __cplusplus
}
#endif