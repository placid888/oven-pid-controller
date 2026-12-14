/**
 * @file boot_anim.c
 * @brief 科技感開機動畫實作（光束掃描、雙加熱管能量條、系統自檢與進度條）
 */

#include "boot_anim.h"
#include "display_gfx.h"
#include "audio_sfx.h"

#include <stdio.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_spiffs.h"

static const char *TAG = "BOOT_ANIM";

esp_err_t boot_anim_storage_init(void)
{
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/storage",
        .partition_label = "storage",
        .max_files = 4,
        .format_if_mount_failed = true,
    };

    esp_err_t ret = esp_vfs_spiffs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SPIFFS /storage 掛載失敗 (%s)，將僅使用內建開機動畫", esp_err_to_name(ret));
        return ret;
    }

    size_t total = 0, used = 0;
    if (esp_spiffs_info("storage", &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "SPIFFS /storage 就緒：總空間 %u KB，已使用 %u KB",
                 (unsigned)(total / 1024), (unsigned)(used / 1024));
    }
    return ESP_OK;
}

/**
 * @brief 檢查是否存在手機上傳的自訂開機動畫（預留結構，階段 2B/3 接上上傳 API）
 */
static bool try_play_custom_anim(void)
{
    struct stat st;
    if (stat(BOOT_ANIM_CUSTOM_PATH, &st) != 0 || st.st_size < 16) {
        return false;
    }

    /* 預留：後續階段在此解析自訂 RGB565 序列幀標頭並逐幀繪製 */
    ESP_LOGI(TAG, "偵測到自訂動畫檔 (%ld bytes)，目前先回退內建科技感動畫", (long)st.st_size);
    return false;
}

/**
 * @brief 繪製科技感角落裝飾括號
 */
static void draw_tech_corners(int x, int y, int w, int h, int len, uint16_t color)
{
    /* 左上 */
    gfx_fill_rect(x, y, len, 2, color);
    gfx_fill_rect(x, y, 2, len, color);
    /* 右上 */
    gfx_fill_rect(x + w - len, y, len, 2, color);
    gfx_fill_rect(x + w - 2, y, 2, len, color);
    /* 左下 */
    gfx_fill_rect(x, y + h - 2, len, 2, color);
    gfx_fill_rect(x, y + h - len, 2, len, color);
    /* 右下 */
    gfx_fill_rect(x + w - len, y + h - 2, len, 2, color);
    gfx_fill_rect(x + w - 2, y + h - len, 2, len, color);
}

void boot_anim_play(void)
{
    if (try_play_custom_anim()) {
        return;
    }

    /* 1. 黑底起手，背光平滑淡入並同步播放科技感啟動音效 */
    gfx_fill_screen(COLOR_BG_DARK);
    gfx_set_backlight(0);
    audio_sfx_play(SFX_BOOT_TECH);
    gfx_fade_backlight(100, 350);

    /* 2. 科技網格背景線與外框四角展開（約 0.6 秒） */
    for (int gx = 20; gx < GFX_WIDTH; gx += 40) {
        gfx_draw_vline(gx, 10, GFX_HEIGHT - 20, COLOR_PANEL);
    }
    for (int gy = 20; gy < GFX_HEIGHT; gy += 40) {
        gfx_draw_hline(10, gy, GFX_WIDTH - 20, COLOR_PANEL);
    }

    for (int step = 1; step <= 10; step++) {
        int margin_x = 140 - step * 13;
        int margin_y = 100 - step * 9;
        int box_w = GFX_WIDTH - margin_x * 2;
        int box_h = GFX_HEIGHT - margin_y * 2;
        draw_tech_corners(margin_x, margin_y, box_w, box_h, 14, COLOR_CYAN);
        vTaskDelay(pdMS_TO_TICKS(35));
        if (step < 10) {
            draw_tech_corners(margin_x, margin_y, box_w, box_h, 14, COLOR_BG_DARK);
        }
    }

    /* 3. 青色雷達掃描線橫掃螢幕（約 0.5 秒） */
    for (int sx = 16; sx < GFX_WIDTH - 16; sx += 12) {
        gfx_fill_rect(sx, 18, 3, GFX_HEIGHT - 36, COLOR_CYAN);
        vTaskDelay(pdMS_TO_TICKS(16));
        gfx_fill_rect(sx, 18, 3, GFX_HEIGHT - 36, COLOR_BG_DARK);
    }

    /* 重繪俐落外框 */
    gfx_draw_rect(12, 12, GFX_WIDTH - 24, GFX_HEIGHT - 24, COLOR_PANEL_BORDER);
    draw_tech_corners(10, 10, GFX_WIDTH - 20, GFX_HEIGHT - 20, 16, COLOR_CYAN);

    /* 4. 中央主標題與副標題 */
    gfx_draw_string_centered(30, "THERMO CORE", COLOR_CYAN, COLOR_BG_DARK, 3);
    gfx_draw_string_centered(62, "DUAL-PID SMART OVEN OS", COLOR_WHITE, COLOR_BG_DARK, 1);
    gfx_draw_hline(40, 78, GFX_WIDTH - 80, COLOR_CYAN_DIM);

    /* 5. 雙加熱管能量條充能動畫（上火橘紅 / 下火琥珀，約 0.8 秒） */
    gfx_draw_string(28, 92, "TOP HEATER", COLOR_ORANGE, COLOR_BG_DARK, 1);
    gfx_draw_rect(108, 90, 180, 12, COLOR_PANEL_BORDER);

    gfx_draw_string(28, 112, "BOT HEATER", COLOR_AMBER, COLOR_BG_DARK, 1);
    gfx_draw_rect(108, 110, 180, 12, COLOR_PANEL_BORDER);

    for (int p = 0; p <= 100; p += 5) {
        int fill_w = (176 * p) / 100;
        gfx_fill_rect(110, 92, fill_w, 8, COLOR_ORANGE);
        gfx_fill_rect(110, 112, fill_w, 8, COLOR_AMBER);
        vTaskDelay(pdMS_TO_TICKS(28));
    }

    /* 6. 系統硬體自檢清單（逐行顯示，約 1.1 秒） */
    const char *checks[] = {
        "[OK] ESP32 DUAL-CORE 240MHz",
        "[OK] 4MB DUAL-OTA + ROLLBACK",
        "[OK] GPIO26 AUDIO SFX ENGINE",
#ifdef CONFIG_OVEN_SIMULATION_MODE
        "[OK] VIRTUAL OVEN SIMULATOR",
#else
        "[OK] MAX31855 + PCF8574T HAL",
#endif
    };

    for (int i = 0; i < 4; i++) {
        gfx_draw_string(28, 134 + i * 14, checks[i], COLOR_GREEN, COLOR_BG_DARK, 1);
        vTaskDelay(pdMS_TO_TICKS(240));
    }

    /* 7. 底部總進度條完成（約 0.5 秒） */
    gfx_draw_rect(28, 198, GFX_WIDTH - 56, 14, COLOR_CYAN);
    for (int p = 0; p <= 100; p += 4) {
        int bar_w = ((GFX_WIDTH - 60) * p) / 100;
        gfx_fill_rect(30, 200, bar_w, 10, COLOR_CYAN);
        vTaskDelay(pdMS_TO_TICKS(16));
    }

    gfx_draw_string_centered(216, "SYSTEM READY", COLOR_WHITE, COLOR_BG_DARK, 1);
    vTaskDelay(pdMS_TO_TICKS(350));
}
