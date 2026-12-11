/*
 * 摇杆输入服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图"按键处理Task"）：
 *   - 周期采样五向摇杆（经 bsp_joystick 驱动）
 *   - 按 app_config.h 中的阈值完成五向分档
 *   - 去抖后生成按键事件
 * 当前事件以日志形式呈现；界面（UI 任务）接入后改为投递事件队列。
 * 注意：分档阈值是估值，接入实物后需按 v 自检的 raw 读数重新标定。
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "cup_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化摇杆输入服务（初始化 ADC 驱动） */
esp_err_t input_init(void);

/** @brief 创建按键处理任务（5ms 采样周期） */
void input_task_start(void);

/** @brief 最近一次确认的按键（供调试/界面查询） */
input_key_t input_get_last_key(void);
bool input_poll_event(input_key_t *key);

/** @brief 最近一次原始 ADC 读数（供标定阈值用） */
uint16_t input_get_last_raw(void);

#ifdef __cplusplus
}
#endif