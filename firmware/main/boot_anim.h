/**
 * @file boot_anim.h
 * @brief 科技感開機動畫（約 3.5 秒）與未來手機上傳自訂動畫預留接口
 */

#ifndef BOOT_ANIM_H
#define BOOT_ANIM_H

#include "esp_err.h"

/* 預留給未來手機 App 上傳自訂開機動畫的 SPIFFS 檔案路徑 */
#define BOOT_ANIM_CUSTOM_PATH   "/storage/boot_anim.bin"

/**
 * @brief 掛載 storage SPIFFS 分區（供自訂開機動畫與設定資源使用）
 */
esp_err_t boot_anim_storage_init(void);

/**
 * @brief 播放開機動畫（若偵測到合法自訂動畫檔則優先播放，否則播放內建科技感動畫）
 */
void boot_anim_play(void);

#endif /* BOOT_ANIM_H */
