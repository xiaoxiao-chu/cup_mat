#include "ui_renderer.h"
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t code; uint8_t width; uint16_t rows[16]; } ui_glyph_t;
#include "ui_font.inc"

static uint32_t next_utf8(const unsigned char **p)
{
    uint32_t c = *(*p)++;
    unsigned n = 0;
    if (c >= 0xC0 && c < 0xE0) { c &= 31; n = 1; }
    else if (c >= 0xE0 && c < 0xF0) { c &= 15; n = 2; }
    else if (c >= 0xF0) { c &= 7; n = 3; }
    while (n-- && **p) { c = (c << 6) | (*(*p)++ & 63); }
    return c;
}

static uint32_t font_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static bool external_font_row(ui_resource_read_t read, void *ctx, uint32_t code, unsigned row, uint16_t *bits) {
    uint8_t header[8], record[4], value[2];
    if (!read || !read(ctx, 61, 0, header, sizeof(header)) || memcmp(header, "CFN1", 4)) return false;
    uint32_t count = font_u32(header + 4);
    if (count == 0 || count > 58000 || row >= 16) return false;
    uint32_t low = 0, high = count;
    while (low < high) {
        uint32_t m = (low + high) / 2;
        if (!read(ctx, 61, 8 + m * 36, record, sizeof(record))) return false;
        if (font_u32(record) < code) low = m + 1; else high = m;
    }
    if (low >= count || !read(ctx, 61, 8 + low * 36, record, sizeof(record)) || font_u32(record) != code ||
        !read(ctx, 61, 12 + low * 36 + row * 2, value, sizeof(value))) return false;
    *bits = (uint16_t)(value[0] | (value[1] << 8)); return true;
}

static void text(uint16_t *out, unsigned y, int x, int top, const char *s, uint16_t color, ui_resource_read_t read, void *ctx)
{
    if ((int)y < top || (int)y >= top + 16) return;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && x < UI_WIDTH) {
        uint32_t code = next_utf8(&p);
        const ui_glyph_t *g = NULL;
        size_t low = 0, high = sizeof(ui_glyphs) / sizeof(ui_glyphs[0]);
        while (low < high) {
            size_t m = (low + high) / 2;
            if (ui_glyphs[m].code < code) low = m + 1; else high = m;
        }
        if (low < sizeof(ui_glyphs) / sizeof(ui_glyphs[0]) && ui_glyphs[low].code == code) g = &ui_glyphs[low];
        unsigned width = code < 128 ? 8 : 16;
        uint16_t bits = g ? g->rows[y - (unsigned)top] : 0x7FFE;
        if (!g) external_font_row(read, ctx, code, y - (unsigned)top, &bits);
        for (unsigned i = 0; i < width; ++i)
            if (x + (int)i >= 0 && x + (int)i < UI_WIDTH && (bits & (0x8000u >> i))) out[x + i] = color;
        x += (int)width;
    }
}

static uint16_t rgb(unsigned r, unsigned g, unsigned b) { return (uint16_t)(((r & 248) << 8) | ((g & 252) << 3) | (b >> 3)); }

#define TEXT(out,y,x,top,s,color) text(out,y,x,top,s,color,read,ctx)

void ui_render_row(const ui_view_t *v, unsigned y, uint16_t out[UI_WIDTH], ui_resource_read_t read, void *ctx)
{
    uint8_t bytes[UI_WIDTH * 2];
    for (unsigned x = 0; x < UI_WIDTH; ++x) out[x] = 0x1084;
    if (v->page == 0) {
        if (read && read(ctx, 1, y * UI_WIDTH * 2u, bytes, sizeof(bytes)))
            for (unsigned x = 0; x < UI_WIDTH; ++x) out[x] = (uint16_t)(bytes[x * 2] | ((uint16_t)bytes[x * 2 + 1] << 8));
        bool face = y >= 1 && y < 141 && read && read(ctx, (uint16_t)(2 + v->state), (y - 1) * 480u, bytes, 480);
        if (face) {
            for (unsigned x = 0; x < 160; ++x) out[x] = rgb(bytes[x * 3], bytes[x * 3 + 1], bytes[x * 3 + 2]);
        } else {
            for (int x = 0; x < 160; ++x) {
                int dx = x - 80, dy = (int)y - 71;
                if (dx * dx + dy * dy < 54 * 54) out[x] = v->state == 2 ? 0xFC60 : 0x459B;
                if (y >= 54 && y <= 62 && ((x >= 56 && x <= 63) || (x >= 97 && x <= 104))) out[x] = 0xFFFF;
                if (y >= 89 && y <= 93 && x >= 61 && x <= 99) out[x] = 0xFFFF;
            }
        }
        TEXT(out, y, 176, 7, v->clock, 0xBDF7);
        TEXT(out, y, 176, 32, v->state == 0 ? "等待放杯" : (v->state == 1 ? "喝水倒计时" : "该喝水啦"), 0xFFFF);
        char count[32];
        if (v->state == 1) snprintf(count, sizeof(count), "%02u:%02u", v->remaining / 60, v->remaining % 60);
        else snprintf(count, sizeof(count), "%s", v->state == 0 ? "放杯后自动开始" : "取杯停止提醒");
        TEXT(out, y, 176, 58, count, 0x67FF);
        TEXT(out, y, 176, 85, v->lines[0], 0xBDF7);
        TEXT(out, y, 176, 109, v->wifi ? "网络已连接" : "离线运行", 0xBDF7);
        if (y >= 133 && y < 138) {
            unsigned progress = v->state == 1 && v->total ? (unsigned)((uint64_t)v->remaining * 236 / v->total) : 0;
            if (progress > 236) progress = 236;
            for (unsigned x = 176; x < 412; ++x) out[x] = x - 176 < progress ? 0x67FF : 0x39E7;
        }
    } else {
        TEXT(out, y, 12, 4, v->page == 1 ? "天气预报" : (v->editing ? "设置：中键保存" : "设置：中键编辑"), 0x67FF);
        for (unsigned i = 0; i < 5; ++i) {
            unsigned top = 28 + i * 22;
            TEXT(out, y, 12, (int)top, v->lines[i], v->page == 2 && v->selected == i ? 0xFFE0 : 0xFFFF);
        }
        if (v->page == 1 && v->weather_valid && y >= 4 && y < 36 && read &&
            read(ctx, (uint16_t)(21 + v->weather_icon), (y - 4) * 128u, bytes, 128)) {
            for (unsigned x = 0; x < 32; ++x) {
                unsigned a = bytes[x * 4 + 3];
                uint16_t bg = out[380 + x];
                unsigned br = ((bg >> 11) & 31) * 255 / 31, bgc = ((bg >> 5) & 63) * 255 / 63, bb = (bg & 31) * 255 / 31;
                out[380 + x] = rgb((bytes[x * 4] * a + br * (255 - a)) / 255,
                    (bytes[x * 4 + 1] * a + bgc * (255 - a)) / 255, (bytes[x * 4 + 2] * a + bb * (255 - a)) / 255);
            }
        }
    }
    if (v->overheat && y >= 121) {
        for (unsigned x = 0; x < UI_WIDTH; ++x) out[x] = 0xB800;
        TEXT(out, y, 8, 124, "机身温度过高，请移开热源", 0xFFFF);
    }
}
