/*
 * DS18B20 温度传感器驱动（1-Wire 位翻转实现）
 *
 * 时序（标准速度，DS18B20 数据手册）：
 *   复位：拉低 480us -> 释放 -> 70us 内应答低电平（存在脉冲）
 *   写 1：拉低 2us -> 释放 -> 保持高 63us
 *   写 0：拉低 60us -> 释放
 *   读：  拉低 2us -> 释放 -> 10us 时采样
 * 关键窗口（写 1 的低脉冲、读采样时刻）用短临界区保护，其余部分允许中断。
 */
#include "bsp_ds18b20.h"

#include "board_pins.h"
#include "ds18b20_convert.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "bsp_ds18b20";

#define DS_PIN BOARD_PIN_DS18B20

#define OW_T_RESET_US    480
#define OW_T_PRESENCE_US 70
#define OW_CMD_SKIP_ROM  0xCC
#define OW_CMD_CONVERT   0x44
#define OW_CMD_READ_SP   0xBE

static bool s_ready;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

esp_err_t bsp_ds18b20_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << DS_PIN,
        .mode = GPIO_MODE_INPUT_OUTPUT_OD, /* 开漏双向（外部 4.7k 上拉） */
        .pull_up_en = GPIO_PULLUP_ENABLE,  /* 内部弱上拉辅助 */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO 配置失败：%s", esp_err_to_name(err));
        return err;
    }
    gpio_set_level(DS_PIN, 1);

    s_ready = true;
    ESP_LOGI(TAG, "DS18B20 就绪（GPIO%d，1-Wire 位翻转）", DS_PIN);
    return ESP_OK;
}

/* 复位脉冲，检测到存在脉冲返回 true */
static bool ow_reset(void)
{
    gpio_set_level(DS_PIN, 0);
    esp_rom_delay_us(OW_T_RESET_US);
    gpio_set_level(DS_PIN, 1); /* 释放总线 */
    esp_rom_delay_us(OW_T_PRESENCE_US);

    const bool presence = (gpio_get_level(DS_PIN) == 0);
    esp_rom_delay_us(OW_T_RESET_US - OW_T_PRESENCE_US);
    return presence;
}

static void ow_write_bit(int bit)
{
    if (bit) {
        taskENTER_CRITICAL(&s_mux);
        gpio_set_level(DS_PIN, 0);
        esp_rom_delay_us(2);
        gpio_set_level(DS_PIN, 1);
        taskEXIT_CRITICAL(&s_mux);
        esp_rom_delay_us(63);
    } else {
        taskENTER_CRITICAL(&s_mux);
        gpio_set_level(DS_PIN, 0);
        esp_rom_delay_us(60);
        gpio_set_level(DS_PIN, 1);
        taskEXIT_CRITICAL(&s_mux);
        esp_rom_delay_us(5);
    }
}

static int ow_read_bit(void)
{
    taskENTER_CRITICAL(&s_mux);
    gpio_set_level(DS_PIN, 0);
    esp_rom_delay_us(2);
    gpio_set_level(DS_PIN, 1);
    esp_rom_delay_us(10);
    const int v = gpio_get_level(DS_PIN);
    taskEXIT_CRITICAL(&s_mux);
    esp_rom_delay_us(53);
    return v;
}

static void ow_write_byte(uint8_t b)
{
    for (int i = 0; i < 8; i++) {
        ow_write_bit((b >> i) & 0x01); /* LSB 先 */
    }
}

static uint8_t ow_read_byte(void)
{
    uint8_t b = 0;
    for (int i = 0; i < 8; i++) {
        b |= (uint8_t)(ow_read_bit() << i);
    }
    return b;
}

esp_err_t bsp_ds18b20_read_c(float *out_c)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (out_c == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 1) 复位 + 启动转换 */
    if (!ow_reset()) {
        return ESP_ERR_NOT_FOUND;
    }
    ow_write_byte(OW_CMD_SKIP_ROM);
    ow_write_byte(OW_CMD_CONVERT);

    /* 2) 等待转换完成（12 位精度最大 750ms，期间让出 CPU） */
    vTaskDelay(pdMS_TO_TICKS(750));

    /* 3) 复位 + 读暂存器（9 字节） */
    if (!ow_reset()) {
        return ESP_ERR_NOT_FOUND;
    }
    ow_write_byte(OW_CMD_SKIP_ROM);
    ow_write_byte(OW_CMD_READ_SP);

    uint8_t sp[9];
    for (int i = 0; i < 9; i++) {
        sp[i] = ow_read_byte();
    }
    if (ds18b20_crc8(sp, 8) != sp[8]) {
        return ESP_ERR_INVALID_CRC;
    }

    const float t = ds18b20_raw_to_c(sp[0], sp[1]);
    if (t < -55.0f || t > 125.0f) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *out_c = t;
    return ESP_OK;
}

esp_err_t bsp_ds18b20_selftest(void)
{
    if (!s_ready) {
        ESP_LOGW(TAG, "DS18B20 自检：驱动未初始化");
        return ESP_ERR_INVALID_STATE;
    }

    float t = 0;
    const esp_err_t err = bsp_ds18b20_read_c(&t);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "DS18B20 自检 PASS：当前温度 %.2f°C", (double)t);
    } else if (err == ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "DS18B20 自检：未检测到传感器（检查接线与 4.7k 上拉）");
    } else {
        ESP_LOGW(TAG, "DS18B20 自检失败：%s", esp_err_to_name(err));
    }
    return err;
}