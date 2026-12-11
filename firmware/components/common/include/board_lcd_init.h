#pragma once
/* Fill in the panel manufacturer's verified NV3007 command table here.
 * Do not mark this available until the voltage/gamma/porch commands for this exact panel are supplied.
 * Entry format: { command, byte_count, (const uint8_t[]){ data... }, delay_ms },
 * Logical orientation is 428x142 landscape. Adjust MADCTL if the module is mounted differently.
 */
#define BOARD_LCD_VENDOR_INIT_AVAILABLE 0
#define BOARD_LCD_MADCTL 0x60
#define BOARD_LCD_VENDOR_INIT_COMMANDS
