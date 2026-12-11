/*
 * 智能提醒喝水杯垫 —— 应用入口
 *
 * 当前版本（v0.6）：装配检测、控制、声光、页面、网络、存储与 BLE 服务。
 * 模拟/红外后端由 app_config.h 选择；缺少外设时按模块能力降级。
 *
 * 设计图对应关系：
 *   - 四层架构：本文件只负责"组装"（初始化各层、创建任务），不含业务逻辑
 *   - 9 个接口：common/cup/control/input/light/voice/screen/network/storage
 */
#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"

#include "app_config.h"
#include "cup_types.h"
#include "cup.h"
#include "control.h"
#include "input.h"
#include "light.h"
#include "voice.h"
#include "screen.h"
#include "network.h"
#include "weather_code.h"
#include "storage.h"
#include "bsp_w25q64.h"
#include "bsp_ws2812.h"
#include "bsp_ir.h"
#include "bsp_joystick.h"
#include "bsp_ds18b20.h"
#include "ble_service.h"
#include "bsp_lcd.h"

static const char *TAG = "main";

/* 温度缓存（温度采集任务每 30 秒刷新；供控制台与将来界面使用） */
static volatile bool  s_temp_valid = false;
static volatile float s_temp_c = 0.0f;

static void temp_task(void *arg)
{
    (void)arg;
    for (;;) {
        float t = 0;
        bool valid = bsp_ds18b20_init() == ESP_OK && bsp_ds18b20_read_c(&t) == ESP_OK;
        s_temp_c = t; s_temp_valid = valid;
        screen_set_temperature(valid, t);
        vTaskDelay(pdMS_TO_TICKS(valid ? 30000 : 60000));
    }
}

/*
 * 调试控制台任务（临时，仅为无外设阶段联调服务）
 * 在串口终端里输入单字符：
 *   p = 模拟放杯    r = 模拟取杯    t = 切换    s = 查询状态
 *   v = 外设自检    b = 试听提示音  n = 网络状态  w = 刷新天气  h = 帮助
 */
