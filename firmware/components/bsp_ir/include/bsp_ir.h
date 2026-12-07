/*
 * 红外对射驱动（驱动层）
 *
 * 电路（原理图 v1.1）：
 *   - 发射管 IR333C：ESP32 IO32（IR_TX）经 330Ω 驱动，高电平点亮
 *   - 接收管 PT334-6C：集电极接 IO35（IR_RX），10kΩ 上拉至 3.3V
 *   - 接收管照到红外光时导通 → IR_RX 为低；光束被杯子遮挡 → 上拉为高
 * 注意：GPIO35 为输入专用引脚，无内部上拉，依赖板上 R10。
 *
 * 责任：引脚配置与"点灯→等待→采样→熄灯"的读取时序；不负责去抖与业务语义。
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化发射/接收引脚（幂等） */
esp_err_t bsp_ir_init(void);

/** @brief 读取一次光束状态。
 *  @return true = 光束被遮挡（杯在），false = 透光（无杯）。 */
bool bsp_ir_read_blocked(void);

/** @brief 自检：约 5 秒内持续采样并统计遮挡/透光次数。
 *  用法：运行后按提示用杯子遮挡/移开光束。
 *  @return ESP_OK 表示观测到了两种状态；ESP_FAIL 表示只见到一种（检查对准与接线）。 */
esp_err_t bsp_ir_selftest(void);

#ifdef __cplusplus
}
#endif