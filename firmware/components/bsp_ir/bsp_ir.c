/*
 * 红外对射驱动实现
 */
#include "bsp_ir.h"

#include "board_pins.h"

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "bsp_ir";

static bool s_ready = false;

esp_err_t bsp_ir_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    const gpio_config_t tx_cfg = {
        .pin_bit_mask = 1ULL << BOARD_PIN_IR_TX,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&tx_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "发射管 GPIO 初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    /* GPIO34~39 无内部上拉，这里依赖板上 10kΩ 上拉电阻（R10） */
    const gpio_config_t rx_cfg = {
        .pin_bit_mask = 1ULL << BOARD_PIN_IR_RX,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&rx_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "接收管 GPIO 初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    gpio_set_level(BOARD_PIN_IR_TX, 0);

    s_ready = true;
    ESP_LOGI(TAG, "红外对射就绪（TX=GPIO%d，RX=GPIO%d，读取时点灯 100µs）",
             BOARD_PIN_IR_TX, BOARD_PIN_IR_RX);
    return ESP_OK;
}

bool bsp_ir_read_blocked(void)
{
    if (!s_ready) {
        return false;
    }

    gpio_set_level(BOARD_PIN_IR_TX, 1);
    esp_rom_delay_us(100); /* 等发射管点亮、接收管与上拉稳定 */
    int level = gpio_get_level(BOARD_PIN_IR_RX);
    gpio_set_level(BOARD_PIN_IR_TX, 0);

    /* 照到光 → 导通 → 低电平；被遮挡 → 上拉 → 高电平 */
    return level != 0;
}

esp_err_t bsp_ir_selftest(void)
{
    if (!s_ready) {
        ESP_LOGE(TAG, "红外自检失败：驱动未初始化");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "红外自检开始：约 5 秒，请用杯子遮挡/移开光束（观察统计变化）……");

    int blocked_cnt = 0;
    int clear_cnt = 0;
    int changes = 0;
    int last = -1;

    for (int i = 0; i < 50; i++) {
        bool blocked = bsp_ir_read_blocked();
        if (blocked) {
            blocked_cnt++;
        } else {
            clear_cnt++;
        }
        int now = blocked ? 1 : 0;
        if (last >= 0 && now != last) {
            changes++;
        }
        last = now;
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    ESP_LOGI(TAG, "红外自检统计：遮挡 %d 次 / 透光 %d 次 / 状态变化 %d 次",
             blocked_cnt, clear_cnt, changes);

    if (blocked_cnt > 0 && clear_cnt > 0) {
        ESP_LOGI(TAG, "红外自检 PASS（两种状态都观测到）");
        return ESP_OK;
    }
    ESP_LOGW(TAG, "红外自检：只观测到一种状态——请确认对射管相互对准、接线正确，并按提示遮挡/移开");
    return ESP_FAIL;
}