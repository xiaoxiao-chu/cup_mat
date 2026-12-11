/*
 * 核心状态机实现（纯 C，无硬件依赖）
 */
#include "control_logic.h"

void ctrl_logic_init(ctrl_logic_t *ctx, uint32_t countdown_s)
{
    ctx->state = CUP_STATE_IDLE;
    ctx->countdown_s = countdown_s;
    ctx->deadline_ms = 0;
    ctx->last_remaining_s = 0;
    ctx->alert_last_ms = 0; ctx->alert_play_count = 0;
}

void ctrl_logic_set_duration(ctrl_logic_t *ctx, uint32_t seconds)
{
    if (seconds > 0 && seconds <= 180u * 60u) ctx->countdown_s = seconds;
}

uint32_t ctrl_logic_step(ctrl_logic_t *ctx, cup_edge_t edge, uint32_t now_ms)
{
    uint32_t flags = CTRL_FLAG_NONE;

    /* ---- 1. 处理输入边沿 ---- */
    if (edge == CUP_EDGE_PLACED && ctx->state == CUP_STATE_IDLE) {
        /* 只有待机状态下的放杯才有效；计时中/提醒中的"放杯"视为干扰，忽略 */
        ctx->state = CUP_STATE_COUNTING;
        ctx->deadline_ms = now_ms + ctx->countdown_s * 1000u;
        ctx->last_remaining_s = 0;          /* 强制下一秒上报完整剩余时长 */
        flags |= CTRL_FLAG_STATE_CHANGED;
    } else if (edge == CUP_EDGE_REMOVED && ctx->state != CUP_STATE_IDLE) {
        /* 计时中提前取杯：取消本轮；提醒中取杯：停止提醒 */
        ctx->state = CUP_STATE_IDLE;
        flags |= CTRL_FLAG_STATE_CHANGED;
    }

    /* ---- 2. 计时推进 ---- */
    if (ctx->state == CUP_STATE_COUNTING) {
        if ((int32_t)(now_ms - ctx->deadline_ms) >= 0) {
            /* 有符号差值判断，天然支持 32 位时间回绕 */
            ctx->state = CUP_STATE_ALERTING;
            flags |= CTRL_FLAG_STATE_CHANGED | CTRL_FLAG_TIMEOUT;
            ctx->alert_last_ms = now_ms; ctx->alert_play_count = 1;
        } else {
            uint32_t remaining = ctrl_logic_remaining_s(ctx, now_ms);
            if (remaining != ctx->last_remaining_s) {
                ctx->last_remaining_s = remaining;
                flags |= CTRL_FLAG_REMAINING_CHANGED;
            }
        }
    }

    if (ctx->state == CUP_STATE_ALERTING && ctx->alert_play_count < 3 &&
        (uint32_t)(now_ms - ctx->alert_last_ms) >= 60000u) {
        ctx->alert_last_ms = now_ms; ++ctx->alert_play_count;
        flags |= CTRL_FLAG_REPEAT_ALERT;
    }
    return flags;
}

uint32_t ctrl_logic_remaining_s(const ctrl_logic_t *ctx, uint32_t now_ms)
{
    if (ctx->state != CUP_STATE_COUNTING) {
        return 0;
    }
    uint32_t left_ms = ctx->deadline_ms - now_ms;   /* 无符号减法天然支持回绕 */
    if ((int32_t)(now_ms - ctx->deadline_ms) >= 0) {
        return 0;
    }
    return (left_ms + 999u) / 1000u;                /* 向上取整 */
}