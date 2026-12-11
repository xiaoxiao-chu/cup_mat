/*
 * 摇杆输入服务实现（按键处理 Task）
 */
#include "input.h"

#include "app_config.h"
#include "bsp_joystick.h"

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

static const char *TAG = "input";

static QueueHandle_t s_events;
static volatile input_key_t s_last_key = INPUT_KEY_NONE;
static volatile uint16_t s_last_raw = 0;

static input_key_t classify(uint16_t raw)
{
    if (raw < APP_JOY_RAW_NONE_MAX) {
        return INPUT_KEY_NONE;
    }
    if (raw < APP_JOY_RAW_UP_MAX) {
        return INPUT_KEY_UP;
    }
    if (raw < APP_JOY_RAW_SET_MAX) {
        return INPUT_KEY_SET;
    }
    if (raw < APP_JOY_RAW_LEFT_MAX) {
        return INPUT_KEY_LEFT;
    }
    if (raw < APP_JOY_RAW_RIGHT_MAX) {
        return INPUT_KEY_RIGHT;
    }
    return INPUT_KEY_DOWN;
}

static const char *key_name(input_key_t key)
{
    switch (key) {
    case INPUT_KEY_UP:    return "上";
    case INPUT_KEY_DOWN:  return "下";
    case INPUT_KEY_LEFT:  return "左";
    case INPUT_KEY_RIGHT: return "右";
    case INPUT_KEY_SET:   return "中键";
    default:              return "无";
    }
}

static void input_task(void *arg)
{
    (void)arg;

    input_key_t stable = INPUT_KEY_NONE;
    input_key_t candidate = INPUT_KEY_NONE;
    uint32_t candidate_cnt = 0;

    /* 防御：若系统节拍低于采样周期（如 100Hz tick 时 5ms 换算为 0），
     * 至少延时 1 tick，避免任务退化为忙循环饿死空闲任务。 */
    TickType_t period = pdMS_TO_TICKS(APP_INPUT_SAMPLE_PERIOD_MS);
    if (period == 0) {
        period = 1;
    }

    ESP_LOGI(TAG, "按键处理任务启动（%d ms 采样，去抖 %d 次）",
             APP_INPUT_SAMPLE_PERIOD_MS, APP_INPUT_DEBOUNCE_SAMPLES);

    while (true) {
        uint16_t raw = 0;
        if (bsp_joystick_read_raw(&raw) == ESP_OK) {
            s_last_raw = raw;
            input_key_t key = classify(raw);

            if (key == stable) {
                candidate = key;
                candidate_cnt = 0;
            } else if (key == candidate) {
                if (candidate_cnt < 1000) {
                    candidate_cnt++;
                }
            } else {
                candidate = key;
                candidate_cnt = 1;
            }

            if (candidate_cnt >= APP_INPUT_DEBOUNCE_SAMPLES && candidate != stable) {
                stable = candidate;
                s_last_key = stable;
                if (stable != INPUT_KEY_NONE) {
                    if (s_events) xQueueSend(s_events, &stable, 0);
                    ESP_LOGI(TAG, "按键事件：%s（raw=%u）",
                             key_name(stable), (unsigned)raw);
                }
            }
        }
        vTaskDelay(period);
    }
}

esp_err_t input_init(void)
{
    s_events = xQueueCreate(8, sizeof(input_key_t));
    if (!s_events) return ESP_ERR_NO_MEM;
    esp_err_t err = bsp_joystick_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "摇杆驱动初始化失败：%s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "摇杆输入服务就绪（分档阈值见 app_config.h，接入实物后需标定）");
    return ESP_OK;
}

void input_task_start(void)
{
    xTaskCreate(input_task, "input", 3072, NULL, 3, NULL);
}

input_key_t input_get_last_key(void)
{
    return s_last_key;
}

uint16_t input_get_last_raw(void)
{
    return s_last_raw;
}
bool input_poll_event(input_key_t *key) {
    return key && s_events && xQueueReceive(s_events, key, 0) == pdTRUE;
}
