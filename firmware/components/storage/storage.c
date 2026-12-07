/*
 * 存储服务实现（服务层）
 *
 * 当前阶段：
 *   - 初始化 SPI 总线与 W25Q64 驱动（驱动层已就绪）
 *   - 芯片未接/接线错误时容忍启动失败，只打警告（控制台 v 可重测）
 *   - FatFs 挂载、资源槽位表、设置读写为下一批工作
 */
#include "storage.h"

#include "app_config.h"
#include "bsp_spi_master.h"
#include "bsp_w25q64.h"

#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "storage";

esp_err_t storage_init(void)
{
    esp_err_t err = bsp_spi_flash_bus_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI 总线初始化失败（%s），存储功能不可用", esp_err_to_name(err));
        return ESP_OK; /* 容忍：不阻塞系统启动 */
    }

    err = bsp_w25q64_init();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "存储服务就绪（W25Q64 JEDEC=0x%06X，FatFs 待接入）",
                 (unsigned)bsp_w25q64_jedec_id());
    } else {
        ESP_LOGW(TAG, "未检测到 W25Q64（%s）；接好后可用控制台 v 重新自检",
                 esp_err_to_name(err));
    }
    return ESP_OK;
}

esp_err_t storage_read_countdown_s(unsigned *out_s)
{
    if (out_s == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_s = APP_COUNTDOWN_DEFAULT_S;
    return ESP_OK;
}