/*
 * 语音服务实现（v0.3：内置+文件双数据源）
 *
 * 播放链路：
 *   voice_play_slot()  ->  请求队列  ->  播放任务  ->  WAV 解析（wav_reader）
 *   -> 数字音量衰减  ->  16bit 有符号转 8bit 无符号  ->  bsp_audio_write
 *   （DAC 的 DMA 自动按 22050Hz 节流，播放任务只需"读一块、转一块、写一块"）
 *
 * 数据源（双源）：
 *   优先 = 外部 Flash 语音槽位（V1~V10 = 资源槽位 11~20，流式读取）；
 *   兜底 = 嵌入固件的内置提示音（CMake EMBED_FILES，资源未上传/存储不可用时）。
 *   两条路径共用同一播放循环，仅"取数据"方式不同。
 *
 * 打断机制：
 *   全局请求序号 s_req_seq，每次 play/stop 递增；播放循环每处理一块都对照快照，
 *   序号变了立即让路。让路时不做任何收尾动作（新播放会先 end/begin 重置
 *   DMA 状态，停止请求会负责 end + 关功放）；正常播完则等待尾音后 end + 关功放。
 */
#include "voice.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "bsp_audio.h"
#include "storage.h"
#include "pcm_convert.h"
#include "wav_reader.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "voice";

/* ---- 内置演示提示音（由 CMake EMBED_FILES 嵌入，符号名 = _binary_<文件名>_start/end） ---- */
extern const uint8_t boot_wav_start[] asm("_binary_boot_wav_start");
extern const uint8_t boot_wav_end[]   asm("_binary_boot_wav_end");
extern const uint8_t beep_wav_start[] asm("_binary_beep_wav_start");
extern const uint8_t beep_wav_end[]   asm("_binary_beep_wav_end");
extern const uint8_t bell_wav_start[] asm("_binary_bell_wav_start");
extern const uint8_t bell_wav_end[]   asm("_binary_bell_wav_end");

/* 播放格式固定值（资源规范 v0.1：语音 = 22050Hz / 16bit / 单声道 PCM） */
#define VOICE_SAMPLE_RATE_HZ 22050

/* 每次处理的采样数（约 23ms 音频），256~1024 之间均可 */
#define VOICE_CHUNK_SAMPLES 512

/* 请求队列深度：控制台/状态机偶发连点时容错，满了丢最旧以保留最新请求 */
#define VOICE_REQ_QUEUE_LEN 1

/* 停止请求用槽位 0 表示（槽位枚举从 1 开始） */
#define VOICE_REQ_STOP ((voice_slot_t)0)

typedef struct {
    voice_slot_t slot;
    uint32_t seq;
} voice_req_t;

static QueueHandle_t   s_req_q;
static volatile uint32_t s_req_seq;        /* 播放/停止请求序号，递增即令当前播放让路 */
static volatile uint8_t  s_volume = 80;
static portMUX_TYPE s_request_mux = portMUX_INITIALIZER_UNLOCKED;
static unsigned s_priority;
static volatile esp_err_t s_last_play_error = ESP_ERR_INVALID_STATE;
static unsigned slot_priority(voice_slot_t slot) {
    return slot == VOICE_SLOT_TIMEOUT || slot == VOICE_SLOT_WATER_TIP ? 3u :
        (slot <= VOICE_SLOT_CUP_REMOVED ? 2u : 1u);
}    /* 0~100 */

static const char *slot_name(voice_slot_t slot)
{
    switch (slot) {
    case VOICE_SLOT_BOOT:          return "开机提示";
    case VOICE_SLOT_CUP_PLACED:    return "放下水杯";
    case VOICE_SLOT_TIMEOUT:       return "倒计时到时";
    case VOICE_SLOT_CUP_REMOVED:   return "拿起水杯";
    case VOICE_SLOT_WEATHER_SUNNY: return "晴天提醒";
    case VOICE_SLOT_WEATHER_RAIN:  return "雨天提醒";
    case VOICE_SLOT_WATER_TIP:     return "通用饮水提醒";
    case VOICE_SLOT_MORNING:       return "早晨提醒";
    case VOICE_SLOT_NOON:          return "午间提醒";
    case VOICE_SLOT_EVENING:       return "晚间提醒";
    default:                       return "未知槽位";
    }
}

