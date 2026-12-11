/*
 * 应用默认参数与开发板配置
 *
 * 用户参数由 storage 模块持久保存；未设置时使用这里的默认值。
 * 硬件引脚一律见 board_pins.h，不在这里重复定义。
 */
#pragma once

#include "board_pins.h"

/* 正式默认倒计时45分钟；APP_DEMO_MODE=1时未保存设置的设备使用10秒。 */
#define APP_COUNTDOWN_DEFAULT_S     (45 * 60)

/* 核心任务轮询周期（毫秒） */
#define APP_CTRL_TASK_PERIOD_MS     10

/* 放杯状态去抖：连续 N 次采样一致才确认（N × 10ms = 30ms） */
#define APP_CUP_DEBOUNCE_SAMPLES    3

/* 放杯检测后端：0 = 模拟（控制台 p/r 或 BOOT 键，无红外硬件阶段使用）
 *               1 = 红外对射实物（接好杯托对射管后改为 1） */
#define APP_CUP_BACKEND_IR          0

/* 模拟放杯用的 BOOT 键 GPIO；-1 表示不启用
 * 用途：模拟后端下按一次切换"放杯/取杯" */
#define APP_SIM_CUP_BUTTON_GPIO     BOARD_PIN_SIM_BOOT

/* ---- 五向摇杆 ADC 分档阈值（12bit 原始值） ----
 * 参考同类电阻梯设计估值，接入实物后必须重新标定：
 * 在串口终端输入 v 运行摇杆自检，依次推杆观察 raw 值再改这里。 */
#define APP_JOY_RAW_NONE_MAX   1000   /* 小于该值判为无按键 */
#define APP_JOY_RAW_UP_MAX     2252   /* 1000 ~ 2252：上 */
#define APP_JOY_RAW_SET_MAX    2595   /* 2252 ~ 2595：中键按下 */
#define APP_JOY_RAW_LEFT_MAX   2832   /* 2595 ~ 2832：左 */
#define APP_JOY_RAW_RIGHT_MAX  3000   /* 2832 ~ 3000：右；大于 3000：下 */

/* 摇杆按键采样周期（毫秒）。系统节拍已设为 1000Hz（见 sdkconfig.defaults） */
#define APP_INPUT_SAMPLE_PERIOD_MS  5

/* 摇杆按键去抖：连续 N 次分类一致才确认（N × 5ms = 80ms） */
#define APP_INPUT_DEBOUNCE_SAMPLES  16
/* ---- 网络与天气（演示/联调参数） ---- */

/* 编译期默认 WiFi 凭据：联调时填入；App 配网写入设置文件后以设置为准 */
#define APP_WIFI_SSID_DEFAULT       ""
#define APP_WIFI_PASSWORD_DEFAULT   ""

/* 默认城市（设置文件未提供时使用；Open-Meteo 地理解码支持中文城市名） */
#define APP_CITY_DEFAULT            "武汉"

/* 天气定时刷新周期（分钟）与 HTTP 超时（毫秒） */
#define APP_WEATHER_REFRESH_MIN     30
#define APP_WEATHER_HTTP_TIMEOUT_MS 10000

/* WiFi 断线重试间隔（毫秒） */
#define APP_WIFI_RETRY_INTERVAL_MS  10000

/* ---- 固件版本（设备信息应答使用，与 CMake PROJECT_VER 保持一致） ---- */
#define APP_FW_VERSION_MAJOR 0
#define APP_FW_VERSION_MINOR 6

/* Demo countdown is opt-in; persisted user settings always take precedence. */
#ifndef APP_DEMO_MODE
#define APP_DEMO_MODE 0
#endif
#define APP_ALERT_REPEAT_MS 60000u
#define APP_ALERT_MAX_PLAYS 3u
