/*
 * esp_err.h 主机端替身（仅供 test/host 下的单元测试编译使用）
 *
 * 真实 ESP-IDF 头文件位于 esp_err.h，这里只提供测试用到的错误码定义，
 * 数值与 ESP-IDF 保持一致。
 */
#pragma once

typedef int esp_err_t;

#define ESP_OK                   0
#define ESP_FAIL                 -1

#define ESP_ERR_NO_MEM           0x101
#define ESP_ERR_INVALID_ARG      0x102
#define ESP_ERR_INVALID_STATE    0x103
#define ESP_ERR_INVALID_SIZE     0x104
#define ESP_ERR_NOT_FOUND        0x105
#define ESP_ERR_NOT_SUPPORTED    0x106
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_INVALID_CRC      0x109

static inline const char *esp_err_to_name(int err)
{
    (void)err;
    return "err";
}