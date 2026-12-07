/*
 * 共享 SPI 总线实现
 */
#include "bsp_spi_master.h"

#include "board_pins.h"

#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "bsp_spi";

static bool s_flash_bus_ready = false;

esp_err_t bsp_spi_flash_bus_init(void)
{
    if (s_flash_bus_ready) {
        return ESP_OK;
    }

    const spi_bus_config_t bus_cfg = {
        .mosi_io_num     = BOARD_PIN_FLASH_MOSI,
        .miso_io_num     = BOARD_PIN_FLASH_MISO,
        .sclk_io_num     = BOARD_PIN_FLASH_SCK,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = 4096,
    };

    esp_err_t err = spi_bus_initialize(BSP_SPI_FLASH_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI 总线初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    s_flash_bus_ready = true;
    ESP_LOGI(TAG, "SPI 总线就绪（MOSI=%d MISO=%d SCK=%d）",
             BOARD_PIN_FLASH_MOSI, BOARD_PIN_FLASH_MISO, BOARD_PIN_FLASH_SCK);
    return ESP_OK;
}