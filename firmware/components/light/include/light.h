/*
 * 灯光服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图灯效部分）：WS2812×4 的各种灯效。
 * 当前为占位实现：若 app_config.h 中配置了 APP_ALERT_LED_GPIO，则用普通 LED
 * 慢闪代替提醒灯效；否则只在状态切换时打印日志。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化灯光服务 */
esp_err_t light_init(void);

/** @brief 开启/关闭提醒灯效（进入提醒中/离开提醒中时调用） */
void light_alert_set(bool on);

/** @brief 周期调用（10ms 一次即可），驱动闪烁效果 */
void light_tick(uint32_t now_ms);

#ifdef __cplusplus
}
#endif