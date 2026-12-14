/**
 * @file net_server.h
 * @brief Core 0 網路服務：Wi-Fi 配網（ESP32 觸控掃描配網 + NVS + 備援熱點）、
 *        SNTP 台灣校時、HTTP REST API、WebSocket 每秒狀態推播、手機 Wi-Fi OTA 更新與 UDP 區網探索
 */

#ifndef NET_SERVER_H
#define NET_SERVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_wifi_types.h"

/**
 * @brief 啟動 Wi-Fi（優先連 NVS 儲存的基地台，無設定或逾時自動開啟 OvenPID-Setup 熱點）與 Port 80 伺服器
 */
esp_err_t net_server_start(void);

/**
 * @brief 掃描附近 2.4GHz Wi-Fi 熱點（供 ESP32 觸控螢幕直接點選配網）
 */
esp_err_t net_server_scan_wifi(wifi_ap_record_t *out_list, uint16_t max_count, uint16_t *out_count);

/**
 * @brief 將 Wi-Fi 帳密寫入 NVS 並立即嘗試連線
 */
esp_err_t net_server_save_and_connect(const char *ssid, const char *password);

/**
 * @brief 取得目前網路狀態字串（例如 "IP:192.168.1.50" 或 "AP:192.168.4.1"）
 */
void net_server_get_status_str(char *out_buf, size_t buf_len);

/**
 * @brief 檢查 SNTP 台灣網路時間是否已校時完成
 */
bool net_server_is_time_synced(void);

#endif /* NET_SERVER_H */
