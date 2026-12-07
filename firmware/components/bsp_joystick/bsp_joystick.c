/*
 * 五向摇杆驱动实现（ADC oneshot）
 */
#include "bsp_joystick.h"

#include "board_pins.h"

#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "bsp_joystick";

/* 经典 ESP32：GPIO34 = ADC1_CH6 */
#define JOY_ADC_UNIT     ADC_UNIT_1
#define JOY_ADC_CHANNEL  ADC_CHANNEL_6

static adc_oneshot_unit_handle_t s_adc = NULL;
static SemaphoreHandle_t s_mutex = NULL;
static bool s_ready = false;

esp_err_t bsp_joystick_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    const adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = JOY_ADC_UNIT,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC 单元初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    /* 11dB 衰减 → 量程约 0~3.1V，覆盖电阻梯全范围 */
    const adc_oneshot_chan_cfg_t chan_cfg = {
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(s_adc, JOY_ADC_CHANNEL, &chan_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC 通道配置失败：%s", esp_err_to_name(err));
        return err;
    }

    s_mutex = xSemaphoreCreateMutex();
    if (s_mutex == NULL) {
        ESP_LOGE(TAG, "ADC 互斥量创建失败");
        return ESP_ERR_NO_MEM;
    }

    s_ready = true;
    ESP_LOGI(TAG, "五向摇杆就绪（GPIO%d / ADC1_CH6，12bit）", BOARD_PIN_KEY_MULT);
    return ESP_OK;
}

esp_err_t bsp_joystick_read_raw(uint16_t *out)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(10)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    int raw = 0;
    esp_err_t err = adc_oneshot_read(s_adc, JOY_ADC_CHANNEL, &raw);
    xSemaphoreGive(s_mutex);

    if (err != ESP_OK) {
        return err;
    }
    *out = (uint16_t)raw;
    return ESP_OK;
}

esp_err_t bsp_joystick_selftest(void)
{
    if (!s_ready) {
        ESP_LOGE(TAG, "摇杆自检失败：驱动未初始化");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "摇杆自检开始：约 3 秒，请依次向上/下/左/右推杆、按下中键……");

    uint16_t vmin = 0xFFFF;
    uint16_t vmax = 0;
    for (int i = 0; i < 30; i++) {
        uint16_t raw = 0;
        if (bsp_joystick_read_raw(&raw) == ESP_OK) {
            if (raw < vmin) {
                vmin = raw;
            }
            if (raw > vmax) {
                vmax = raw;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    ESP_LOGI(TAG, "摇杆自检统计：min=%u  max=%u  变化范围=%u",
             (unsigned)vmin, (unsigned)vmax, (unsigned)(vmax >= vmin ? vmax - vmin : 0));

    if (vmax >= vmin && (uint16_t)(vmax - vmin) > 300) {
        ESP_LOGI(TAG, "摇杆自检 PASS（读数随操作明显变化）");
        return ESP_OK;
    }
    ESP_LOGW(TAG, "摇杆自检：读数几乎不变——请确认摇杆接线（GPIO%d）与供电", BOARD_PIN_KEY_MULT);
    return ESP_FAIL;
}