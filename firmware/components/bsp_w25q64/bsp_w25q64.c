/*
 * W25Q64 外部 Flash 驱动实现
 *
 * 采用轮询方式收发（数据量小，不占用 DMA 队列），10MHz，模式 0。
 * 页写与擦除后通过状态寄存器 bit0（WIP）等待操作完成。
 */
#include "bsp_w25q64.h"

#include "bsp_spi_master.h"
#include "board_pins.h"

#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "bsp_w25q64";

#define W25Q_CMD_WRITE_ENABLE 0x06
#define W25Q_CMD_READ_STATUS1 0x05
#define W25Q_CMD_READ_DATA    0x03
#define W25Q_CMD_PAGE_PROGRAM 0x02
#define W25Q_CMD_SECTOR_ERASE 0x20
#define W25Q_CMD_JEDEC_ID     0x9F

#define W25Q_SECTOR_SIZE      4096
#define W25Q_PAGE_SIZE        256
#define W25Q_CHIP_SIZE        (8u * 1024u * 1024u)   /* W25Q64 = 8MB */

static spi_device_handle_t s_dev = NULL;
static uint32_t s_jedec = 0;
static bool s_ready = false;

/* 一次全双工传输：同时收发同样长度的字节 */
static esp_err_t w25q_xfer(const uint8_t *tx, uint8_t *rx, size_t n)
{
    spi_transaction_t t = {
        .length    = n * 8,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };
    return spi_device_polling_transmit(s_dev, &t);
}

static esp_err_t w25q_write_enable(void)
{
    uint8_t tx = W25Q_CMD_WRITE_ENABLE;
    return w25q_xfer(&tx, NULL, 1);
}

static uint8_t w25q_read_status1(void)
{
    uint8_t tx[2] = { W25Q_CMD_READ_STATUS1, 0xFF };
    uint8_t rx[2] = { 0 };
    if (w25q_xfer(tx, rx, 2) != ESP_OK) {
        return 0xFF;
    }
    return rx[1];
}

esp_err_t bsp_w25q64_wait_idle(uint32_t timeout_ms)
{
    while (timeout_ms > 0) {
        if ((w25q_read_status1() & 0x01) == 0) {
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
        timeout_ms--;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t bsp_w25q64_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    const spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = 10 * 1000 * 1000,
        .mode           = 0,
        .spics_io_num   = BOARD_PIN_FLASH_CS,
        .queue_size     = 1,
    };

    esp_err_t err = spi_bus_add_device(BSP_SPI_FLASH_HOST, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "挂载 SPI 设备失败：%s", esp_err_to_name(err));
        return err;
    }

    /* 读 JEDEC ID：0x9F + 3 字节（厂家 + 容量） */
    uint8_t tx[4] = { W25Q_CMD_JEDEC_ID, 0xFF, 0xFF, 0xFF };
    uint8_t rx[4] = { 0 };
    err = w25q_xfer(tx, rx, 4);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "读 JEDEC ID 失败：%s", esp_err_to_name(err));
        return err;
    }
    s_jedec = ((uint32_t)rx[1] << 16) | ((uint32_t)rx[2] << 8) | rx[3];

    if (s_jedec == 0x000000 || s_jedec == 0xFFFFFF) {
        ESP_LOGE(TAG, "未探测到 Flash 芯片（JEDEC=0x%06X）", (unsigned)s_jedec);
        return ESP_ERR_NOT_FOUND;
    }

    s_ready = true;
    ESP_LOGI(TAG, "W25Q64 就绪（JEDEC=0x%06X）", (unsigned)s_jedec);
    if ((s_jedec >> 16) != 0xEF) {
        ESP_LOGW(TAG, "厂家 ID 不是 Winbond（0xEF），请确认芯片型号");
    }
    return ESP_OK;
}

uint32_t bsp_w25q64_jedec_id(void)
{
    return s_jedec;
}

