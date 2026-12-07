/*
 * 界面服务实现（占位）
 */
#include "screen.h"

#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "screen";

esp_err_t screen_init(void)
{
    ESP_LOGI(TAG, "界面服务初始化（占位，NV3007 屏幕 + LVGL 待接入）");
    return ESP_OK;
}

void screen_update_state(cup_run_state_t state, uint32_t remaining_s)
{
    /* 仅在内容变化时刷新（占位实现只打调试日志，默认日志级别下不可见） */
    static cup_run_state_t last_state = (cup_run_state_t)0xFF;
    static uint32_t last_remaining = 0xFFFFFFFFu;

    if (state == last_state && remaining_s == last_remaining) {
        return;
    }
    last_state = state;
    last_remaining = remaining_s;
    ESP_LOGD(TAG, "界面刷新：state=%d，剩余 %u 秒（占位）",
             (int)state, (unsigned)remaining_s);
}