#pragma once
#include <stdbool.h>
#include <stdint.h>
void light_pattern(uint8_t mode, uint8_t brightness, bool night, bool alert,
                   uint32_t now_ms, unsigned led, uint8_t rgb[3]);
