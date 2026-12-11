/*
 * semphr.h 主机端替身（仅供 test/host 单元测试编译使用）
 *
 * 测试为单线程场景，互斥量用空实现；接口签名与 FreeRTOS 保持一致。
 */
#pragma once

#include <stdint.h>

#include "freertos/FreeRTOS.h"

typedef int *SemaphoreHandle_t;

static inline SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    static int s_dummy;
    return &s_dummy;
}

static inline int xSemaphoreTake(SemaphoreHandle_t sem, uint32_t timeout)
{
    (void)sem;
    (void)timeout;
    return 1; /* pdTRUE */
}

static inline int xSemaphoreGive(SemaphoreHandle_t sem)
{
    (void)sem;
    return 1; /* pdTRUE */
}

#define xSemaphoreCreateRecursiveMutex xSemaphoreCreateMutex
#define xSemaphoreTakeRecursive xSemaphoreTake
#define xSemaphoreGiveRecursive xSemaphoreGive
