/*
 * 语音服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图音频播放 Task）：按槽位播放提示音、音量控制、停止。
 *
 * 当前阶段（v0.2）：播放嵌入固件内的三条演示提示音，走完整 WAV 解析与
 * DAC 播放链路，用于无外部 Flash 阶段的实机验证。
 * 正式版本：数据源改为外部 Flash 上的资源文件（/flash 内 voice 槽位文件，
 * 带资源头与 CRC，见《资源格式与槽位表》），播放引擎不变。
 */
#pragma once

#include "esp_err.h"
#include "cup_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化语音服务（DAC 通道 + 播放任务） */
esp_err_t voice_init(void);

/** @brief 请求播放指定槽位的提示音（非阻塞，异步播放在播放任务中执行；可打断当前播放） */
void voice_play_slot(voice_slot_t slot);

/** @brief 停止当前播放（含清空未处理的播放请求） */
void voice_stop(void);

/** @brief 设置音量（0~100，默认 80；对下一次开始的播放生效） */
void voice_set_volume(uint8_t percent);

/** @brief 读取当前音量（0~100） */
uint8_t voice_get_volume(void);

/** @brief 自检：播放一段测试音并等待结束（阻塞约 1 秒），返回播放通路状态 */
esp_err_t voice_selftest(void);

#ifdef __cplusplus
}
#endif