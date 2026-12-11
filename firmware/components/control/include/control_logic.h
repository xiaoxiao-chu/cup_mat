/*
 * 核心状态机（纯 C，不依赖 ESP-IDF，可在 PC 上直接编译做单元测试）
 *
 * 状态转移（与设计图核心工作流程一致）：
 *   待机   --放杯-->       计时中（开始倒计时）
 *   计时中 --倒计时结束--> 提醒中（触发声光提醒）
 *   计时中 --提前取杯-->   待机（取消本轮计时）
 *   提醒中 --取杯-->       待机（停止提醒）
 *
 * 时间参数一律使用毫秒时间戳，允许 32 位回绕（约 49 天）。
 */
#pragma once

#include <stdint.h>

#include "cup_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    cup_run_state_t state;          /* 当前状态 */
    uint32_t countdown_s;           /* 配置的倒计时时长（秒） */
    uint32_t deadline_ms;           /* 计时截止时刻（毫秒，允许回绕） */
    uint32_t alert_last_ms;
    unsigned alert_play_count;
    uint32_t last_remaining_s;      /* 上次上报的剩余整秒数（避免重复上报） */
} ctrl_logic_t;

/* ctrl_logic_step 返回的标志位 */
enum {
    CTRL_FLAG_NONE              = 0,
    CTRL_FLAG_STATE_CHANGED     = 1u << 0, /* 状态发生迁移 */
    CTRL_FLAG_REMAINING_CHANGED = 1u << 1, /* 剩余整秒数变化（每秒一次） */
    CTRL_FLAG_REPEAT_ALERT      = 1u << 3,
    CTRL_FLAG_TIMEOUT           = 1u << 2, /* 本次迁移由倒计时结束触发 */
};

/** @brief 初始化状态机（初始为待机） */
void ctrl_logic_init(ctrl_logic_t *ctx, uint32_t countdown_s);
/* Changes the configured duration without moving an active round's deadline. */
void ctrl_logic_set_duration(ctrl_logic_t *ctx, uint32_t countdown_s);

/** @brief 推进一步状态机。
 *  @param edge   本次轮询产生的放/取杯边沿事件（无事件传 CUP_EDGE_NONE）
 *  @param now_ms 当前毫秒时间戳
 *  @return CTRL_FLAG_* 位组合
 */
uint32_t ctrl_logic_step(ctrl_logic_t *ctx, cup_edge_t edge, uint32_t now_ms);

/** @brief 查询剩余秒数（计时中返回向上取整的剩余整秒；其它状态返回 0） */
uint32_t ctrl_logic_remaining_s(const ctrl_logic_t *ctx, uint32_t now_ms);

#ifdef __cplusplus
}
#endif