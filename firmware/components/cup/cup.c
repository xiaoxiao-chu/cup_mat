/*
 * 放杯检测服务实现
 *
 * 两种后端（由 app_config.h 的 APP_CUP_BACKEND_IR 选择）：
 *   0 = 模拟后端：控制台 p/r 或 BOOT 键切换（无红外硬件阶段的默认）
 *   1 = 红外后端：每 10ms 经 bsp_ir 读取一次对射状态（读取时点灯 100µs）
 *
 * 共用部分：服务层去抖 —— 连续 N 次采样一致才确认状态变化，并生成
 * 放杯/取杯边沿事件交给 control 任务。实物阶段的去抖参数需按
 * 透明杯/环境光下的实测结果调整（APP_CUP_DEBOUNCE_SAMPLES）。
 */
#include "cup.h"

#include "app_config.h"

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if APP_CUP_BACKEND_IR
#include "bsp_ir.h"
#elif (APP_SIM_CUP_BUTTON_GPIO >= 0)
#include "driver/gpio.h"
#endif

static const char *TAG = "cup";

#if !APP_CUP_BACKEND_IR
/* ---- 模拟后端状态（控制台任务写、control 任务读，用临界区保护） ---- */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_sim_present = false;

#if (APP_SIM_CUP_BUTTON_GPIO >= 0)
/* BOOT 键按下计数，用于产生"按一次切换一次"的效果 */
static uint32_t s_btn_low_cnt = 0;
static bool s_btn_latched = false;
#endif
#endif

/* ---- 去抖状态（两个后端共用） ---- */
static bool s_present_debounced = false;
static bool s_candidate = false;
static uint32_t s_stable_cnt = 0;

#if !APP_CUP_BACKEND_IR
static bool sim_get(void)
{
    taskENTER_CRITICAL(&s_mux);
    bool v = s_sim_present;
    taskEXIT_CRITICAL(&s_mux);
    return v;
}

void cup_service_sim_set(bool present)
{
    taskENTER_CRITICAL(&s_mux);
    s_sim_present = present;
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "模拟放杯状态 -> %s", present ? "已放杯" : "已取杯");
}
#else
void cup_service_sim_set(bool present)
{
    (void)present;
    ESP_LOGW(TAG, "当前为红外后端，模拟放杯命令无效（改回模拟请将 APP_CUP_BACKEND_IR 设为 0）");
}
#endif

esp_err_t cup_service_init(void)
{
#if APP_CUP_BACKEND_IR
    esp_err_t err = bsp_ir_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "红外对射初始化失败：%s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "放杯检测服务初始化（红外对射后端，去抖 %d 次）",
             APP_CUP_DEBOUNCE_SAMPLES);
#else
#if (APP_SIM_CUP_BUTTON_GPIO >= 0)
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << APP_SIM_CUP_BUTTON_GPIO,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BOOT 键 GPIO 初始化失败：%s", esp_err_to_name(err));
        return err;
    }
#endif
    ESP_LOGI(TAG, "放杯检测服务初始化（模拟后端：控制台 p/r 或 BOOT 键；实物红外待接入）");
#endif
    return ESP_OK;
}

cup_edge_t cup_service_poll(void)
{
#if !APP_CUP_BACKEND_IR
#if (APP_SIM_CUP_BUTTON_GPIO >= 0)
    /* BOOT 键：按住达到去抖次数后触发一次切换（松开前不重复触发） */
    if (gpio_get_level(APP_SIM_CUP_BUTTON_GPIO) == 0) {
        s_btn_low_cnt++;
        if (s_btn_low_cnt >= APP_CUP_DEBOUNCE_SAMPLES && !s_btn_latched) {
            s_btn_latched = true;
            cup_service_sim_set(!sim_get());
        }
    } else {
        s_btn_low_cnt = 0;
        s_btn_latched = false;
    }
#endif
    bool raw = sim_get();
#else
    bool raw = bsp_ir_read_blocked(); /* true = 光束被遮挡 = 杯在 */
#endif

    /* 去抖：连续 APP_CUP_DEBOUNCE_SAMPLES 次采样与当前稳定状态不同才确认变化 */
    cup_edge_t edge = CUP_EDGE_NONE;
    if (raw == s_present_debounced) {
        s_candidate = raw;
        s_stable_cnt = 0;
        return CUP_EDGE_NONE;
    }
    if (raw != s_candidate) {
        s_candidate = raw;
        s_stable_cnt = 1;
    } else if (s_stable_cnt < 0xFFFFFFFFu) {
        s_stable_cnt++;
    }
    if (s_stable_cnt >= APP_CUP_DEBOUNCE_SAMPLES) {
        s_present_debounced = s_candidate;
        edge = s_present_debounced ? CUP_EDGE_PLACED : CUP_EDGE_REMOVED;
        ESP_LOGI(TAG, "%s", s_present_debounced ? "检测到放杯" : "检测到取杯");
    }
    return edge;
}

bool cup_service_present(void)
{
    return s_present_debounced;
}