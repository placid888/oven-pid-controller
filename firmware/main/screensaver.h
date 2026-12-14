/**
 * @file screensaver.h
 * @brief 防烙印 PWM 漸暗螢幕保護程式（適用遠端維護與夜間優格發酵）
 */

#ifndef SCREENSAVER_H
#define SCREENSAVER_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief 初始化螢幕保護狀態（設定無操作逾時秒數）
 */
void screensaver_init(uint32_t timeout_sec);

/**
 * @brief 記錄使用者操作時間（重置無操作倒數）
 */
void screensaver_notify_activity(void);

/**
 * @brief 立即強制進入螢幕保護（用於測試按鈕或遠端指令）
 */
void screensaver_enter_now(float top_temp, float bot_temp, const char *mode_text);

/**
 * @brief 喚醒螢幕保護並平滑恢復背光（回傳 true 代表原本處於休眠狀態，應吞掉本次觸控）
 */
bool screensaver_wake(void);

/**
 * @brief 目前是否處於螢幕保護狀態
 */
bool screensaver_is_active(void);

/**
 * @brief 週期性更新螢幕保護（自動逾時進入 + 防烙印緩慢漂移重繪）
 */
void screensaver_tick(float top_temp, float bot_temp, const char *mode_text);

#endif /* SCREENSAVER_H */
