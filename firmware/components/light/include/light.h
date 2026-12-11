/*
 * 灯光服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图灯效部分）：WS2812×4 的各种灯效。
 * 支持关闭、常亮、彩虹、呼吸、星光；提醒闪烁优先，夜间按设定亮度减半。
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
void light_configure(uint8_t mode, uint8_t brightness, bool night);

#ifdef __cplusplus
}
#endif