/* 槽位 -> 内置音效（演示阶段映射；正式版查外部 Flash 资源槽位表） */
static const uint8_t *slot_wav(voice_slot_t slot, size_t *len)
{
    switch (slot) {
    case VOICE_SLOT_BOOT:
        *len = (size_t)(boot_wav_end - boot_wav_start);
        return boot_wav_start;
    case VOICE_SLOT_TIMEOUT:
        *len = (size_t)(bell_wav_end - bell_wav_start);
        return bell_wav_start;
    case VOICE_SLOT_CUP_PLACED:
    case VOICE_SLOT_CUP_REMOVED:
    default:
        /* 其余槽位演示阶段统一用短"嘀"兜底 */
        *len = (size_t)(beep_wav_end - beep_wav_start);
        return beep_wav_start;
    }
}

/* ---- 数据源选择 ---- */

/* 槽位 -> 资源槽位号（《资源格式与槽位表》：V1~V10 = 11~20） */
static uint16_t slot_to_res_id(voice_slot_t slot)
{
    switch (slot) {
    case VOICE_SLOT_BOOT:          return 11;
    case VOICE_SLOT_CUP_PLACED:    return 12;
    case VOICE_SLOT_TIMEOUT:       return 13;
    case VOICE_SLOT_CUP_REMOVED:   return 14;
    case VOICE_SLOT_WEATHER_SUNNY: return 15;
    case VOICE_SLOT_WEATHER_RAIN:  return 16;
    case VOICE_SLOT_WATER_TIP:     return 17;
    case VOICE_SLOT_MORNING:       return 18;
    case VOICE_SLOT_NOON:          return 19;
    case VOICE_SLOT_EVENING:       return 20;
    default:                       return 0;
    }
}

/* 文件头读取缓冲：覆盖标准 44 字节 RIFF 头并富余（可能包含开头一段 PCM） */
#define VOICE_HDR_BUF 512

/* 统一播放源描述：文件源或内置源 */
typedef struct {
    uint32_t data_len;              /* PCM 数据字节数 */
    /* 文件源（file != NULL 时有效） */
    storage_file_t *file;
    uint8_t  hdr[VOICE_HDR_BUF];
    uint32_t hdr_pcm_off;           /* hdr 中 PCM 起始偏移（data 区落在头缓冲内时） */
    uint32_t hdr_pcm_len;           /* hdr 中已含的 PCM 字节数 */
    /* 内置源（file == NULL 时有效） */
    const uint8_t *pcm;
} voice_src_t;

/* 打开文件源：读文件头并流式解析 WAV 结构 */
static esp_err_t src_open_file(voice_slot_t slot, voice_src_t *src)
{
    memset(src, 0, sizeof(*src));

    const uint16_t res_id = slot_to_res_id(slot);
    if (res_id == 0 || !storage_is_mounted()) {
        return ESP_ERR_NOT_FOUND;
    }
    if (storage_open_read(res_id, &src->file) != ESP_OK) {
        src->file = NULL;
        return ESP_ERR_NOT_FOUND;
    }

    size_t len = 0;
    while (len < sizeof(src->hdr)) {
        size_t got = 0;
        if (storage_read(src->file, src->hdr + len, sizeof(src->hdr) - len, &got) != ESP_OK ||
            got == 0) {
            break;
        }
        len += got;
    }

    wav_stream_info_t wi;
    esp_err_t err = wav_parse_stream(src->hdr, len, &wi);
    if (err == ESP_OK &&
        (wi.format != 1 || wi.channels != 1 || wi.bits_per_sample != 16 ||
         wi.sample_rate != VOICE_SAMPLE_RATE_HZ || wi.data_len < 2 || (wi.data_len & 1U))) {
        err = ESP_ERR_INVALID_RESPONSE;
    }
    if (err != ESP_OK) {
        storage_close(src->file);
        src->file = NULL;
        return err;
    }

    src->data_len = wi.data_len;
    if (wi.data_offset < len) {
        /* data 区起始已在头缓冲内：记下 PCM 在缓冲中的位置 */
        src->hdr_pcm_off = wi.data_offset;
        src->hdr_pcm_len = (uint32_t)(len - wi.data_offset);
        if (src->hdr_pcm_len > wi.data_len) {
            src->hdr_pcm_len = wi.data_len;
        }
    } else {
        /* data 区还在文件更后面：跳过头部剩余字节，直到 data 起点 */
        uint32_t skip = wi.data_offset - (uint32_t)len;
        uint8_t dummy[256];
        while (skip > 0) {
            const size_t n = (skip > sizeof(dummy)) ? sizeof(dummy) : skip;
            size_t got = 0;
            if (storage_read(src->file, dummy, n, &got) != ESP_OK || got == 0) {
                break;
            }
            skip -= (uint32_t)got;
        }
    }
    return ESP_OK;
}

