/*
 * 语音服务实现（v0.2：实机出声）
 *
 * 播放链路：
 *   voice_play_slot()  ->  请求队列  ->  播放任务  ->  WAV 解析（wav_reader）
 *   -> 数字音量衰减  ->  16bit 有符号转 8bit 无符号  ->  bsp_audio_write
 *   （DAC 的 DMA 自动按 22050Hz 节流，播放任务只需"读一块、转一块、写一块"）
 *
 * 数据源抽象：
 *   当前 = 嵌入固件的内置提示音（CMake EMBED_FILES 把 sounds 目录下的 wav 链进程序）。
 *   正式版 = 外部 Flash 资源文件：届时新增"文件数据源"（FatFs 读 + 资源头校验），
 *   本文件的播放引擎与队列/打断机制不变。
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
#define VOICE_REQ_QUEUE_LEN 4

/* 停止请求用槽位 0 表示（槽位枚举从 1 开始） */
#define VOICE_REQ_STOP ((voice_slot_t)0)

typedef struct {
    voice_slot_t slot;
} voice_req_t;

static QueueHandle_t   s_req_q;
static volatile uint32_t s_req_seq;        /* 播放/停止请求序号，递增即令当前播放让路 */
static volatile uint8_t  s_volume = 80;    /* 0~100 */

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

/* 播放一个槽位的音效（在播放任务上下文中运行，产出结束时保证缓冲无残留） */
static void voice_play_one(voice_slot_t slot)
{
    size_t wav_len = 0;
    const uint8_t *wav = slot_wav(slot, &wav_len);

    wav_info_t info;
    esp_err_t err = wav_parse(wav, wav_len, &info);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "内置音效解析失败：槽位 %d（%s）", (int)slot, esp_err_to_name(err));
        return;
    }

    if (info.format != 1 || info.channels != 1 ||
        info.bits_per_sample != 16 ||
        info.sample_rate != VOICE_SAMPLE_RATE_HZ ||
        info.pcm_bytes < 2) {
        ESP_LOGW(TAG, "内置音效格式不符：fmt=%u ch=%u bits=%u sr=%lu pcm_bytes=%u",
                 (unsigned)info.format, (unsigned)info.channels,
                 (unsigned)info.bits_per_sample, (unsigned long)info.sample_rate,
                 (unsigned)info.pcm_bytes);
        return;
    }

    const uint32_t seq   = __atomic_load_n(&s_req_seq, __ATOMIC_SEQ_CST);
    const uint8_t  vol   = s_volume;   /* 音量按开始播放时快照，播放中修改下次生效 */
    const size_t   total = info.pcm_bytes / 2;

    ESP_LOGI(TAG, "开始播放：槽位 %d（%s），%u 个采样，音量 %u%%，数据区 @%p",
             (int)slot, slot_name(slot), (unsigned)total, (unsigned)vol, info.pcm);

    /* 每次播放都从干净的 DMA 状态开始：先停止（丢弃可能残留的上一段音频），再启动 */
    bsp_audio_end();
    err = bsp_audio_begin();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "音频 DAC 启动失败：%s", esp_err_to_name(err));
        return;
    }
    bsp_audio_pa_enable(true);

    /* PCM 位于 flash（DROM），链接器不保证其起始地址满足 int16 对齐，
     * 而 Xtensa 不允许非对齐 16 位访问，因此每块先 memcpy 到对齐的栈缓冲再转换。 */
    uint8_t in_buf[VOICE_CHUNK_SAMPLES * 2];
    uint8_t out[VOICE_CHUNK_SAMPLES];
    size_t done = 0;
    while (done < total) {
        if (__atomic_load_n(&s_req_seq, __ATOMIC_SEQ_CST) != seq) {
            /* 新请求或停止已到：立即让路，队列由播放任务接着处理。
             * 此处不做收尾——后续请求会先 end/begin 重置 DMA 状态，
             * 若是停止请求则由 stop 分支负责 end + 关功放。 */
            return;
        }

        size_t n = total - done;
        if (n > VOICE_CHUNK_SAMPLES) {
            n = VOICE_CHUNK_SAMPLES;
        }

        /* 拷贝到对齐缓冲后做 数字音量衰减 + 16bit 有符号 -> 8bit 无符号 */
        memcpy(in_buf, info.pcm + done * 2, n * 2);
        pcm16_to_u8_volume((const int16_t *)in_buf, n, vol, out);

        err = bsp_audio_write(out, n);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "DAC 写入失败：%s", esp_err_to_name(err));
            break;
        }
        done += n;
    }

    /* 正常收尾：DMA 缓冲中还有最后不足一块的尾音（最长约 186ms），
     * 等它播完再停止 DAC、关闭功放（write 失败提前退出时同样走这里）。 */
    vTaskDelay(pdMS_TO_TICKS(200));
    bsp_audio_end();
    bsp_audio_pa_enable(false);
    ESP_LOGI(TAG, "播放结束：槽位 %d（%s）", (int)slot, slot_name(slot));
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

        voice_play_one(req.slot);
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
    ESP_LOGI(TAG, "语音服务就绪：内置提示音 3 条，%d Hz，音量 %u%%",
             VOICE_SAMPLE_RATE_HZ, (unsigned)s_volume);
    return ESP_OK;
}

void voice_play_slot(voice_slot_t slot)
{
    if (s_req_q == NULL || slot == VOICE_REQ_STOP) {
        return;
    }

    /* 递增序号：正在播放的音效块间检查序号，发现变化立即让路给本次请求 */
    __atomic_add_fetch(&s_req_seq, 1, __ATOMIC_SEQ_CST);

    const voice_req_t req = { .slot = slot };
    if (xQueueSend(s_req_q, &req, 0) != pdTRUE) {
        ESP_LOGW(TAG, "请求队列已满，槽位 %d（%s）被丢弃", (int)slot, slot_name(slot));
    }
}

void voice_stop(void)
{
    if (s_req_q == NULL) {
        return;
    }

    __atomic_add_fetch(&s_req_seq, 1, __ATOMIC_SEQ_CST); /* 令当前播放让路 */
    xQueueReset(s_req_q);                                 /* 丢弃未处理的播放请求 */

    const voice_req_t req = { .slot = VOICE_REQ_STOP };
    xQueueSend(s_req_q, &req, 0); /* 由播放任务完成静音与关功放 */
}

void voice_set_volume(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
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
    return ESP_OK;
}