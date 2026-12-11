#include "light.h"
#include "light_pattern.h"
#include "app_config.h"
#include "bsp_ws2812.h"
#include "esp_log.h"
static bool s_ok, s_alert, s_night;
static uint8_t s_mode = 2, s_brightness = 60;
static uint32_t s_last;
esp_err_t light_init(void) {
    s_ok = bsp_ws2812_init(BOARD_WS2812_COUNT) == ESP_OK;
    if (!s_ok) ESP_LOGW("light", "灯光驱动不可用");
    return ESP_OK;
}
void light_alert_set(bool on) { s_alert = on; s_last = 0; }
void light_configure(uint8_t mode, uint8_t brightness, bool night) {
    s_mode = mode; s_brightness = brightness; s_night = night;
}
void light_tick(uint32_t now_ms) {
    if (!s_ok || (uint32_t)(now_ms - s_last) < 40) return;
    s_last = now_ms;
    for (unsigned i = 0; i < BOARD_WS2812_COUNT; ++i) {
        uint8_t rgb[3]; light_pattern(s_mode, s_brightness, s_night, s_alert, now_ms, i, rgb);
        bsp_ws2812_set_pixel(i, rgb[0], rgb[1], rgb[2]);
    }
    bsp_ws2812_refresh();
}
