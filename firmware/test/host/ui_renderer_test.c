#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ui_renderer.h"
static bool image(void *ctx, uint16_t slot, uint32_t offset, void *buffer, size_t len) {
    (void)ctx; (void)offset;
    if (slot != 1) return false;
    unsigned char *p = buffer;
    for (size_t i = 0; i < len; i += 2) { p[i] = 0; p[i + 1] = 0xF8; }
    return true;
}
int main(int argc, char **argv) {
    struct { uint16_t before; uint16_t pixels[UI_WIDTH]; uint16_t after; } guarded;
    guarded.before = 0x1234; guarded.after = 0x5678;
    ui_view_t view = {0};
    strcpy(view.clock, "12-11 16:30"); strcpy(view.lines[0], "机身温度 25.0°C");
    for (unsigned page = 0; page < 3; ++page) {
        view.page = page;
        for (unsigned state = 0; state < 3; ++state) {
            view.state = state; view.remaining = 10; view.total = 30;
            for (unsigned y = 0; y < UI_HEIGHT; ++y) {
                ui_render_row(&view, y, guarded.pixels, image, NULL);
                assert(guarded.before == 0x1234 && guarded.after == 0x5678);
            }
        }
    }
    view.page = 0; ui_render_row(&view, 120, guarded.pixels, image, NULL);
    assert(guarded.pixels[420] == 0xF800); /* RGB565 little-endian resource */
    view.overheat = true; ui_render_row(&view, 122, guarded.pixels, NULL, NULL);
    assert(guarded.pixels[0] == 0xB800); /* Warning survives any page/resource */
    if (argc > 1) {
        const char *weather[] = {"武汉 18.5°C 晴", "湿度 55%", "今天 12~20°C 晴", "明天 11~19°C 多云", "后天 10~18°C 小雨"};
        const char *settings[] = {"提醒间隔 45 分钟", "音量 80%", "亮度 60%", "灯效 彩虹", "夜间调暗 开  已保存"};
        for (unsigned page = 0; page < 3; ++page) {
            view.page = page; view.state = 1; view.remaining = 1320; view.total = 2700; view.overheat = false; view.wifi = true;
            for (unsigned i = 0; i < 5; ++i) {
                if (page == 1) strcpy(view.lines[i], weather[i]);
                else if (page == 2) strcpy(view.lines[i], settings[i]);
            }
            char filename[512]; snprintf(filename, sizeof(filename), "%s/ui-%u.ppm", argv[1], page);
            FILE *file = fopen(filename, "wb"); assert(file);
            fprintf(file, "P6\n%d %d\n255\n", UI_WIDTH, UI_HEIGHT);
            for (unsigned y = 0; y < UI_HEIGHT; ++y) {
                ui_render_row(&view, y, guarded.pixels, NULL, NULL);
                for (unsigned x = 0; x < UI_WIDTH; ++x) {
                    unsigned c = guarded.pixels[x]; unsigned char pixel[3] = {
                        (unsigned char)(((c >> 11) & 31) * 255 / 31), (unsigned char)(((c >> 5) & 63) * 255 / 63), (unsigned char)((c & 31) * 255 / 31)};
                    fwrite(pixel, 1, 3, file);
                }
            }
            fclose(file);
        }
    }
    puts("UI pages, image byte order, row bounds and temperature warning passed");
    return 0;
}
