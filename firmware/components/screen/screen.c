/*
 * 界面服务实现
 *
 * 现状：屏幕驱动（NV3007 SPI）已接入，界面渲染等待两件事：
 *   1) 厂家资料中的 NV3007 初始化序列（填入 bsp_lcd 的初始化表）；
 *   2) LVGL 移植（依赖 1）。在此之前，界面状态仅记录并输出调试日志。
 */
#include "screen.h"

#include "bsp_lcd.h"

#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "screen";

static bool s_lcd_ok;

esp_err_t screen_init(void)
{
    const esp_err_t err = bsp_lcd_init();
    if (err == ESP_OK) {
        s_lcd_ok = true;
        bsp_lcd_backlight(true);
        ESP_LOGI(TAG, "界面服务初始化完成（NV3007 驱动就绪；LVGL 移植待屏幕资料）");
    } else {
        ESP_LOGW(TAG, "屏幕不可用（%s），界面服务降级为日志输出", esp_err_to_name(err));
    }
    return ESP_OK; /* 屏幕缺失不阻塞启动 */
}

void screen_update_state(cup_run_state_t state, uint32_t remaining_s)
{
    /* LVGL 就绪前：内容变化时输出调试日志（默认日志级别不可见） */
    static cup_run_state_t last_state = (cup_run_state_t)-1;
    static uint32_t last_remaining = 0xFFFFFFFFu;

    if (state == last_state && remaining_s == last_remaining) {
        return;
    }
    last_state = state;
    last_remaining = remaining_s;

    if (s_lcd_ok) {
        ESP_LOGD(TAG, "界面待渲染：状态 %d，剩余 %u 秒（LVGL 移植后接入）",
                 (int)state, (unsigned)remaining_s);
    }
}
