/*
 * WS2812 灯珠驱动实现（RMT）
 *
 * 时序（10MHz 分辨率，1 tick = 0.1µs）：
 *   bit0: 高 0.4µs / 低 0.9µs
 *   bit1: 高 0.8µs / 低 0.4µs
 * 每个灯 24 bit（G7..G0, R7..R0, B7..B0，MSB 先发）。
 * 每发送一个灯后等待发送完成再发下一个（灯与灯之间的间隙不影响协议，
 * 因为 WS2812 按收到的完整 24 bit 锁存）。
 */
#include "bsp_ws2812.h"

#include "board_pins.h"

#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "bsp_ws2812";

static rmt_channel_handle_t s_chan = NULL;
static rmt_encoder_handle_t s_encoder = NULL;
static bool s_ready = false;

static uint32_t s_count = 0;
static uint8_t s_pixels[BOARD_WS2812_COUNT][3]; /* [i][0]=R [i][1]=G [i][2]=B */

/* RMT 符号：高电平 duration0，低电平 duration1 */
static const rmt_symbol_word_t s_bit0 = {
    .level0 = 1, .duration0 = 4, .level1 = 0, .duration1 = 9,
};
static const rmt_symbol_word_t s_bit1 = {
    .level0 = 1, .duration0 = 8, .level1 = 0, .duration1 = 4,
};

esp_err_t bsp_ws2812_init(uint32_t led_count)
{
    if (led_count == 0 || led_count > BOARD_WS2812_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    s_count = led_count;
    memset(s_pixels, 0, sizeof(s_pixels));

    if (s_ready) {
        return ESP_OK;
    }

    const rmt_tx_channel_config_t chan_cfg = {
        .gpio_num         = BOARD_PIN_WS2812,
        .clk_src          = RMT_CLK_SRC_DEFAULT,
        .resolution_hz    = 10 * 1000 * 1000, /* 0.1µs/tick */
        .mem_block_symbols = 64,              /* ESP32 要求：偶数且 ≥64 */
        .trans_queue_depth = 4,
    };
    esp_err_t err = rmt_new_tx_channel(&chan_cfg, &s_chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "创建 RMT 信道失败：%s", esp_err_to_name(err));
        return err;
    }

    const rmt_copy_encoder_config_t enc_cfg = {};
    err = rmt_new_copy_encoder(&enc_cfg, &s_encoder);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "创建 RMT 编码器失败：%s", esp_err_to_name(err));
        return err;
    }

    err = rmt_enable(s_chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "使能 RMT 信道失败：%s", esp_err_to_name(err));
        return err;
    }

    s_ready = true;
    ESP_LOGI(TAG, "WS2812 就绪（%u 灯 @ GPIO%d，RMT）",
             (unsigned)s_count, BOARD_PIN_WS2812);
    return ESP_OK;
}

void bsp_ws2812_set_pixel(uint32_t index, uint8_t r, uint8_t g, uint8_t b)
{
    if (index >= s_count) {
        return;
    }
    s_pixels[index][0] = r;
    s_pixels[index][1] = g;
    s_pixels[index][2] = b;
}

void bsp_ws2812_set_all(uint8_t r, uint8_t g, uint8_t b)
{
    for (uint32_t i = 0; i < s_count; i++) {
        s_pixels[i][0] = r;
        s_pixels[i][1] = g;
        s_pixels[i][2] = b;
    }
}

esp_err_t bsp_ws2812_refresh(void)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    rmt_symbol_word_t sym[24];
    const rmt_transmit_config_t tx_cfg = { .loop_count = 0 };

    for (uint32_t i = 0; i < s_count; i++) {
        /* WS2812 顺序为 G、R、B，MSB 先发 */
        uint32_t grb = ((uint32_t)s_pixels[i][1] << 16) |
                       ((uint32_t)s_pixels[i][0] << 8) |
                       ((uint32_t)s_pixels[i][2]);
        for (int bit = 0; bit < 24; bit++) {
            sym[bit] = ((grb >> (23 - bit)) & 1u) ? s_bit1 : s_bit0;
        }

        esp_err_t err = rmt_transmit(s_chan, s_encoder, sym, sizeof(sym), &tx_cfg);
        if (err != ESP_OK) {
            return err;
        }
        err = rmt_tx_wait_all_done(s_chan, 100);
        if (err != ESP_OK) {
            return err;
        }
    }

    /* >50µs 的低电平锁存间隔 */
    vTaskDelay(pdMS_TO_TICKS(1));
    return ESP_OK;
}

esp_err_t bsp_ws2812_selftest(void)
{
    if (!s_ready) {
        ESP_LOGE(TAG, "WS2812 自检失败：驱动未就绪");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "WS2812 自检开始：红→绿→蓝→白→灭，请观察灯珠");

    static const uint8_t seq[][3] = {
        { 255, 0, 0 },
        { 0, 255, 0 },
        { 0, 0, 255 },
        { 255, 255, 255 },
        { 0, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        bsp_ws2812_set_all(seq[i][0], seq[i][1], seq[i][2]);
        esp_err_t err = bsp_ws2812_refresh();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "WS2812 自检失败：发送错误 %s", esp_err_to_name(err));
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    ESP_LOGI(TAG, "WS2812 自检完成（若未看到灯色变化：检查灯珠供电与 DIN 接线）");
    return ESP_OK;
}