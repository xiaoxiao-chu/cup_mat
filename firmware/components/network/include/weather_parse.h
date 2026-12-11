/*
 * 天气接口 JSON 解析（network 组件内部模块，基于 cJSON，可主机端单元测试）
 *
 * 数据源：Open-Meteo（免费、无需 API Key）
 *   地理编码：GET https://geocoding-api.open-meteo.com/v1/search?name=<城市>&count=1&language=zh
 *     -> {"results":[{"latitude":39.9,"longitude":116.4,"name":"Beijing"}],...}
 *   实时天气：GET https://api.open-meteo.com/v1/forecast?latitude=..&longitude=..
 *              &current=temperature_2m,weather_code&timezone=auto
 *     -> {"current":{"time":"2026-12-07T15:00","temperature_2m":3.4,"weather_code":2},...}
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "network.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 解析地理编码响应：取第一个结果的经纬度与地名。 */
esp_err_t weather_parse_geocode(const char *json, float *lat, float *lon,
                                char *name, size_t name_cap);

/** @brief 解析实时天气响应：current.temperature_2m 与 current.weather_code。 */
esp_err_t weather_parse_forecast(const char *json, weather_info_t *out);

esp_err_t weather_parse_current(const char *json, float *temp_c, uint8_t *wmo_code);

#ifdef __cplusplus
}
#endif