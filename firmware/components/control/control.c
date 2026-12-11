/*
 * 核心控制任务实现（ESP-IDF 侧封装）
 *
 * 本文件只做三件事：轮询输入、驱动状态机、把状态变化分发到语音/灯效/界面。
 * 状态机本体在 control_logic.c（纯 C），因此可以脱离硬件做单元测试。
 */
#include "control.h"
#include <time.h>

#include "control_logic.h"
#include "cup.h"
#include "light.h"
#include "voice.h"
#include "storage.h"
#include "network.h"
#include "screen.h"
#include "app_config.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "control";

static ctrl_logic_t s_logic;
static portMUX_TYPE s_snapshot_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile cup_run_state_t s_state_pub = CUP_STATE_IDLE;
static volatile uint32_t s_remaining_pub = 0;

/* 天气播报状态：天气类别变化（且不在提醒中）时播报晴/雨语音 */
static int      s_last_weather_cls = -1;   /* -1 未知，0 晴，1 雨，2 其它（不播报） */
static int64_t  s_last_weather_fetch = -1;

/* WMO 代码归类：0/1 晴 -> 晴天语音；降水类 -> 雨天语音；其余不播报 */
static int weather_classify(uint8_t wmo)
{
    if (wmo <= 1) {
        return 0;
    }
    if ((wmo >= 51 && wmo <= 67) || (wmo >= 80 && wmo <= 82) || wmo >= 95) {
        return 1;
    }
    return 2;
}

const char *control_state_name(cup_run_state_t state)
{
    switch (state) {
    case CUP_STATE_IDLE:     return "待机";
    case CUP_STATE_COUNTING: return "计时中";
    case CUP_STATE_ALERTING: return "提醒中";
    default:                 return "未知";
    }
}

void control_get_snapshot(cup_run_state_t *state, uint32_t *remaining_s)
{
    portENTER_CRITICAL(&s_snapshot_mux);
    if (state != NULL) {
        *state = s_state_pub;
    }
    if (remaining_s != NULL) {
        *remaining_s = s_remaining_pub;
    }
    portEXIT_CRITICAL(&s_snapshot_mux);
}

static void control_task(void *arg)
{
    (void)arg;

    /* 倒计时时长：优先用户设置（设置未提供/存储不可用时保持默认值） */
    unsigned countdown_s = APP_COUNTDOWN_DEFAULT_S;
    storage_read_countdown_s(&countdown_s);
    ctrl_logic_init(&s_logic, countdown_s);
    s_state_pub = CUP_STATE_IDLE;
    s_remaining_pub = countdown_s;

    ESP_LOGI(TAG, "核心任务启动：倒计时 %u 秒，轮询周期 %d ms",
             countdown_s, APP_CTRL_TASK_PERIOD_MS);

    int last_greeting_day = -1, last_greeting_period = -1;
    while (true) {
        cup_edge_t edge = cup_service_poll();
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (edge == CUP_EDGE_PLACED && s_logic.state == CUP_STATE_IDLE) {
            unsigned next_seconds; storage_read_countdown_s(&next_seconds);
            ctrl_logic_set_duration(&s_logic, next_seconds); /* only the next round changes */
        }
        uint32_t flags = ctrl_logic_step(&s_logic, edge, now_ms);
        portENTER_CRITICAL(&s_snapshot_mux);
        s_state_pub = s_logic.state;
        s_remaining_pub = ctrl_logic_remaining_s(&s_logic, now_ms);
        portEXIT_CRITICAL(&s_snapshot_mux);

        if (flags & CTRL_FLAG_STATE_CHANGED) {
            ESP_LOGI(TAG, "状态迁移 -> %s%s", control_state_name(s_logic.state),
                     (flags & CTRL_FLAG_TIMEOUT) ? "（倒计时结束）" : "");

            switch (s_logic.state) {
            case CUP_STATE_COUNTING:
                voice_play_slot(VOICE_SLOT_CUP_PLACED);
                break;
            case CUP_STATE_ALERTING:
                light_alert_set(true);
                voice_play_slot(VOICE_SLOT_TIMEOUT);
                break;
            case CUP_STATE_IDLE:
                light_alert_set(false);
                voice_stop();
                if (edge == CUP_EDGE_REMOVED) {
                    voice_play_slot(VOICE_SLOT_CUP_REMOVED);
                }
                break;
            default:
                break;
            }
            screen_update_state(s_logic.state, s_remaining_pub);
        }

        if (flags & CTRL_FLAG_REMAINING_CHANGED) {
            ESP_LOGI(TAG, "剩余 %u 秒", (unsigned)s_remaining_pub);
            screen_update_state(s_logic.state, s_remaining_pub);
        }

        if (flags & CTRL_FLAG_REPEAT_ALERT) voice_play_slot(VOICE_SLOT_TIMEOUT);
        light_tick(now_ms);

        /* 天气播报：约每秒检查一次天气缓存；类别变化且不在提醒中时播报 */
        static uint32_t last_weather_check = 0;
        if ((uint32_t)(now_ms - last_weather_check) >= 1000) {
            last_weather_check = now_ms;
            storage_settings_t settings = {0}; storage_settings_read(&settings);
            time_t current_time = time(NULL); struct tm local;
            localtime_r(&current_time, &local);
            bool night = network_time_valid() && (settings.night_valid ? settings.night_enabled : true) &&
                         (local.tm_hour >= 23 || local.tm_hour < 7);
            light_configure(settings.light_mode_valid ? settings.light_mode : 2,
                            settings.brightness_valid ? settings.brightness : 60, night);
            screen_set_brightness(settings.brightness_valid ? settings.brightness : 60, night);
            voice_set_volume(settings.volume_valid ? settings.volume : 80);
            int period = (local.tm_hour == 8) ? 0 : (local.tm_hour == 12 ? 1 : (local.tm_hour == 18 ? 2 : -1));
            if (network_time_valid() && period >= 0 && s_logic.state == CUP_STATE_IDLE &&
                (local.tm_yday != last_greeting_day || period != last_greeting_period)) {
                voice_play_slot((voice_slot_t)(VOICE_SLOT_MORNING + period));
                last_greeting_day = local.tm_yday; last_greeting_period = period;
            }
            weather_info_t wi;
            if (weather_get(&wi) == ESP_OK && wi.valid &&
                wi.fetched_at_s != s_last_weather_fetch) {
                s_last_weather_fetch = wi.fetched_at_s;
                const int cls = weather_classify(wi.wmo_code);
                if (cls != s_last_weather_cls && cls != 2 &&
                    s_logic.state == CUP_STATE_IDLE) {
                    voice_play_slot(cls == 0 ? VOICE_SLOT_WEATHER_SUNNY
                                             : VOICE_SLOT_WEATHER_RAIN);
                    ESP_LOGI(TAG, "天气播报：%s（%s %.1f°C）",
                             cls == 0 ? "晴天语音" : "雨天语音",
                             wi.city, (double)wi.temperature_c);
                }
                s_last_weather_cls = cls;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(APP_CTRL_TASK_PERIOD_MS));
    }
}

void control_task_start(void)
{
    xTaskCreate(control_task, "control", 4096, NULL, 5, NULL);
}