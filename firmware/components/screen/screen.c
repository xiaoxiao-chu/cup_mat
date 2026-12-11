#include "screen.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "bsp_lcd.h"
#include "input.h"
#include "network.h"
#include "storage.h"
#include "voice.h"
#include "weather_code.h"
#include "ui_renderer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static ui_view_t s_view;
static bool s_lcd_ok;
static uint8_t s_brightness = 60;
static bool s_night;
static const char *modes[] = {"关闭", "常亮", "彩虹", "呼吸", "星光"};

bool screen_is_ready(void) { return s_lcd_ok; }
void screen_update_state(cup_run_state_t state, uint32_t remaining) {
    portENTER_CRITICAL(&s_mux);
    s_view.state = (unsigned)state; s_view.remaining = remaining;
    if (state == CUP_STATE_COUNTING && remaining > s_view.total) s_view.total = remaining;
    if (state != CUP_STATE_COUNTING) s_view.total = 0;
    portEXIT_CRITICAL(&s_mux);
}
void screen_set_brightness(uint8_t percent, bool night) {
    portENTER_CRITICAL(&s_mux); s_brightness = percent; s_night = night; portEXIT_CRITICAL(&s_mux);
}
void screen_set_temperature(bool valid, float value) {
    portENTER_CRITICAL(&s_mux);
    s_view.temp_valid = valid; s_view.temperature = value;
    if (valid && value >= 50) s_view.overheat = true;
    else if (valid && value < 45) s_view.overheat = false;
    if (!valid) s_view.overheat = false;
    portEXIT_CRITICAL(&s_mux);
}
bool screen_get_temperature(float *celsius, bool *overheat) {
    portENTER_CRITICAL(&s_mux);
    bool valid = s_view.temp_valid;
    if (celsius) *celsius = s_view.temperature;
    if (overheat) *overheat = s_view.overheat;
    portEXIT_CRITICAL(&s_mux); return valid;
}

typedef struct { uint16_t ids[4]; storage_file_t *files[4]; unsigned count; } frame_files_t;
static bool read_resource(void *context, uint16_t slot, uint32_t offset, void *buf, size_t len) {
    frame_files_t *f = context;
    unsigned i;
    for (i = 0; i < f->count; ++i) if (f->ids[i] == slot) break;
    if (i == f->count) {
        if (i == 4) return false;
        f->ids[i] = slot; f->files[i] = NULL; ++f->count;
        storage_open_read(slot, &f->files[i]);
    }
    size_t got = 0;
    return f->files[i] && storage_seek(f->files[i], offset) == ESP_OK &&
           storage_read(f->files[i], buf, len, &got) == ESP_OK && got == len;
}

static void fill_lines(ui_view_t *v, const storage_settings_t *draft, const char *feedback) {
    memset(v->lines, 0, sizeof(v->lines));
    time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm);
    if (network_time_valid()) strftime(v->clock, sizeof(v->clock), "%m-%d %H:%M", &tm);
    else strcpy(v->clock, "--:--");
    v->wifi = network_is_connected();
    if (v->page == 0) {
        if (v->temp_valid) snprintf(v->lines[0], sizeof(v->lines[0]), "机身温度 %.1f°C", (double)v->temperature);
        else strcpy(v->lines[0], "温度传感器未接");
    } else if (v->page == 1) {
        weather_info_t wi;
        v->weather_valid = weather_get(&wi) == ESP_OK;
        if (!v->weather_valid) { strcpy(v->lines[0], "暂无天气数据"); strcpy(v->lines[1], "请通过手机配置网络与城市"); return; }
        v->weather_icon = wi.icon_index;
        snprintf(v->lines[0], sizeof(v->lines[0]), "%s %.1f°C %s", wi.city, (double)wi.temperature_c, weather_wmo_desc(wi.wmo_code));
        if (wi.humidity_valid) snprintf(v->lines[1], sizeof(v->lines[1]), "湿度 %.0f%%", (double)wi.humidity_percent);
        else strcpy(v->lines[1], "湿度暂无数据");
        const char *days[] = {"今天", "明天", "后天"};
        for (unsigned i = 0; i < wi.day_count && i < 3; ++i)
            snprintf(v->lines[i + 2], sizeof(v->lines[i + 2]), "%s %.0f~%.0f°C %s", days[i], (double)wi.days[i].low_c,
                     (double)wi.days[i].high_c, weather_wmo_desc(wi.days[i].wmo_code));
    } else {
        snprintf(v->lines[0], sizeof(v->lines[0]), "提醒间隔 %u 分钟", (unsigned)draft->interval_minutes);
        snprintf(v->lines[1], sizeof(v->lines[1]), "音量 %u%%", (unsigned)draft->volume);
        snprintf(v->lines[2], sizeof(v->lines[2]), "亮度 %u%%", (unsigned)draft->brightness);
        snprintf(v->lines[3], sizeof(v->lines[3]), "灯效 %s", modes[draft->light_mode <= 4 ? draft->light_mode : 0]);
        snprintf(v->lines[4], sizeof(v->lines[4]), "夜间调暗 %s  %s", draft->night_enabled ? "开" : "关", feedback);
    }
}

