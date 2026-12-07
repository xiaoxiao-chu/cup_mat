/*
 * 放杯检测服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图"检测与提醒处理Task"的检测部分）：
 *   - 周期轮询放杯传感器的原始状态
 *   - 完成去抖（连续 N 次采样一致才确认状态变化）
 *   - 只在状态稳定变化时向上层返回边沿事件
 *
 * 当前后端：模拟（调试控制台 p/r 命令，或板上 BOOT 键切换）。
 * 实物板接入红外对射后，只需替换 cup.c 中的"原始状态读取"与去抖参数，
 * control 任务与其它模块无需改动。
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "cup_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化放杯检测服务 */
esp_err_t cup_service_init(void);

/** @brief 轮询一次放杯状态（建议 10ms 一次）。
 *         内部完成去抖；仅在状态稳定变化后返回边沿事件，否则返回 CUP_EDGE_NONE。 */
cup_edge_t cup_service_poll(void);

/** @brief 查询当前（已去抖）杯垫上是否有水杯 */
bool cup_service_present(void);

/** @brief 模拟后端：设置"杯垫上有/无水杯"（调试用，实物外设接入后可删除） */
void cup_service_sim_set(bool present);

#ifdef __cplusplus
}
#endif