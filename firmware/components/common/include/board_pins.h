/*
 * 板级引脚分配 —— 全工程唯一出处（以原理图 v1.1 为准）
 *
 * 规则：任何模块不得私自定义 GPIO 编号，一律引用本文件。
 *       改板、改接线时只改这里。
 */
#pragma once

/* ---- 屏幕 NV3007 142×428 SPI（无 CS，数据/命令由 DC 区分） ---- */
#define BOARD_PIN_LCD_MOSI   23
#define BOARD_PIN_LCD_SCK    18
#define BOARD_PIN_LCD_DC     21
#define BOARD_PIN_LCD_RST    22
#define BOARD_PIN_LCD_BL     17

/* ---- 外部 Flash W25Q64（8MB，SPI3_HOST） ---- */
#define BOARD_PIN_FLASH_CS   27
#define BOARD_PIN_FLASH_SCK  14
#define BOARD_PIN_FLASH_MISO 19
#define BOARD_PIN_FLASH_MOSI 13

/* ---- 红外对射（IR333C + PT334-6C） ---- */
#define BOARD_PIN_IR_TX      32
#define BOARD_PIN_IR_RX      35

/* ---- 五向摇杆（单路 ADC 电阻梯） ---- */
#define BOARD_PIN_KEY_MULT   34

/* ---- 音频（ESP32 内置 DAC -> FM8002A） ---- */
#define BOARD_PIN_AUDIO_DAC  25
#define BOARD_PIN_AUDIO_EN   26

/* ---- 其它外设 ---- */
#define BOARD_PIN_DS18B20    16
#define BOARD_PIN_WS2812     4
#define BOARD_WS2812_COUNT   4

/* ---- 开发板 BOOT 键（无外设阶段模拟放杯用；实物板可不用） ---- */
#define BOARD_PIN_SIM_BOOT   0