/*
 * 界面服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图 UI 绘制 Task）：维护页面、刷新状态/剩余时间/天气等显示内容。
 * 当前使用自定义逐行渲染器；实体显示依赖厂家 NV3007 初始化序列。
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "cup_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 启动三页界面任务；面板未就绪时保留页面逻辑并报告未就绪。 */
esp_err_t screen_init(void);

/** @brief 通知界面：状态与剩余秒数发生变化 */
void screen_update_state(cup_run_state_t state, uint32_t remaining_s);
void screen_set_brightness(uint8_t percent, bool night);
void screen_set_temperature(bool valid, float celsius);
bool screen_get_temperature(float *celsius, bool *overheat);
bool screen_is_ready(void);

#ifdef __cplusplus
}
#endif
