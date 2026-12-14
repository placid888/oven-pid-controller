/**
 * @file mqtt_cloud.h
 * @brief 雲端 MQTT TLS 加密跨網連線模組（帳密存於 NVS，絕不硬編碼）
 */

#ifndef MQTT_CLOUD_H
#define MQTT_CLOUD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/**
 * @brief 初始化並啟動雲端 MQTT 客戶端（若 NVS 尚未設定伺服器則安全待機）
 */
esp_err_t mqtt_cloud_start(void);

/**
 * @brief 將雲端 MQTT 連線設定存入 NVS 並立即重新連線
 */
esp_err_t mqtt_cloud_save_config(const char *host, uint16_t port,
                                 const char *user, const char *pass,
                                 const char *dev_id);

/**
 * @brief 檢查雲端 MQTT 是否已連線成功
 */
bool mqtt_cloud_is_connected(void);

/**
 * @brief 取得目前設定的 MQTT 主機名稱與裝置 ID（不回傳密碼）
 */
void mqtt_cloud_get_info(char *out_host, size_t host_len, char *out_dev_id, size_t id_len);

#endif /* MQTT_CLOUD_H */
