/**
 * @file audio_sfx.c
 * @brief GPIO 26 硬體 DAC 正弦波音效合成器實作
 */

#include "audio_sfx.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/dac_cosine.h"
#include "esp_log.h"

static const char *TAG = "AUDIO_SFX";

typedef struct {
    uint32_t freq_hz;       /* 0 代表靜音間隔 */
    uint32_t duration_ms;
    dac_cosine_atten_t atten;
} sfx_note_t;

static QueueHandle_t s_sfx_queue = NULL;
static volatile bool s_muted = false;

/* 各類音效音符表 */
static const sfx_note_t s_notes_boot[] = {
    { 330,  80, DAC_COSINE_ATTEN_DB_12 },
    { 440,  80, DAC_COSINE_ATTEN_DB_12 },
    { 554,  90, DAC_COSINE_ATTEN_DB_6  },
    { 659, 100, DAC_COSINE_ATTEN_DB_6  },
    { 880, 180, DAC_COSINE_ATTEN_DB_6  },
    {   0,  60, DAC_COSINE_ATTEN_DB_18 },
    {1175, 220, DAC_COSINE_ATTEN_DB_6  },
};

static const sfx_note_t s_notes_click[] = {
    {1400,  28, DAC_COSINE_ATTEN_DB_12 },
};

static const sfx_note_t s_notes_confirm[] = {
    { 880,  60, DAC_COSINE_ATTEN_DB_12 },
    {   0,  25, DAC_COSINE_ATTEN_DB_18 },
    {1320,  90, DAC_COSINE_ATTEN_DB_6  },
};

static const sfx_note_t s_notes_mode[] = {
    { 660,  55, DAC_COSINE_ATTEN_DB_12 },
    { 990,  75, DAC_COSINE_ATTEN_DB_12 },
};

static const sfx_note_t s_notes_done[] = {
    { 523, 120, DAC_COSINE_ATTEN_DB_6  },
    { 659, 120, DAC_COSINE_ATTEN_DB_6  },
    { 784, 140, DAC_COSINE_ATTEN_DB_6  },
    {1047, 280, DAC_COSINE_ATTEN_DB_6  },
};

static const sfx_note_t s_notes_alarm[] = {
    {2200, 120, DAC_COSINE_ATTEN_DB_0  },
    {   0,  80, DAC_COSINE_ATTEN_DB_18 },
    {2200, 120, DAC_COSINE_ATTEN_DB_0  },
    {   0,  80, DAC_COSINE_ATTEN_DB_18 },
    {2200, 160, DAC_COSINE_ATTEN_DB_0  },
};

static void play_tone_sequence(const sfx_note_t *seq, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (s_muted || seq[i].freq_hz == 0) {
            vTaskDelay(pdMS_TO_TICKS(seq[i].duration_ms));
            continue;
        }

        dac_cosine_handle_t chan = NULL;
        dac_cosine_config_t cfg = {
            .chan_id = DAC_CHAN_1, /* GPIO 26（板載 Speak 接口） */
            .freq_hz = seq[i].freq_hz,
            .clk_src = DAC_COSINE_CLK_SRC_DEFAULT,
            .atten = seq[i].atten,
            .phase = DAC_COSINE_PHASE_0,
            .offset = 0,
            .flags.force_set_freq = true,
        };

        if (dac_cosine_new_channel(&cfg, &chan) == ESP_OK) {
            dac_cosine_start(chan);
            vTaskDelay(pdMS_TO_TICKS(seq[i].duration_ms));
            dac_cosine_stop(chan);
            dac_cosine_del_channel(chan);
        } else {
            vTaskDelay(pdMS_TO_TICKS(seq[i].duration_ms));
        }
    }
}

static void audio_sfx_task(void *arg)
{
    (void)arg;
    audio_sfx_id_t sfx = SFX_NONE;

    while (1) {
        if (xQueueReceive(s_sfx_queue, &sfx, portMAX_DELAY) == pdTRUE) {
            switch (sfx) {
                case SFX_BOOT_TECH:
                    play_tone_sequence(s_notes_boot, sizeof(s_notes_boot) / sizeof(s_notes_boot[0]));
                    break;
                case SFX_TOUCH_CLICK:
                    play_tone_sequence(s_notes_click, sizeof(s_notes_click) / sizeof(s_notes_click[0]));
                    break;
                case SFX_CONFIRM:
                    play_tone_sequence(s_notes_confirm, sizeof(s_notes_confirm) / sizeof(s_notes_confirm[0]));
                    break;
                case SFX_MODE_SWITCH:
                    play_tone_sequence(s_notes_mode, sizeof(s_notes_mode) / sizeof(s_notes_mode[0]));
                    break;
                case SFX_DONE:
                    play_tone_sequence(s_notes_done, sizeof(s_notes_done) / sizeof(s_notes_done[0]));
                    break;
                case SFX_ALARM:
                    play_tone_sequence(s_notes_alarm, sizeof(s_notes_alarm) / sizeof(s_notes_alarm[0]));
                    break;
                default:
                    break;
            }
        }
    }
}

esp_err_t audio_sfx_init(void)
{
    s_sfx_queue = xQueueCreate(8, sizeof(audio_sfx_id_t));
    if (s_sfx_queue == NULL) {
        ESP_LOGE(TAG, "無法建立音效佇列");
        return ESP_ERR_NO_MEM;
    }

    /* 音效任務固定在 Core 0 低優先權，絕不干擾 Core 1 溫控核心 */
    BaseType_t ok = xTaskCreatePinnedToCore(audio_sfx_task, "audio_sfx", 2560, NULL, 2, NULL, 0);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "無法建立音效背景任務");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "GPIO 26 (DAC_CHAN_1) 音效引擎初始化完成");
    return ESP_OK;
}

void audio_sfx_play(audio_sfx_id_t sfx)
{
    if (s_sfx_queue == NULL || s_muted || sfx == SFX_NONE) {
        return;
    }
    xQueueSend(s_sfx_queue, &sfx, 0);
}

void audio_sfx_set_mute(bool mute)
{
    s_muted = mute;
}

bool audio_sfx_is_muted(void)
{
    return s_muted;
}
