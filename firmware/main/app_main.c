/**
 * @file app_main.c
 * @brief 階段 2A 主程式：4MB OTA 防回滾驗證、科技感開機動畫、GPIO26 音效、
 *        3 點觸控自動校正（NVS）與防烙印螢幕保護程式實機驗證
 */

#include <stdio.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "nvs_flash.h"

#include "board_pins.h"
#include "display_gfx.h"
#include "audio_sfx.h"
#include "touch_xpt2046.h"
#include "boot_anim.h"
#include "screensaver.h"

static const char *TAG = "OVEN_MAIN";

/* 階段 2A 驗證頁面的四個功能按鈕區域 */
typedef struct {
    int x, y, w, h;
} ui_rect_t;

static const ui_rect_t BTN_REPLAY_BOOT = { 14, 152, 140, 34 };
static const ui_rect_t BTN_RECALIBRATE = {166, 152, 140, 34 };
static const ui_rect_t BTN_SCREENSAVER = { 14, 194, 140, 34 };
static const ui_rect_t BTN_SFX_TEST    = {166, 194, 140, 34 };

static bool hit_test(const ui_rect_t *r, int x, int y)
{
    return (x >= r->x && x < (r->x + r->w) && y >= r->y && y < (r->y + r->h));
}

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

static void draw_stage2a_dashboard(float top_temp, float bot_temp, const char *last_msg)
{
    gfx_fill_screen(COLOR_BG_DARK);

    /* 頂部科技感狀態列 */
    gfx_fill_rect(0, 0, GFX_WIDTH, 28, COLOR_PANEL);
    gfx_draw_hline(0, 28, GFX_WIDTH, COLOR_CYAN_DIM);
    gfx_draw_string(10, 7, "THERMO CORE // STAGE 2A", COLOR_CYAN, COLOR_PANEL, 2);

    /* 左右兩區：上火與下火溫度卡片（模擬數據預覽） */
    gfx_fill_rect(14, 38, 140, 74, COLOR_PANEL);
    gfx_draw_rect(14, 38, 140, 74, COLOR_ORANGE);
    gfx_draw_string(24, 46, "TOP ZONE (SIM)", COLOR_ORANGE, COLOR_PANEL, 1);
    char buf[24];
    snprintf(buf, sizeof(buf), "%5.1f C", top_temp);
    gfx_draw_string(24, 68, buf, COLOR_WHITE, COLOR_PANEL, 2);
    gfx_draw_string(24, 94, "TARGET: 42.0 C", COLOR_GRAY, COLOR_PANEL, 1);

    gfx_fill_rect(166, 38, 140, 74, COLOR_PANEL);
    gfx_draw_rect(166, 38, 140, 74, COLOR_AMBER);
    gfx_draw_string(176, 46, "BOT ZONE (SIM)", COLOR_AMBER, COLOR_PANEL, 1);
    snprintf(buf, sizeof(buf), "%5.1f C", bot_temp);
    gfx_draw_string(176, 68, buf, COLOR_WHITE, COLOR_PANEL, 2);
    gfx_draw_string(176, 94, "TARGET: 42.0 C", COLOR_GRAY, COLOR_PANEL, 1);

    /* 狀態與觸控座標回饋列 */
    gfx_fill_rect(14, 120, 292, 24, COLOR_PANEL);
    gfx_draw_rect(14, 120, 292, 24, COLOR_PANEL_BORDER);
    gfx_draw_string(22, 128, last_msg ? last_msg : "READY - TAP ANY BUTTON", COLOR_GREEN, COLOR_PANEL, 1);

    /* 四個互動功能測試按鈕 */
    gfx_draw_button(BTN_REPLAY_BOOT.x, BTN_REPLAY_BOOT.y, BTN_REPLAY_BOOT.w, BTN_REPLAY_BOOT.h,
                    "REPLAY ANIM", COLOR_PANEL, COLOR_CYAN, COLOR_WHITE, 1);
    gfx_draw_button(BTN_RECALIBRATE.x, BTN_RECALIBRATE.y, BTN_RECALIBRATE.w, BTN_RECALIBRATE.h,
                    "RECALIBRATE", COLOR_PANEL, COLOR_AMBER, COLOR_WHITE, 1);
    gfx_draw_button(BTN_SCREENSAVER.x, BTN_SCREENSAVER.y, BTN_SCREENSAVER.w, BTN_SCREENSAVER.h,
                    "SCREENSAVER", COLOR_PANEL, COLOR_CYAN_DIM, COLOR_WHITE, 1);
    gfx_draw_button(BTN_SFX_TEST.x, BTN_SFX_TEST.y, BTN_SFX_TEST.w, BTN_SFX_TEST.h,
                    "TEST SFX", COLOR_PANEL, COLOR_GREEN, COLOR_WHITE, 1);
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== 烤箱雙 PID 溫控系統：階段 2A 啟動 ===");

    /* 1. 初始化 NVS 與確認 OTA 新版韌體有效（防止誤回滾） */
    ESP_ERROR_CHECK(init_nvs());
    esp_ota_mark_app_valid_cancel_rollback();

    /* 2. 掛載 SPIFFS /storage（預留自訂開機動畫空間） */
    boot_anim_storage_init();

    /* 3. 初始化橫向 320x240 螢幕、PWM 背光與 GPIO 26 音效引擎 */
    ESP_ERROR_CHECK(gfx_init());
    ESP_ERROR_CHECK(audio_sfx_init());
    ESP_ERROR_CHECK(touch_init());

    /* 4. 播放 3.5 秒科技感開機動畫 */
    boot_anim_play();

    /* 5. 若 NVS 尚未有觸控校正資料，自動啟動 3 點校正精靈 */
    if (!touch_is_calibrated()) {
        ESP_LOGI(TAG, "尚未校正觸控，進入 3 點自動校正精靈");
        touch_run_calibration();
    }

    /* 6. 初始化螢幕保護程式（預設 45 秒無操作自動漸暗進入防烙印畫面） */
    screensaver_init(45);

    float sim_top = 41.8f;
    float sim_bot = 42.1f;
    char status_msg[44] = "CALIBRATED! TAP BUTTON OR SCREEN";
    draw_stage2a_dashboard(sim_top, sim_bot, status_msg);

    while (1) {
        touch_point_t pt;
        if (touch_read(&pt)) {
            /* 若原本在螢幕保護狀態，本次點擊僅喚醒並重繪主頁，不誤觸按鈕 */
            if (screensaver_wake()) {
                draw_stage2a_dashboard(sim_top, sim_bot, "WOKEN FROM SCREENSAVER");
                while (touch_is_pressed()) {
                    vTaskDelay(pdMS_TO_TICKS(20));
                }
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }

            screensaver_notify_activity();
            ESP_LOGI(TAG, "觸控點擊 -> x=%d, y=%d (raw=%u,%u)", pt.x, pt.y, pt.raw_x, pt.raw_y);

            if (hit_test(&BTN_REPLAY_BOOT, pt.x, pt.y)) {
                audio_sfx_play(SFX_CONFIRM);
                boot_anim_play();
                screensaver_notify_activity();
                draw_stage2a_dashboard(sim_top, sim_bot, "BOOT ANIM REPLAYED");
            } else if (hit_test(&BTN_RECALIBRATE, pt.x, pt.y)) {
                audio_sfx_play(SFX_MODE_SWITCH);
                touch_run_calibration();
                screensaver_notify_activity();
                draw_stage2a_dashboard(sim_top, sim_bot, "TOUCH RECALIBRATED");
            } else if (hit_test(&BTN_SCREENSAVER, pt.x, pt.y)) {
                audio_sfx_play(SFX_TOUCH_CLICK);
                while (touch_is_pressed()) {
                    vTaskDelay(pdMS_TO_TICKS(20));
                }
                screensaver_enter_now(sim_top, sim_bot, "YOGURT");
                vTaskDelay(pdMS_TO_TICKS(150));
                continue;
            } else if (hit_test(&BTN_SFX_TEST, pt.x, pt.y)) {
                audio_sfx_play(SFX_DONE);
                snprintf(status_msg, sizeof(status_msg), "PLAYED SFX_DONE ON GPIO26");
                draw_stage2a_dashboard(sim_top, sim_bot, status_msg);
            } else {
                audio_sfx_play(SFX_TOUCH_CLICK);
                snprintf(status_msg, sizeof(status_msg), "TAP OK -> X:%3d Y:%3d", pt.x, pt.y);
                gfx_fill_rect(15, 121, 290, 22, COLOR_PANEL);
                gfx_draw_string(22, 128, status_msg, COLOR_CYAN, COLOR_PANEL, 1);
            }

            /* 等待放開防連點 */
            while (touch_is_pressed()) {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            vTaskDelay(pdMS_TO_TICKS(80));
        }

        screensaver_tick(sim_top, sim_bot, "YOGURT");
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}
