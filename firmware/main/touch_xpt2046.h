/**
 * @file touch_xpt2046.h
 * @brief XPT2046 電阻觸控驅動與 3 點自動校正（NVS 持久化）
 */

#ifndef TOUCH_XPT2046_H
#define TOUCH_XPT2046_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    int x;      /* 校正後螢幕 X 座標 (0 ~ 319) */
    int y;      /* 校正後螢幕 Y 座標 (0 ~ 239) */
    uint16_t raw_x;
    uint16_t raw_y;
} touch_point_t;

/**
 * @brief 初始化 XPT2046 腳位並嘗試從 NVS 載入校正參數
 */
esp_err_t touch_init(void);

/**
 * @brief 檢查是否已有有效的 NVS 觸控校正資料
 */
bool touch_is_calibrated(void);

/**
 * @brief 執行互動式 3 點觸控校正精靈，自動偵測軸向互換與反轉，完成後存入 NVS
 */
esp_err_t touch_run_calibration(void);

/**
 * @brief 讀取目前觸控狀態與校正後的螢幕座標（無觸碰時回傳 false）
 */
bool touch_read(touch_point_t *out_pt);

/**
 * @brief 檢查手指是否已放開（用於按鈕防連點）
 */
bool touch_is_pressed(void);

#endif /* TOUCH_XPT2046_H */
