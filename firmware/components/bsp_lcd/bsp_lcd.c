/*
 * NV3007 SPI 屏幕驱动（驱动层）
 *
 * 总线说明：屏幕使用独立 SPI2 总线（无片选线，命令/数据由 DC 引脚区分），
 * 与外部 Flash 的 SPI3 分开，避免总线争用（设计见《嵌入式软件设计》4.3）。
 */
#include "bsp_lcd.h"

#include "board_pins.h"
#include "board_lcd_init.h"
#include "driver/ledc.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "bsp_lcd";

#define LCD_HOST      SPI2_HOST
#define LCD_SPI_HZ    (40 * 1000 * 1000)
#define LCD_CHUNK_PX  512 /* 行缓冲像素数（1024 字节/次传输） */

/* NV3007 初始化序列（命令 + 参数 + 延时）。
 * TODO(资料)：向卖家索取 NV3007 数据手册/初始化序列后填入；
 * 厂家命令表由 board_lcd_init.h 提供；缺失时初始化提前返回不支持。 */
typedef struct {
    uint8_t cmd;
    uint8_t len;
    const uint8_t *data;
    uint16_t delay_ms;
} lcd_init_cmd_t;

static const lcd_init_cmd_t s_nv3007_init_cmds[] = {
    { 0x01, 0, NULL, 120 },
    BOARD_LCD_VENDOR_INIT_COMMANDS
    { 0x11, 0, NULL, 120 },
    { 0x3A, 1, (const uint8_t[]){0x55}, 0 },
    { 0x36, 1, (const uint8_t[]){BOARD_LCD_MADCTL}, 0 },
    { 0x29, 0, NULL, 20 },
    { 0x00, 0, NULL, 0 },
};

static spi_device_handle_t s_spi;
static bool s_ready;
static SemaphoreHandle_t s_bus_lock;
static volatile bool s_testing;

static esp_err_t lcd_cmd(uint8_t cmd)
{
    gpio_set_level(BOARD_PIN_LCD_DC, 0);
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &cmd,
    };
    return spi_device_polling_transmit(s_spi, &t);
}

static esp_err_t lcd_data(const void *data, size_t len)
{
    if (len == 0) {
        return ESP_OK;
    }
    gpio_set_level(BOARD_PIN_LCD_DC, 1);
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
    };
    return spi_device_polling_transmit(s_spi, &t);
}

static esp_err_t lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    const uint8_t caset[4] = {
        (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF),
        (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF),
    };
    ESP_RETURN_ON_ERROR(lcd_cmd(0x2A), TAG, "CASET");
    ESP_RETURN_ON_ERROR(lcd_data(caset, sizeof(caset)), TAG, "CASET data");

    const uint8_t raset[4] = {
        (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF),
        (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF),
    };
    ESP_RETURN_ON_ERROR(lcd_cmd(0x2B), TAG, "RASET");
    ESP_RETURN_ON_ERROR(lcd_data(raset, sizeof(raset)), TAG, "RASET data");
    return lcd_cmd(0x2C);
}

void bsp_lcd_backlight(bool on)
{
    bsp_lcd_set_brightness(on ? 100 : 0, false);
}

void bsp_lcd_set_brightness(uint8_t percent, bool night)
{
    if (!s_ready) return;
    unsigned p = percent > 100 ? 100 : percent;
    if (night) p /= 2;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, p * 1023u / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

esp_err_t bsp_lcd_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    if (!BOARD_LCD_VENDOR_INIT_AVAILABLE) {
        ESP_LOGW(TAG, "缺少面板厂家初始化序列：board_lcd_init.h，显示未就绪");
        return ESP_ERR_NOT_SUPPORTED;
    }

    /* 控制引脚 */
    const gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << BOARD_PIN_LCD_DC) | (1ULL << BOARD_PIN_LCD_RST) |
                        (1ULL << BOARD_PIN_LCD_BL),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io_cfg), TAG, "LCD 控制引脚配置失败");
    gpio_set_level(BOARD_PIN_LCD_BL, 0);

    /* SPI2 总线与设备（无 CS） */
    const spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_PIN_LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = BOARD_PIN_LCD_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_CHUNK_PX * 2,
    };
    esp_err_t err = spi_bus_initialize(LCD_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "SPI2 总线初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    const spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = LCD_SPI_HZ,
        .mode = 0,
        .spics_io_num = -1, /* 无片选 */
        .queue_size = 4,
        /* 屏幕只写不读：跳过全双工 >26.7MHz 的读数据能力检查，
         * 否则 40MHz 会报 "assigned clock speed not supported" */
        .flags = SPI_DEVICE_NO_DUMMY,
    };
    err = spi_bus_add_device(LCD_HOST, &dev_cfg, &s_spi);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD SPI 设备添加失败：%s", esp_err_to_name(err));
        return err;
    }

    /* 硬件复位（低 10ms -> 高 120ms） */
    gpio_set_level(BOARD_PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(BOARD_PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    /* 初始化序列 */
    for (const lcd_init_cmd_t *c = s_nv3007_init_cmds; c->cmd != 0x00 || c->len != 0; c++) {
        ESP_RETURN_ON_ERROR(lcd_cmd(c->cmd), TAG, "LCD init command");
        if (c->len > 0 && c->data != NULL) {
            ESP_RETURN_ON_ERROR(lcd_data(c->data, c->len), TAG, "LCD init data");
        }
        if (c->delay_ms > 0) {
            vTaskDelay(pdMS_TO_TICKS(c->delay_ms));
        }
    }

    const ledc_timer_config_t timer = {.speed_mode=LEDC_LOW_SPEED_MODE, .duty_resolution=LEDC_TIMER_10_BIT,
        .timer_num=LEDC_TIMER_0, .freq_hz=5000, .clk_cfg=LEDC_AUTO_CLK};
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "backlight timer");
    const ledc_channel_config_t channel = {.gpio_num=BOARD_PIN_LCD_BL, .speed_mode=LEDC_LOW_SPEED_MODE,
        .channel=LEDC_CHANNEL_0, .timer_sel=LEDC_TIMER_0, .duty=0};
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "backlight PWM");
    s_bus_lock = xSemaphoreCreateMutex();
    if (!s_bus_lock) return ESP_ERR_NO_MEM;
    s_ready = true;
    ESP_LOGI(TAG, "NV3007 驱动就绪（SPI2 %d MHz，428x142；已发送厂家初始化序列）",
             LCD_SPI_HZ / 1000000);
    return ESP_OK;
}