static void load_draft(storage_settings_t *d) {
    memset(d, 0, sizeof(*d)); storage_settings_read(d);
    if (!d->interval_valid) d->interval_minutes = 45;
    if (!d->volume_valid) d->volume = 80;
    if (!d->brightness_valid) d->brightness = 60;
    if (!d->light_mode_valid) d->light_mode = 2;
    if (!d->night_valid) d->night_enabled = true;
}

static void ui_task(void *arg) {
    (void)arg;
    ui_view_t view = {0}; storage_settings_t draft; load_draft(&draft);
    unsigned page = 0, selected = 0; bool editing = false;
    const char *feedback = "";
    for (;;) {
        input_key_t key;
        bool changed = false;
        while (input_poll_event(&key)) {
            changed = true;
            if (!editing) {
                if (key == INPUT_KEY_UP) page = (page + 1) % 3;
                if (key == INPUT_KEY_DOWN) page = (page + 2) % 3;
                if (key == INPUT_KEY_SET && page == 2) { load_draft(&draft); editing = true; feedback = ""; }
            } else {
                if (key == INPUT_KEY_LEFT) selected = (selected + 4) % 5;
                if (key == INPUT_KEY_RIGHT) selected = (selected + 1) % 5;
                int delta = key == INPUT_KEY_UP ? 5 : (key == INPUT_KEY_DOWN ? -5 : 0);
                if (delta) {
                    int value;
                    if (selected == 0) { value = draft.interval_minutes + delta; draft.interval_minutes = (uint16_t)(value < 5 ? 5 : (value > 180 ? 180 : value)); }
                    if (selected == 1) { value = draft.volume + delta; draft.volume = (uint8_t)(value < 0 ? 0 : (value > 100 ? 100 : value)); voice_set_volume(draft.volume); voice_play_slot(VOICE_SLOT_CUP_PLACED); }
                    if (selected == 2) { value = draft.brightness + delta; draft.brightness = (uint8_t)(value < 0 ? 0 : (value > 100 ? 100 : value)); }
                    if (selected == 3) draft.light_mode = (uint8_t)((draft.light_mode + (delta > 0 ? 1 : 4)) % 5);
                    if (selected == 4) draft.night_enabled = !draft.night_enabled;
                }
                if (key == INPUT_KEY_SET) {
                    draft.interval_valid = draft.volume_valid = draft.brightness_valid = draft.light_mode_valid = draft.night_valid = true;
                    /* Apply only fields edited on this page; preserve concurrently changed WiFi/city. */
                    draft.wifi_valid = draft.city_valid = false;
                    esp_err_t err = storage_settings_update(&draft);
                    feedback = err == ESP_OK ? "已保存" : "保存失败";
                    editing = err != ESP_OK;
                }
            }
        }
        if (!editing) load_draft(&draft);
        portENTER_CRITICAL(&s_mux); view = s_view; uint8_t brightness = s_brightness; bool night = s_night; portEXIT_CRITICAL(&s_mux);
        view.page = page; view.selected = selected; view.editing = editing; view.night = night;
        fill_lines(&view, &draft, feedback);
        if (s_lcd_ok) {
            bsp_lcd_set_brightness(editing ? draft.brightness : brightness, night);
            frame_files_t files = {0}; uint16_t row[UI_WIDTH];
            for (unsigned y = 0; y < UI_HEIGHT; ++y) {
                ui_render_row(&view, y, row, read_resource, &files);
                if (bsp_lcd_draw_bitmap(0, (uint16_t)y, UI_WIDTH, 1, row) != ESP_OK) break;
                if ((y % 16) == 0) vTaskDelay(1);
            }
            for (unsigned i = 0; i < files.count; ++i) if (files.files[i]) storage_close(files.files[i]);
        } else if (changed) ESP_LOGI("screen", "界面 page=%u editing=%d：%s", page, editing, view.lines[0]);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

esp_err_t screen_init(void) {
    s_lcd_ok = bsp_lcd_init() == ESP_OK;
    if (!s_lcd_ok) ESP_LOGW("screen", "显示未就绪：需要厂家NV3007初始化序列；页面逻辑仍运行");
    return xTaskCreate(ui_task, "ui", 8192, NULL, 2, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