static void console_task(void *arg)
{
    (void)arg;

    const uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity    = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &cfg));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0));

    ESP_LOGI(TAG, "控制台就绪：p=放杯  r=取杯  t=切换  s=状态  v=自检  b=试听  c=温度  n=网络  w=天气  h=帮助");

    uint8_t ch;
    while (true) {
        if (uart_read_bytes(UART_NUM_0, &ch, 1, portMAX_DELAY) != 1) {
            continue;
        }
        switch (ch) {
        case 'p': case 'P':
            cup_service_sim_set(true);
            break;
        case 'r': case 'R':
            cup_service_sim_set(false);
            break;
        case 't': case 'T':
            cup_service_sim_set(!cup_service_present());
            break;
        case 's': case 'S': {
            cup_run_state_t st;
            uint32_t remain = 0;
            control_get_snapshot(&st, &remain);
            ESP_LOGI(TAG, "状态：%s | 剩余 %u 秒 | 杯垫上%s",
                     control_state_name(st), (unsigned)remain,
                     cup_service_present() ? "有水杯" : "无水杯");
            break;
        }
        case 'v': case 'V': {
            ESP_LOGI(TAG, "开始外设自检（Flash / WS2812 / 红外 / 摇杆 / 温度 / 音频）……");
            /* 存储服务已挂载时说明 Flash 读写正常，跳过会擦除扇区的裸自检（避免破坏文件系统）；
             * 未挂载（空片/未接线）时才做破坏性自检。 */
            esp_err_t e_flash = storage_is_mounted() ? ESP_OK : bsp_w25q64_selftest();
            esp_err_t e_led   = bsp_ws2812_selftest();
            esp_err_t e_ir    = (bsp_ir_init() == ESP_OK) ? bsp_ir_selftest()
                                                          : ESP_ERR_INVALID_STATE;
            esp_err_t e_joy   = (bsp_joystick_init() == ESP_OK) ? bsp_joystick_selftest()
                                                                : ESP_ERR_INVALID_STATE;
            esp_err_t e_temp  = (bsp_ds18b20_init() == ESP_OK) ? bsp_ds18b20_selftest()
                                                               : ESP_ERR_INVALID_STATE;
            esp_err_t e_voice = voice_selftest();
            esp_err_t e_lcd   = bsp_lcd_selftest();
            ESP_LOGI(TAG, "自检汇总：W25Q64=%s  WS2812=%s  红外=%s  摇杆=%s  温度=%s  音频=%s  屏幕=%s",
                     (e_flash == ESP_OK) ? (storage_is_mounted() ? "PASS(已挂载)" : "PASS") : "FAIL/未接",
                     (e_led == ESP_OK) ? "PASS" : "FAIL",
                     (e_ir == ESP_OK) ? "PASS" : "FAIL/未接",
                     (e_joy == ESP_OK) ? "PASS" : "FAIL/未接",
                     (e_temp == ESP_OK) ? "PASS" : "FAIL/未接",
                     (e_voice == ESP_OK) ? "PASS" : "FAIL",
                     (e_lcd == ESP_OK) ? "PASS(请目视确认)" : "FAIL/未接");
            break;
        }
        case 'b': case 'B':
            /* 单独试听提示音（"叮咚"），用于验证音频通路 */
            voice_play_slot(VOICE_SLOT_TIMEOUT);
            ESP_LOGI(TAG, "试听提示音（叮咚）……");
            break;
        case 'n': case 'N': {
            network_status_t ns;
            network_get_status(&ns);
            ESP_LOGI(TAG, "网络：凭据=%s  WiFi=%s  时间=%s",
                     ns.creds_configured ? "有" : "无",
                     ns.wifi_connected ? "已连接" : "未连接",
                     ns.time_valid ? "已同步" : "未同步");
            if (ns.weather_valid) {
                ESP_LOGI(TAG, "天气：%s %.1f°C %s（图标 W%u）", ns.weather.city,
                         (double)ns.weather.temperature_c,
                         weather_wmo_desc(ns.weather.wmo_code),
                         (unsigned)ns.weather.icon_index);
            } else {
                ESP_LOGI(TAG, "天气：暂无数据（WiFi 连接后自动获取，或敲 w 手动刷新）");
            }
            break;
        }
        case 'w': case 'W':
            ESP_LOGI(TAG, "正在刷新天气（需要 WiFi 已连接）……");
            if (weather_refresh() == ESP_OK) {
                ESP_LOGI(TAG, "天气刷新完成，敲 n 查看");
            } else {
                ESP_LOGW(TAG, "天气刷新失败：检查 WiFi 是否已连接（敲 n 查看状态）");
            }
            break;
        case 'c': case 'C':
            s_temp_valid = screen_get_temperature((float *)&s_temp_c, NULL);
            if (s_temp_valid) {
                ESP_LOGI(TAG, "当前温度：%.2f°C", (double)s_temp_c);
            } else {
                ESP_LOGW(TAG, "温度不可读（未接 DS18B20 或尚无读数）");
            }
            break;
        case 'h': case 'H':
            ESP_LOGI(TAG, "p=放杯  r=取杯  t=切换  s=状态  v=外设自检  b=试听  c=温度  n=网络状态  w=刷新天气  h=帮助（也可按板上 BOOT 键切换）");
            break;
        default:
            break;
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, " 智能提醒喝水杯垫 固件 v%d.%d（ESP-IDF %s）",
             APP_FW_VERSION_MAJOR, APP_FW_VERSION_MINOR, esp_get_idf_version());
    ESP_LOGI(TAG, " 放杯 -> 倒计时 -> 声光提醒 -> 取杯停止（全模块实装）");
    ESP_LOGI(TAG, "==================================================");

    /* 各模块初始化；缺失外设自动降级，不阻塞启动 */
    ESP_ERROR_CHECK(storage_init());
    ESP_ERROR_CHECK(cup_service_init());
    ESP_ERROR_CHECK(light_init());
    esp_err_t audio_error = voice_init();
    if (audio_error != ESP_OK) ESP_LOGW(TAG, "音频不可用，继续运行：%s", esp_err_to_name(audio_error));
    /* 应用用户设置：音量（设置未提供时保持默认 80%） */
    {
        storage_settings_t st;
        if (storage_settings_read(&st) == ESP_OK && st.volume_valid) {
            voice_set_volume(st.volume);
        }
    }
    ESP_ERROR_CHECK(screen_init());
    ESP_ERROR_CHECK(network_init());
    ESP_ERROR_CHECK(input_init());
    input_task_start(); /* 按键处理任务 */
    ESP_ERROR_CHECK(ble_service_init()); /* 蓝牙 GATT 服务 */

    /* 开机语音：优先外部资源，缺失时回退内置提示音。 */
    voice_play_slot(VOICE_SLOT_BOOT);

    /* 核心任务：检测与提醒处理（状态机） */
    control_task_start();

    /* 温度采集（每 30 秒一次，供控制台 c 查询与将来界面显示） */
    xTaskCreate(temp_task, "temp", 3072, NULL, 2, NULL);

    /* 调试控制台 */
    xTaskCreate(console_task, "console", 12288, NULL, 2, NULL); /* 12KB 栈：w 命令需容纳 TLS 握手 */

    ESP_LOGI(TAG, "初始化完毕，等待操作……");
}
