/*
 * 存储服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图 FatFs 部分）：外部 Flash 上的资源文件管理、设置读写、
 * 资源槽位表。
 * 当前为占位实现：W25Q64（外部 8MB Flash）+ FatFs 待接入。
 */
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化存储服务（占位：W25Q64 + FatFs 待接入） */
esp_err_t storage_init(void);

/** @brief 读取用户设置的倒计时时长（秒）。占位实现返回默认值。 */
esp_err_t storage_read_countdown_s(unsigned *out_s);

#ifdef __cplusplus
}
#endif