/* 打开内置音效源 */
static esp_err_t src_open_internal(voice_slot_t slot, voice_src_t *src)
{
    memset(src, 0, sizeof(*src));

    size_t wav_len = 0;
    const uint8_t *wav = slot_wav(slot, &wav_len);
    wav_info_t info;
    esp_err_t err = wav_parse(wav, wav_len, &info);
    if (err != ESP_OK) {
        return err;
    }
    if (info.format != 1 || info.channels != 1 || info.bits_per_sample != 16 ||
        info.sample_rate != VOICE_SAMPLE_RATE_HZ || info.pcm_bytes < 2 ||
        (info.pcm_bytes & 1U)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    src->file = NULL;
    src->data_len = (uint32_t)info.pcm_bytes;
    src->pcm = info.pcm;
    return ESP_OK;
}

/* 播放一个槽位（在播放任务上下文中运行） */
static void voice_play_one(voice_slot_t slot, uint32_t seq)
{
    static voice_src_t s_src; /* 含 512B 头缓冲，放静态区（任务栈较紧张） */

    esp_err_t err = src_open_file(slot, &s_src);
    const bool from_file = (err == ESP_OK);
    if (!from_file) {
        err = src_open_internal(slot, &s_src);
    }
    if (err != ESP_OK) {
        s_last_play_error = err;
        ESP_LOGW(TAG, "音效不可用：槽位 %d（%s）已跳过（%s）",
                 (int)slot, slot_name(slot), esp_err_to_name(err));
        return;
    }

    const uint8_t  vol = s_volume;
    if (__atomic_load_n(&s_req_seq, __ATOMIC_SEQ_CST) != seq) { if (from_file) storage_close(s_src.file); return; }
    s_last_play_error = ESP_OK;

    ESP_LOGI(TAG, "开始播放：槽位 %d（%s，%s），%u 字节 PCM，音量 %u%%",
             (int)slot, slot_name(slot), from_file ? "文件源" : "内置",
             (unsigned)s_src.data_len, (unsigned)vol);

    /* 每次播放都从干净的 DMA 状态开始 */
    bsp_audio_end();
    err = bsp_audio_begin();
    if (err != ESP_OK) {
        s_last_play_error = err;
        ESP_LOGE(TAG, "音频 DAC 启动失败：%s", esp_err_to_name(err));
        if (from_file) {
            storage_close(s_src.file);
        }
        return;
    }
    bsp_audio_pa_enable(true);

    /* 对齐缓冲：Xtensa 不允许非对齐 16 位访问，统一先落到对齐的栈缓冲再转换 */
    uint8_t in_buf[VOICE_CHUNK_SAMPLES * 2];
    uint8_t out[VOICE_CHUNK_SAMPLES];
    size_t done_bytes = 0;
    size_t hdr_off = 0;

    while (done_bytes < s_src.data_len) {
        if (__atomic_load_n(&s_req_seq, __ATOMIC_SEQ_CST) != seq) {
            /* 新请求或停止：立即让路（后续请求会重置 DMA；停止请求负责收尾） */
            if (from_file) {
                storage_close(s_src.file);
            }
            return;
        }

        size_t want = s_src.data_len - done_bytes;
        if (want > VOICE_CHUNK_SAMPLES * 2) {
            want = VOICE_CHUNK_SAMPLES * 2;
        }
        want &= ~1U;
        if (want == 0) {
            break;
        }

        size_t n_bytes = 0;
        if (from_file) {
            if (hdr_off < s_src.hdr_pcm_len) {
                /* 先消费头缓冲中已读到的 PCM */
                n_bytes = s_src.hdr_pcm_len - hdr_off;
                if (n_bytes > want) {
                    n_bytes = want;
                }
                n_bytes &= ~1U;
                if (n_bytes == 0) {
                    break;
                }
                memcpy(in_buf, s_src.hdr + s_src.hdr_pcm_off + hdr_off, n_bytes);
                hdr_off += n_bytes;
            } else {
                size_t got = 0;
                if (storage_read(s_src.file, in_buf, want, &got) != ESP_OK || got == 0) {
                    break; /* 文件提前结束（正常资源不会出现） */
                }
                n_bytes = got & ~1U;
            }
        } else {
            n_bytes = want;
            memcpy(in_buf, s_src.pcm + done_bytes, n_bytes);
        }

        pcm16_to_u8_volume((const int16_t *)in_buf, n_bytes / 2, vol, out);
        err = bsp_audio_write(out, n_bytes / 2);
        if (err != ESP_OK) {
            s_last_play_error = err;
            ESP_LOGW(TAG, "DAC 写入失败：%s", esp_err_to_name(err));
            break;
        }
        done_bytes += n_bytes;
    }

    if (from_file) {
        storage_close(s_src.file);
    }

    /* 等 DMA 尾音播完再停止（缓冲不足一块时最长约 186ms） */
    vTaskDelay(pdMS_TO_TICKS(200));
    bsp_audio_end();
    bsp_audio_pa_enable(false);
    ESP_LOGI(TAG, "播放结束：槽位 %d（%s，%s）", (int)slot, slot_name(slot),
             from_file ? "文件源" : "内置");
}

static void voice_task(void *arg)
{
    (void)arg;

    voice_req_t req;
    for (;;) {
        if (xQueueReceive(s_req_q, &req, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        /* 若队列里已有更新的请求，直接采用最新的（中间的被覆盖作废） */
        voice_req_t newer;
        while (xQueueReceive(s_req_q, &newer, 0) == pdTRUE) {
            req = newer;
        }

        if (req.slot == VOICE_REQ_STOP) {
            /* 停止收尾：直接停止 DAC 输出并关功放（end 幂等，未在播放时无操作） */
            bsp_audio_end();
            bsp_audio_pa_enable(false);
            ESP_LOGI(TAG, "播放已停止");
            continue;
        }

        voice_play_one(req.slot, req.seq);
        portENTER_CRITICAL(&s_request_mux);
        if (req.seq == s_req_seq) s_priority = 0;
        portEXIT_CRITICAL(&s_request_mux);
    }
}

esp_err_t voice_init(void)
{
    static bool s_inited;
    if (s_inited) {
        return ESP_OK; /* 幂等，与其它组件初始化约定一致 */
    }

    esp_err_t err = bsp_audio_init(VOICE_SAMPLE_RATE_HZ);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "音频驱动初始化失败：%s", esp_err_to_name(err));
        return err;
    }

    s_req_q = xQueueCreate(VOICE_REQ_QUEUE_LEN, sizeof(voice_req_t));
    if (s_req_q == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(voice_task, "voice", 5120, NULL, 4, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_inited = true;
    ESP_LOGI(TAG, "语音服务就绪：文件源优先（V1~V10），内置兜底 3 条，%d Hz，音量 %u%%",
             VOICE_SAMPLE_RATE_HZ, (unsigned)s_volume);
    return ESP_OK;
}

void voice_play_slot(voice_slot_t slot)
{
    if (s_req_q == NULL || slot == VOICE_REQ_STOP) {
        return;
    }

    portENTER_CRITICAL(&s_request_mux);
    unsigned priority = slot_priority(slot);
    if (priority < s_priority) { portEXIT_CRITICAL(&s_request_mux); return; }
    s_priority = priority;
    uint32_t seq = __atomic_add_fetch(&s_req_seq, 1, __ATOMIC_SEQ_CST);
    const voice_req_t req = { .slot = slot, .seq = seq };
    xQueueOverwrite(s_req_q, &req);
    portEXIT_CRITICAL(&s_request_mux);
}

void voice_stop(void)
{
    if (s_req_q == NULL) {
        return;
    }

    portENTER_CRITICAL(&s_request_mux);
    uint32_t seq = __atomic_add_fetch(&s_req_seq, 1, __ATOMIC_SEQ_CST);
    s_priority = 0;
    const voice_req_t req = { .slot = VOICE_REQ_STOP, .seq = seq };
    xQueueOverwrite(s_req_q, &req);
    portEXIT_CRITICAL(&s_request_mux);
}

void voice_set_volume(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    if (s_volume == percent) return;
    s_volume = percent;
    ESP_LOGI(TAG, "音量设为 %u%%（下一次播放生效）", (unsigned)percent);
}

uint8_t voice_get_volume(void)
{
    return s_volume;
}

esp_err_t voice_selftest(void)
{
    if (s_req_q == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "音频自检：播放\"叮咚\"（若已接喇叭/耳机应能听到）……");
    voice_play_slot(VOICE_SLOT_TIMEOUT);
    /* 叮咚约 0.73s，加 DMA 排空余量，等 1 秒后判通路正常 */
    vTaskDelay(pdMS_TO_TICKS(1000));
    return s_last_play_error;
}