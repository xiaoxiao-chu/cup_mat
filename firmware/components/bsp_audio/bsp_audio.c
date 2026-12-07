/*
 * 音频 DAC 驱动（驱动层）
 *
 * 硬件链路：ESP32 内置 DAC1（GPIO25）-> FM8002A 功放 -> 喇叭
 *
 * 实现说明：
 *   - ESP32 内置 DAC 仅 8 位精度，数据格式为"无符号 8 位"，128 为输出中点（静音）。
 *   - 用 ESP-IDF 的 dac_continuous 驱动：它背后是 I2S0 的 DMA 引擎，
 *     按设定采样率自动把缓冲里的字节流送进 DAC，CPU 不用逐点搬运。
 *   - 时钟源使用 APLL（与官方 dac_audio 示例一致；默认 D2PLL 在 22050Hz 下
 *     实机曾出现 DMA 不消耗数据的现象，2026-12-07）。
 *   - 播放流程：begin（enable）-> 连续 write -> end（disable）。
 *     write 带超时，DMA 异常时返回错误而不是永久阻塞；end 直接停止 DMA，
 *     因此不存在"往不再消耗的缓冲里写数据"而卡死的路径。
 *   - 功放 FM8002A 的 SHUTDOWN 使能脚（AUDIO_EN）由本模块控制；
 *     开发板上该脚悬空，拉高拉低无副作用。
 */
#include "bsp_audio.h"

#include <string.h>

#include "board_pins.h"

#include "driver/dac_continuous.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "bsp_audio";

/* DMA 环形缓冲参数：共 DESC_NUM * BUF_SIZE 字节（8 x 512 = 4KB，约 186ms 的 22050Hz 音频）。
 * 官方文档建议描述符多于 5 个（防止短缓冲场景下 DMA 停转）；buf_size 建议为 4 的倍数。 */
#define BSP_AUDIO_DESC_NUM 8
#define BSP_AUDIO_BUF_SIZE 512

/* 单次写入的超时（毫秒）。正常时写一块约需一个缓冲块的播放时长（~23ms），
 * 该值远大于正常值，只用于兜底 DMA 异常场景。 */
#define BSP_AUDIO_WRITE_TIMEOUT_MS 500

static dac_continuous_handle_t s_dac;
static bool s_inited;
static bool s_started;

esp_err_t bsp_audio_begin(void)
{
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_started) {
        return ESP_OK; /* 幂等 */
    }
    ESP_RETURN_ON_ERROR(dac_continuous_enable(s_dac), TAG, "DAC 使能失败");
    s_started = true;
    return ESP_OK;
}

esp_err_t bsp_audio_end(void)
{
    if (!s_inited || !s_started) {
        return ESP_OK; /* 幂等 */
    }
    ESP_RETURN_ON_ERROR(dac_continuous_disable(s_dac), TAG, "DAC 停止失败");
    s_started = false;
    return ESP_OK;
}

esp_err_t bsp_audio_write(const uint8_t *data, size_t len)
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }

    size_t written = 0;
    /* dac_continuous_write 形参非 const（其实不会改写数据），这里转掉。
     * 带超时：缓冲满则等 DMA 消耗出空位，超过超时时间返回错误，不会永久阻塞。 */
    esp_err_t err = dac_continuous_write(s_dac, (uint8_t *)data, len, &written,
                                         BSP_AUDIO_WRITE_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "DAC 写入失败：%s（已写 %u/%u 字节）",
                 esp_err_to_name(err), (unsigned)written, (unsigned)len);
    }
    return err;
}

void bsp_audio_pa_enable(bool on)
{
    gpio_set_level(BOARD_PIN_AUDIO_EN, on ? 1 : 0);
}

/* DMA 通路自检：写入总量超过整个环形缓冲（8 x 512 字节）的静音，
 * 必须依赖 DMA 实际消耗数据并归还描述符才能完成。
 * DMA 正常时约耗时等于缓冲的播放时长（几百 ms）；异常时在 Write 超时处返回。 */
static void bsp_audio_dma_selftest(void)
{
    if (bsp_audio_begin() != ESP_OK) {
        ESP_LOGW(TAG, "音频 DMA 通路自检：DAC 使能失败");
        return;
    }

    uint8_t mid[512];
    memset(mid, 128, sizeof(mid)); /* 128 = 静音中点 */

    const int total = BSP_AUDIO_DESC_NUM * BSP_AUDIO_BUF_SIZE;
    const int64_t t0 = esp_timer_get_time();
    int sent = 0;
    esp_err_t err = ESP_OK;

    for (; sent < total; sent += (int)sizeof(mid)) {
        size_t written = 0;
        err = dac_continuous_write(s_dac, mid, sizeof(mid), &written,
                                   BSP_AUDIO_WRITE_TIMEOUT_MS);
        sent += (int)written;
        if (err != ESP_OK) {
            break;
        }
    }

    const int64_t dt_ms = (esp_timer_get_time() - t0) / 1000;
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "音频 DMA 通路自检 PASS：写入 %d 字节静音，耗时 %lld ms",
                 sent, (long long)dt_ms);
    } else {
        ESP_LOGW(TAG, "音频 DMA 通路自检 FAIL：仅写入 %d/%d 字节即超时（%lld ms），DMA 未消耗数据！",
                 sent, total, (long long)dt_ms);
    }

    bsp_audio_end();
}

esp_err_t bsp_audio_init(uint32_t sample_rate_hz)
{
    if (s_inited) {
        return ESP_OK; /* 幂等初始化，与其它 bsp 组件约定一致 */
    }

    /* 功放使能脚：默认拉低（功放关闭，静音省电） */
    const gpio_config_t en_cfg = {
        .pin_bit_mask = 1ULL << BOARD_PIN_AUDIO_EN,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&en_cfg), TAG, "功放使能脚配置失败");
    gpio_set_level(BOARD_PIN_AUDIO_EN, 0);

    const dac_continuous_config_t cfg = {
        .chan_mask = DAC_CHANNEL_MASK_CH1,  /* DAC1 = GPIO25 */
        .desc_num  = BSP_AUDIO_DESC_NUM,
        .buf_size  = BSP_AUDIO_BUF_SIZE,
        .freq_hz   = sample_rate_hz,
        .offset    = 0,
        .clk_src   = DAC_DIGI_CLK_SRC_APLL, /* APLL：与官方示例一致，音频频率精度更好 */
        .chan_mode = DAC_CHANNEL_MODE_SIMUL,
    };
    ESP_RETURN_ON_ERROR(dac_continuous_new_channels(&cfg, &s_dac), TAG, "DAC 通道创建失败");

    s_inited = true;
    ESP_LOGI(TAG, "内置 DAC 就绪：GPIO%d，%u Hz，8-bit 无符号 PCM",
             BOARD_PIN_AUDIO_DAC, (unsigned)sample_rate_hz);

    /* 开机自检一次 DMA 通路，日志中可直接看出 DMA 是否正常消耗数据 */
    bsp_audio_dma_selftest();

    return ESP_OK;
}