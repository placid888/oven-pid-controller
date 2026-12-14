/**
 * @file audio_sfx.h
 * @brief 板載喇叭（GPIO 26 / DAC_CHAN_1）非阻塞科技感音效引擎
 *
 * 使用 ESP32 硬體 DAC Cosine 產生器輸出圓潤正弦波，零 CPU 負擔；
 * 即使目前尚未接上實體喇叭，系統也能安全運作，日後接上 8Ω 小喇叭立即有聲。
 */

#ifndef AUDIO_SFX_H
#define AUDIO_SFX_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    SFX_NONE = 0,
    SFX_BOOT_TECH,      /* 開機科技感上升和弦掃頻 */
    SFX_TOUCH_CLICK,    /* 觸控短促點擊音 */
    SFX_CONFIRM,        /* 雙音確認 */
    SFX_MODE_SWITCH,    /* 模式切換音 */
    SFX_DONE,           /* 烘焙／發酵完成三音旋律 */
    SFX_ALARM,          /* 安全異常急促高音警報 */
} audio_sfx_id_t;

/**
 * @brief 初始化音效引擎與背景播放任務
 */
esp_err_t audio_sfx_init(void);

/**
 * @brief 非阻塞播放指定音效（送入佇列，不卡 UI 與溫控）
 */
void audio_sfx_play(audio_sfx_id_t sfx);

/**
 * @brief 設定靜音狀態
 */
void audio_sfx_set_mute(bool mute);

/**
 * @brief 取得目前靜音狀態
 */
bool audio_sfx_is_muted(void);

#endif /* AUDIO_SFX_H */
