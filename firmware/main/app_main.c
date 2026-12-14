/**
 * @file app_main.c
 * @brief 雙加熱管獨立 PID 烤箱溫控系統啟動入口（階段 2B+2C：雙核心溫控＋全繁體中文 UI）
 */

#include "esp_err.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "nvs_flash.h"

#include "app_state.h"
#include "display_gfx.h"
#include "audio_sfx.h"
#include "touch_xpt2046.h"
#include "boot_anim.h"
#include "control_task.h"
#include "ui_main.h"
#include "net_server.h"

static const char *TAG = "OVEN_MAIN";

static esp_err_t init_nvs(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS 需重新格式化");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    return ret;
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== 雙加熱管獨立 PID 烤箱溫控系統啟動 ===");

    /* 1. 初始化 NVS 並確認 OTA 映像有效（防變磚回滾保護） */
    ESP_ERROR_CHECK(init_nvs());
    esp_ota_mark_app_valid_cancel_rollback();

    /* 2. 初始化跨核心狀態管理與 SPIFFS 動畫儲存空間 */
    ESP_ERROR_CHECK(app_state_init());
    boot_anim_storage_init();

    /* 3. 初始化橫向 320x240 螢幕、PWM 背光、GPIO 26 音效與 XPT2046 觸控 */
    ESP_ERROR_CHECK(gfx_init());
    ESP_ERROR_CHECK(audio_sfx_init());
    ESP_ERROR_CHECK(touch_init());

    /* 4. 播放 3.5 秒科技感開機動畫 */
    boot_anim_play();

    /* 5. 若尚未校正觸控則執行 3 點校正並存入 NVS */
    if (!touch_is_calibrated()) {
        touch_run_calibration();
    }

    /* 6. 啟動雙核心分工：Core 1 高優先權溫控安全 + Core 0 繁體中文觸控 UI 與網路服務 */
    ESP_ERROR_CHECK(control_task_start());
    ESP_ERROR_CHECK(net_server_start());
    ESP_ERROR_CHECK(ui_main_start());
}
