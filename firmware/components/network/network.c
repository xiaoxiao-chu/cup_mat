/*
 * 网络服务实现（占位）
 */
#include "network.h"

#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "network";

esp_err_t network_init(void)
{
    ESP_LOGI(TAG, "网络服务初始化（占位，ESP32 内置 Wi-Fi / SNTP / 天气接口待接入）");
    return ESP_OK;
}

bool network_is_connected(void)
{
    return false;
}