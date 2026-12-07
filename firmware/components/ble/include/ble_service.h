/*
 * 蓝牙服务（服务层，9 个接口头文件之一）
 *
 * 职责：BLE GATT 设备（设备信息 / 网络配置 / 资源传输），帧协议见 ble_proto.h。
 * 协议与 UUID 分配为 v0.1 草案，待与 App 端联调后冻结。
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化蓝牙服务（NimBLE、GATT 注册、广播）。幂等。 */
esp_err_t ble_service_init(void);

/** @brief App 是否已连接 */
bool ble_is_connected(void);

#ifdef __cplusplus
}
#endif