static esp_err_t lcd_fill_unlocked(uint16_t color)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    ESP_RETURN_ON_ERROR(lcd_set_window(0, 0, BSP_LCD_H_RES - 1, BSP_LCD_V_RES - 1), TAG, "fill window");

    static uint8_t line[LCD_CHUNK_PX * 2];
    for (int i = 0; i < LCD_CHUNK_PX; i++) {
        line[i * 2] = (uint8_t)(color >> 8);     /* RGB565 大端（面板传输序） */
        line[i * 2 + 1] = (uint8_t)(color & 0xFF);
    }

    const uint32_t total_px = (uint32_t)BSP_LCD_H_RES * BSP_LCD_V_RES;
    uint32_t sent = 0;
    while (sent < total_px) {
        uint32_t n = total_px - sent;
        if (n > LCD_CHUNK_PX) {
            n = LCD_CHUNK_PX;
        }
        ESP_RETURN_ON_ERROR(lcd_data(line, n * 2), TAG, "fill pixels");
        sent += n;
    }
    return ESP_OK;
}

static esp_err_t lcd_bitmap_unlocked(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                              const uint16_t *data)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (data == NULL || w == 0 || h == 0 ||
        (uint32_t)x + w > BSP_LCD_H_RES || (uint32_t)y + h > BSP_LCD_V_RES) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(lcd_set_window(x, y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1)), TAG, "bitmap window");
    uint8_t bytes[LCD_CHUNK_PX * 2];
    size_t count = (size_t)w * h;
    for (size_t off = 0; off < count;) {
        size_t n = count - off; if (n > LCD_CHUNK_PX) n = LCD_CHUNK_PX;
        for (size_t i = 0; i < n; ++i) { bytes[i * 2] = (uint8_t)(data[off + i] >> 8); bytes[i * 2 + 1] = (uint8_t)data[off + i]; }
        ESP_RETURN_ON_ERROR(lcd_data(bytes, n * 2), TAG, "bitmap pixels");
        off += n;
    }
    return ESP_OK;
}

esp_err_t bsp_lcd_fill(uint16_t color) {
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_bus_lock, portMAX_DELAY);
    esp_err_t err = lcd_fill_unlocked(color);
    xSemaphoreGive(s_bus_lock); return err;
}
esp_err_t bsp_lcd_draw_bitmap(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *data) {
    if (!s_ready || s_testing) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_bus_lock, portMAX_DELAY);
    esp_err_t err = lcd_bitmap_unlocked(x, y, w, h, data);
    xSemaphoreGive(s_bus_lock); return err;
}

esp_err_t bsp_lcd_selftest(void)
{
    esp_err_t err = bsp_lcd_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "LCD 自检：初始化失败（%s）", esp_err_to_name(err));
        return err;
    }

    s_testing = true;
    bsp_lcd_backlight(true);
    static const uint16_t colors[] = { 0xF800, 0x07E0, 0x001F, 0xFFFF }; /* 红 绿 蓝 白 */
    for (size_t i = 0; i < sizeof(colors) / sizeof(colors[0]); i++) {
        err = bsp_lcd_fill(colors[i]);
        if (err != ESP_OK) { s_testing = false; return err; }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    bsp_lcd_fill(0x0000);
    s_testing = false;

    ESP_LOGI(TAG, "LCD 自检：SPI 通路与引脚配置完成。"
                  "若屏幕无显示属预期（NV3007 初始化序列待厂家资料填入）");
    return ESP_OK;
}
