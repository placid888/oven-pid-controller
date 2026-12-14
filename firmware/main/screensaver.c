/**
 * @file screensaver.c
 * @brief 防烙印螢幕保護程式實作（LEDC PWM 漸暗 + 漂移科技感資訊卡片）
 */

#include "screensaver.h"
#include "display_gfx.h"
#include "audio_sfx.h"
#include "net_server.h"

#include <stdio.h>
#include <time.h>
#include <sys/stat.h>
#include "esp_timer.h"

#define SCREENSAVER_DIM_BRIGHTNESS  18      /* 休眠時背光降至 18%，夜間不刺眼 */
#define SCREENSAVER_CARD_W          276
#define SCREENSAVER_CARD_H          100
#define SCREENSAVER_MOVE_PERIOD_US  (3500000LL) /* 每 3.5 秒換一次位置防止烙印 */
#define RECIPE_IMG_PATH             "/storage/recipe_img.bin"

static uint32_t s_timeout_sec = 45;
static bool s_active = false;
static int64_t s_last_activity_us = 0;
static int64_t s_last_draw_us = 0;
static int s_pos_idx = 0;

/* 預先設計 5 組安全漂移座標，確保卡片完整落在 320x240 畫面內 */
static const int s_positions[5][2] = {
    { 22,  70},
    { 10,  22},
    { 34,  22},
    { 34, 118},
    { 10, 118},
};

static void draw_screensaver_card(float top_temp, float bot_temp, const char *mode_text)
{
    gfx_fill_screen(COLOR_BLACK);

    int x = s_positions[s_pos_idx][0];
    int y = s_positions[s_pos_idx][1];

    gfx_fill_rect(x, y, SCREENSAVER_CARD_W, SCREENSAVER_CARD_H, COLOR_BG_DARK);
    gfx_draw_rect(x, y, SCREENSAVER_CARD_W, SCREENSAVER_CARD_H, COLOR_CYAN_DIM);

    struct stat st_img;
    bool has_img = (stat(RECIPE_IMG_PATH, &st_img) == 0 && st_img.st_size == (80 * 80 * 2));
    int text_x = x + 12;
    if (has_img) {
        gfx_draw_rgb565_file(x + 10, y + 10, 80, 80, RECIPE_IMG_PATH);
        gfx_draw_rect(x + 9, y + 9, 82, 82, COLOR_AMBER);
        text_x = x + 100;
    }

    /* 若已 SNTP 台灣校時則顯示真實 24 小時制時鐘，否則顯示開機運行時間 */
    int hh = 0, mm = 0, ss = 0;
    if (net_server_is_time_synced()) {
        time_t now_t = 0;
        struct tm ti = {0};
        time(&now_t);
        localtime_r(&now_t, &ti);
        hh = ti.tm_hour;
        mm = ti.tm_min;
        ss = ti.tm_sec;
    } else {
        int64_t sec = esp_timer_get_time() / 1000000LL;
        hh = (int)((sec / 3600) % 24);
        mm = (int)((sec / 60) % 60);
        ss = (int)(sec % 60);
    }

    char time_buf[24];
    snprintf(time_buf, sizeof(time_buf), "%02d:%02d:%02d", hh, mm, ss);
    gfx_draw_string(text_x, y + 12, time_buf, COLOR_CYAN, COLOR_BG_DARK, has_img ? 2 : 3);

    char temp_buf[36];
    snprintf(temp_buf, sizeof(temp_buf), "上%4.1f 下%4.1fC", top_temp, bot_temp);
    gfx_draw_utf8(text_x, y + 46, temp_buf, COLOR_AMBER, COLOR_BG_DARK);

    char status_buf[40];
    snprintf(status_buf, sizeof(status_buf), "%s [輕觸喚醒]",
             mode_text ? mode_text : "待機");
    gfx_draw_utf8(text_x, y + 72, status_buf, COLOR_GRAY, COLOR_BG_DARK);
}

void screensaver_init(uint32_t timeout_sec)
{
    s_timeout_sec = (timeout_sec < 10) ? 10 : timeout_sec;
    s_active = false;
    s_last_activity_us = esp_timer_get_time();
    s_last_draw_us = 0;
}

void screensaver_notify_activity(void)
{
    s_last_activity_us = esp_timer_get_time();
}

void screensaver_enter_now(float top_temp, float bot_temp, const char *mode_text)
{
    if (!s_active) {
        s_active = true;
        s_pos_idx = 0;
        draw_screensaver_card(top_temp, bot_temp, mode_text);
        gfx_fade_backlight(SCREENSAVER_DIM_BRIGHTNESS, 300);
        s_last_draw_us = esp_timer_get_time();
    }
}

bool screensaver_wake(void)
{
    s_last_activity_us = esp_timer_get_time();
    if (!s_active) {
        return false;
    }

    s_active = false;
    audio_sfx_play(SFX_TOUCH_CLICK);
    gfx_fade_backlight(100, 220);
    return true;
}

bool screensaver_is_active(void)
{
    return s_active;
}

void screensaver_tick(float top_temp, float bot_temp, const char *mode_text)
{
    int64_t now = esp_timer_get_time();

    if (!s_active) {
        if ((now - s_last_activity_us) >= ((int64_t)s_timeout_sec * 1000000LL)) {
            screensaver_enter_now(top_temp, bot_temp, mode_text);
        }
        return;
    }

    if ((now - s_last_draw_us) >= SCREENSAVER_MOVE_PERIOD_US) {
        s_pos_idx = (s_pos_idx + 1) % 5;
        draw_screensaver_card(top_temp, bot_temp, mode_text);
        s_last_draw_us = now;
    }
}
