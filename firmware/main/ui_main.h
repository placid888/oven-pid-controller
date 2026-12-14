/**
 * @file ui_main.h
 * @brief Core 0 全繁體中文 2.8 吋觸控介面（主控頁、輔助預約頁、系統設定頁、安全鎖定頁）
 */

#ifndef UI_MAIN_H
#define UI_MAIN_H

#include "esp_err.h"

/**
 * @brief 啟動固定於 Core 0 的觸控 UI 與螢幕保護循環任務
 */
esp_err_t ui_main_start(void);

#endif /* UI_MAIN_H */
