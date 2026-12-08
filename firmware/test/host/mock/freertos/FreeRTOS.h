/*
 * FreeRTOS.h 主机端替身（仅供 test/host 单元测试编译使用）
 *
 * FatFs 配置头引用 portTICK_PERIOD_MS；storage 服务引用 portMAX_DELAY。
 * 实际同步原语由 ESP-IDF 的 port/linux/ffsystem.c（pthread）提供，
 * 其余模块的互斥量见 semphr.h 空实现。
 */
#pragma once

#include <stdint.h>

#define portTICK_PERIOD_MS 1
#define portMAX_DELAY 0xFFFFFFFFu

typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t TickType_t;

#define pdTRUE  1
#define pdFALSE 0
#define pdPASS  1
