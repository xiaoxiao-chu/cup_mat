#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define UI_WIDTH 428
#define UI_HEIGHT 142
typedef struct {
    unsigned page, state, remaining, total, selected;
    bool editing, overheat, night, wifi, temp_valid;
    float temperature;
    char clock[24];
    char lines[5][96];
    uint8_t weather_icon;
    bool weather_valid;
} ui_view_t;
typedef bool (*ui_resource_read_t)(void *context, uint16_t slot, uint32_t offset, void *buf, size_t size);
/* Pure row renderer: same code is used by the real screen and host image regression tests. */
void ui_render_row(const ui_view_t *view, unsigned y, uint16_t out[UI_WIDTH],
                   ui_resource_read_t read, void *context);
