/*
 * 公共类型定义（9 个接口头文件之一）
 *
 * 所有模块共用的枚举与类型集中在这里，避免模块之间互相包含头文件。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 整机运行状态（对应设计图核心工作流程三状态机） ---------------- */
typedef enum {
    CUP_STATE_IDLE = 0,     /* 待机：杯垫上无杯 */
    CUP_STATE_COUNTING,     /* 计时中：已放杯，倒计时进行中 */
    CUP_STATE_ALERTING,     /* 提醒中：倒计时结束，声光提醒，等待取杯 */
} cup_run_state_t;

/* ---------------- 放杯检测边沿事件 ---------------- */
typedef enum {
    CUP_EDGE_NONE = 0,
    CUP_EDGE_PLACED,        /* 检测到放杯 */
    CUP_EDGE_REMOVED,       /* 检测到取杯 */
} cup_edge_t;

/* ---------------- 五向摇杆按键事件 ---------------- */
typedef enum {
    INPUT_KEY_NONE = 0,     /* 无按键 */
    INPUT_KEY_UP,           /* 向上 */
    INPUT_KEY_DOWN,         /* 向下 */
    INPUT_KEY_LEFT,         /* 向左 */
    INPUT_KEY_RIGHT,        /* 向右 */
    INPUT_KEY_SET,          /* 中心按下 */
} input_key_t;

/* ---------------- 语音槽位编号（对应资源预算表 v1.1 的 10 条语音） ---------------- */
typedef enum {
    VOICE_SLOT_BOOT          = 1,   /* 开机提示 */
    VOICE_SLOT_CUP_PLACED    = 2,   /* 放下水杯 */
    VOICE_SLOT_TIMEOUT       = 3,   /* 倒计时到时 */
    VOICE_SLOT_CUP_REMOVED   = 4,   /* 拿起水杯 */
    VOICE_SLOT_WEATHER_SUNNY = 5,   /* 晴天提醒 */
    VOICE_SLOT_WEATHER_RAIN  = 6,   /* 雨天提醒 */
    VOICE_SLOT_WATER_TIP     = 7,   /* 通用饮水提醒 */
    VOICE_SLOT_MORNING       = 8,   /* 早晨提醒 */
    VOICE_SLOT_NOON          = 9,   /* 午间提醒 */
    VOICE_SLOT_EVENING       = 10,  /* 晚间提醒 */
} voice_slot_t;

#ifdef __cplusplus
}
#endif