/*
 * FreeRTOS.h 主机端替身（仅供 test/host 单元测试编译使用）
 *
 * FatFs 配置头在启用线程安全时引用 portTICK_PERIOD_MS；
 * 实际同步原语由 ESP-IDF 的 port/linux/ffsystem.c（pthread）提供。
 */
#pragma once

#define portTICK_PERIOD_MS 1