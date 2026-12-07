/*
 * 核心控制任务（应用层，9 个接口头文件之一）
 *
 * 对应设计图中的"检测与提醒处理 Task"：
 *   - 每 10ms 轮询一次放杯检测服务
 *   - 驱动核心状态机（control_logic，纯 C 可单测）
 *   - 状态变化时协调语音、灯效、界面（当前后三者均为占位实现）
 */
#pragma once

#include <stdint.h>

#include "cup_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 创建核心任务（"检测与提醒处理 Task"） */
void control_task_start(void);

/** @brief 读取当前状态与剩余秒数快照（供控制台/界面查询） */
void control_get_snapshot(cup_run_state_t *state, uint32_t *remaining_s);

/** @brief 状态枚举转中文名（日志用） */
const char *control_state_name(cup_run_state_t state);

#ifdef __cplusplus
}
#endif