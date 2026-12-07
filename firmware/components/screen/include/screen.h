/*
 * 界面服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图 UI 绘制 Task）：维护页面、刷新状态/剩余时间/天气等显示内容。
 * 当前为占位实现：NV3007 屏幕驱动与 LVGL 移植待接入。
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "cup_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化界面服务（占位：屏幕 SPI + LVGL 待接入） */
esp_err_t screen_init(void);

/** @brief 通知界面：状态与剩余秒数发生变化 */
void screen_update_state(cup_run_state_t state, uint32_t remaining_s);

#ifdef __cplusplus
}
#endif