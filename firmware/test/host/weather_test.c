/*
 * 天气模块主机端单元测试（WMO 映射 + Open-Meteo JSON 解析，无需硬件）
 *
 * 编译运行（在 firmware 目录下）：
 *   gcc -std=gnu11 -Wall -Wextra \
 *       -I test/host/mock -I components/network/include \
 *       $IDF/components/json/cJSON/cJSON.c \
 *       components/network/weather_code.c components/network/weather_parse.c \
 *       test/host/weather_test.c -o build_host_weather_test && ./build_host_weather_test
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "weather_code.h"
#include "weather_parse.h"

static int g_fail_count = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL @ line %d: %s\n", __LINE__, #cond);            \
            g_fail_count++;                                             \
        }                                                               \
    } while (0)

/* 1. WMO 代码 -> 图标索引映射 */
static void test_wmo_mapping(void)
{
    printf("[1] WMO 图标映射\n");
    CHECK(weather_wmo_to_icon(0) == 0);    /* 晴 */
    CHECK(weather_wmo_to_icon(2) == 2);    /* 多云 */
    CHECK(weather_wmo_to_icon(3) == 3);    /* 阴 */
    CHECK(weather_wmo_to_icon(45) == 4);   /* 雾 */
    CHECK(weather_wmo_to_icon(53) == 5);   /* 毛毛雨 */
    CHECK(weather_wmo_to_icon(61) == 6);   /* 小雨 */
    CHECK(weather_wmo_to_icon(65) == 8);   /* 大雨 */
    CHECK(weather_wmo_to_icon(66) == 9);   /* 冻雨 */
    CHECK(weather_wmo_to_icon(73) == 11);  /* 中雪 */
    CHECK(weather_wmo_to_icon(75) == 12);  /* 大雪 */
    CHECK(weather_wmo_to_icon(80) == 14);  /* 阵雨 */
    CHECK(weather_wmo_to_icon(86) == 16);  /* 阵雪 */
    CHECK(weather_wmo_to_icon(95) == 17);  /* 雷阵雨 */
    CHECK(weather_wmo_to_icon(96) == 18);  /* 雷阵雨伴冰雹 */
    CHECK(weather_wmo_to_icon(250) == 2);  /* 未知兜底多云 */

    for (int code = 0; code <= 99; code++) {
        const uint8_t icon = weather_wmo_to_icon((uint8_t)code);
        CHECK(icon < 40); /* 必须在 40 个图标范围内（槽位 W0~W39） */
        CHECK(weather_wmo_desc((uint8_t)code) != NULL);
    }
}

/* 2. 地理编码响应解析（真实格式样例） */
static void test_parse_geocode(void)
{
    printf("[2] 地理编码解析\n");
    /* Open-Meteo geocoding 真实响应节选 */
    const char *json =
        "{\"results\":[{\"id\":1816670,\"name\":\"Beijing\",\"latitude\":39.9075,"
        "\"longitude\":116.39723,\"country\":\"China\",\"admin1\":\"Beijing\"}],"
        "\"generationtime_ms\":0.9}";

    float lat = 0, lon = 0;
    char name[33] = {0};
    CHECK(weather_parse_geocode(json, &lat, &lon, name, sizeof(name)) == ESP_OK);
    CHECK(lat > 39.9f && lat < 39.91f);
    CHECK(lon > 116.39f && lon < 116.40f);
    CHECK(strcmp(name, "Beijing") == 0);

    /* 无结果 */
    const char *empty = "{\"generationtime_ms\":0.5}";
    CHECK(weather_parse_geocode(empty, &lat, &lon, name, sizeof(name)) != ESP_OK);

    /* 空 results 数组 */
    const char *empty2 = "{\"results\":[]}";
    CHECK(weather_parse_geocode(empty2, &lat, &lon, name, sizeof(name)) != ESP_OK);

    /* 非法 JSON */
    CHECK(weather_parse_geocode("not a json", &lat, &lon, name, sizeof(name)) != ESP_OK);
    CHECK(weather_parse_geocode(NULL, &lat, &lon, name, sizeof(name)) == ESP_ERR_INVALID_ARG);
}

/* 3. 实时天气响应解析（真实格式样例） */
static void test_parse_current(void)
{
    printf("[3] 实时天气解析\n");
    const char *json =
        "{\"latitude\":39.875,\"longitude\":116.375,\"utc_offset_seconds\":28800,"
        "\"timezone\":\"Asia/Shanghai\",\"current_units\":{\"temperature_2m\":\"°C\","
        "\"weather_code\":\"wmo code\"},\"current\":{\"time\":\"2026-12-07T15:00\","
        "\"interval\":900,\"temperature_2m\":4.2,\"weather_code\":3}}";

    float temp = 0;
    uint8_t code = 0;
    CHECK(weather_parse_current(json, &temp, &code) == ESP_OK);
    CHECK(temp > 4.1f && temp < 4.3f);
    CHECK(code == 3);

    /* 缺 current 字段 */
    const char *bad = "{\"latitude\":39.875}";
    CHECK(weather_parse_current(bad, &temp, &code) != ESP_OK);

    /* 非法 JSON */
    CHECK(weather_parse_current("{}", &temp, &code) != ESP_OK);
    CHECK(weather_parse_current(NULL, &temp, &code) == ESP_ERR_INVALID_ARG);
}

int main(void)
{
    printf("== 天气模块主机端测试 ==\n");
    test_wmo_mapping();
    test_parse_geocode();
    test_parse_current();

    if (g_fail_count == 0) {
        printf("ALL PASS\n");
        return 0;
    }
    printf("%d 项失败\n", g_fail_count);
    return 1;
}