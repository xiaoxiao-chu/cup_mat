/*
 * 灯光服务实现（服务层）
 *
 * 驱动层已就绪：bsp_ws2812（RMT）。本服务只做灯效语义：
 *   - 提醒中：4 颗灯珠同步慢闪（琥珀色 500ms 亮 / 500ms 灭）
 *   - 离开提醒中：熄灭
 * 驱动初始化失败时自动降级为"仅日志"，不影响系统其他功能。
 */
#include "light.h"

#include "app_config.h"
#include "bsp_ws2812.h"

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "light";

/* 提醒色（琥珀色，柔和一些） */
#define LIGHT_ALERT_R 255
#define LIGHT_ALERT_G 96
#define LIGHT_ALERT_B 0

static bool s_ws_ok = false;
static bool s_alert_on = false;
static bool s_blink_phase = false;
static uint32_t s_last_toggle_ms = 0;

esp_err_t light_init(void)
{
    esp_err_t err = bsp_ws2812_init(BOARD_WS2812_COUNT);
    if (err == ESP_OK) {
        s_ws_ok = true;
        ESP_LOGI(TAG, "灯光服务初始化（WS2812×%d 提醒慢闪）", BOARD_WS2812_COUNT);
    } else {
        s_ws_ok = false;
        ESP_LOGW(TAG, "WS2812 初始化失败（%s），灯效降级为日志占位",
                 esp_err_to_name(err));
    }
    return ESP_OK; /* 灯缺失不影响系统启动 */
}

void light_alert_set(bool on)
{
    if (on == s_alert_on) {
        return;
    }
    s_alert_on = on;
    s_blink_phase = false;
    s_last_toggle_ms = 0;

    if (s_ws_ok) {
        bsp_ws2812_set_all(on ? LIGHT_ALERT_R : 0,
                           on ? LIGHT_ALERT_G : 0,
                           on ? LIGHT_ALERT_B : 0);
        bsp_ws2812_refresh();
    }
    ESP_LOGI(TAG, "提醒灯效 %s", on ? "ON" : "OFF");
}

void light_tick(uint32_t now_ms)
{
    if (!s_ws_ok || !s_alert_on) {
        return;
    }
    if ((uint32_t)(now_ms - s_last_toggle_ms) >= 500u) {
        s_last_toggle_ms = now_ms;
        s_blink_phase = !s_blink_phase;
        if (s_blink_phase) {
            bsp_ws2812_set_all(LIGHT_ALERT_R, LIGHT_ALERT_G, LIGHT_ALERT_B);
        } else {
            bsp_ws2812_set_all(0, 0, 0);
        }
        bsp_ws2812_refresh();
    }
}