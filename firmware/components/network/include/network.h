/*
 * 网络服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图"Wi-Fi／蓝牙服务"）：Wi-Fi 连接、时间同步、天气获取、
 * 蓝牙资源更新请求。
 * 当前为占位实现：ESP32 内置 Wi-Fi 与协议栈待接入。
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化网络服务（占位） */
esp_err_t network_init(void);

/** @brief 当前是否已联网（占位：恒为 false） */
bool network_is_connected(void);

#ifdef __cplusplus
}
#endif