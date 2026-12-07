/*
 * 天气代码映射（network 组件内部模块，纯逻辑，可主机端单元测试）
 *
 * WMO 天气代码（Open-Meteo 返回）→ 图标索引（0~39，对应资源槽位 W0~W39 = ID 21~60）。
 *
 * 图标语义 v0.1（草案）：40 个天气图标的含义此前未在资源规范中定义，
 * 本表给出前 19 个常用图标的约定顺序，App 端按此顺序准备图标；
 * W19~W39 预留给扩展（空气质量、沙尘、台风等）。
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief WMO 代码 → 图标索引（0~39） */
uint8_t weather_wmo_to_icon(uint8_t wmo);

/** @brief WMO 代码 → 中文描述（用于日志与界面文案） */
const char *weather_wmo_desc(uint8_t wmo);

#ifdef __cplusplus
}
#endif