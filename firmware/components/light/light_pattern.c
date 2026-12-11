#include "light_pattern.h"

void light_pattern(uint8_t mode, uint8_t brightness, bool night, bool alert,
                   uint32_t now_ms, unsigned led, uint8_t rgb[3])
{
    unsigned r = 0, g = 0, b = 0;
    if (alert) {
        if ((now_ms / 500u) % 2u == 0) { r = 255; g = 96; }
    } else if (mode == 1) { r = 255; g = 180; b = 90; }
    else if (mode == 2) {
        unsigned hue = (now_ms / 15u + led * 64u) % 768u;
        if (hue < 256) { r = 255 - hue; g = hue; }
        else if (hue < 512) { g = 511 - hue; b = hue - 256; }
        else { b = 767 - hue; r = hue - 512; }
    } else if (mode == 3) {
        unsigned phase = (now_ms / 8u) % 512u;
        unsigned strength = phase < 256 ? phase : 511 - phase;
        r = strength / 3; g = strength * 2 / 3; b = strength;
    } else if (mode == 4) {
        unsigned tick = now_ms / 180u;
        if (((tick * 1103515245u + 12345u) >> 16) % 4u == led) {
            r = 170; g = 210; b = 255;
        }
    }
    unsigned scale = brightness > 100 ? 100 : brightness;
    if (night) scale /= 2;
    rgb[0] = (uint8_t)(r * scale / 100);
    rgb[1] = (uint8_t)(g * scale / 100);
    rgb[2] = (uint8_t)(b * scale / 100);
}