esp_err_t bsp_w25q64_read(uint32_t addr, void *out, size_t len)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (addr + len > W25Q_CHIP_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t *p = (uint8_t *)out;
    while (len > 0) {
        size_t chunk = (len > W25Q_PAGE_SIZE) ? W25Q_PAGE_SIZE : len;
        uint8_t tx[4 + W25Q_PAGE_SIZE];
        uint8_t rx[4 + W25Q_PAGE_SIZE];

        tx[0] = W25Q_CMD_READ_DATA;
        tx[1] = (uint8_t)(addr >> 16);
        tx[2] = (uint8_t)(addr >> 8);
        tx[3] = (uint8_t)(addr);
        memset(&tx[4], 0xFF, chunk);

        esp_err_t err = w25q_xfer(tx, rx, 4 + chunk);
        if (err != ESP_OK) {
            return err;
        }
        memcpy(p, &rx[4], chunk);

        p += chunk;
        addr += chunk;
        len -= chunk;
    }
    return ESP_OK;
}

esp_err_t bsp_w25q64_page_program(uint32_t addr, const void *data, size_t len)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (len == 0 || len > W25Q_PAGE_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 不允许跨页 */
    if ((addr % W25Q_PAGE_SIZE) + len > W25Q_PAGE_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }
    if (addr + len > W25Q_CHIP_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = w25q_write_enable();
    if (err != ESP_OK) {
        return err;
    }

    uint8_t tx[4 + W25Q_PAGE_SIZE];
    tx[0] = W25Q_CMD_PAGE_PROGRAM;
    tx[1] = (uint8_t)(addr >> 16);
    tx[2] = (uint8_t)(addr >> 8);
    tx[3] = (uint8_t)(addr);
    memcpy(&tx[4], data, len);

    err = w25q_xfer(tx, NULL, 4 + len);
    if (err != ESP_OK) {
        return err;
    }
    return bsp_w25q64_wait_idle(1000);
}

esp_err_t bsp_w25q64_sector_erase_4k(uint32_t addr)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if ((addr % W25Q_SECTOR_SIZE) != 0 || addr >= W25Q_CHIP_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = w25q_write_enable();
    if (err != ESP_OK) {
        return err;
    }

    uint8_t tx[4] = {
        W25Q_CMD_SECTOR_ERASE,
        (uint8_t)(addr >> 16),
        (uint8_t)(addr >> 8),
        (uint8_t)(addr),
    };
    err = w25q_xfer(tx, NULL, 4);
    if (err != ESP_OK) {
        return err;
    }
    return bsp_w25q64_wait_idle(2000);
}

esp_err_t bsp_w25q64_selftest(void)
{
    if (!s_ready) {
        ESP_LOGE(TAG, "W25Q64 自检失败：芯片未就绪（检查接线：CS=%d SCK=%d MISO=%d MOSI=%d）",
                 BOARD_PIN_FLASH_CS, BOARD_PIN_FLASH_SCK,
                 BOARD_PIN_FLASH_MISO, BOARD_PIN_FLASH_MOSI);
        return ESP_ERR_INVALID_STATE;
    }

    /* 用最后一个 4KB 扇区做破坏性自检（该区域暂未被任何资源使用） */
    const uint32_t test_addr = W25Q_CHIP_SIZE - W25Q_SECTOR_SIZE;
    uint8_t wbuf[64];
    uint8_t rbuf[64];

    for (size_t i = 0; i < sizeof(wbuf); i++) {
        wbuf[i] = (uint8_t)(i * 7 + 0x5A);
    }

    esp_err_t err = bsp_w25q64_sector_erase_4k(test_addr);
    if (err == ESP_OK) {
        err = bsp_w25q64_page_program(test_addr, wbuf, sizeof(wbuf));
    }
    if (err == ESP_OK) {
        err = bsp_w25q64_read(test_addr, rbuf, sizeof(rbuf));
    }
    if (err == ESP_OK && memcmp(wbuf, rbuf, sizeof(wbuf)) != 0) {
        err = ESP_FAIL;
    }
    /* 无论成败都擦干净，不留测试数据 */
    (void)bsp_w25q64_sector_erase_4k(test_addr);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "W25Q64 自检 PASS（address=0x%06X，擦/写/读/比对一致）",
                 (unsigned)test_addr);
    } else {
        ESP_LOGE(TAG, "W25Q64 自检 FAIL（%s）", esp_err_to_name(err));
    }
    return err;
}