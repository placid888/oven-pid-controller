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
#include "esp_timer.h"

#define SCREENSAVER_DIM_BRIGHTNESS  18      /* 休眠時背光降至 18%，夜間不刺眼 */
#define SCREENSAVER_CARD_W          204
#define SCREENSAVER_CARD_H          92
#define SCREENSAVER_MOVE_PERIOD_US  (3500000LL) /* 每 3.5 秒換一次位置防止烙印 */

static uint32_t s_timeout_sec = 45;
static bool s_active = false;
static int64_t s_last_activity_us = 0;
static int64_t s_last_draw_us = 0;
static int s_pos_idx = 0;

/* 預先設計 5 組安全漂移座標，確保卡片完整落在 320x240 畫面內 */
static const int s_positions[5][2] = {
    { 58,  74},
    { 18,  26},
    { 98,  26},
    { 98, 122},
    { 18, 122},
};

static void draw_screensaver_card(float top_temp, float bot_temp, const char *mode_text)
{
    gfx_fill_screen(COLOR_BLACK);

    int x = s_positions[s_pos_idx][0];
    int y = s_positions[s_pos_idx][1];

    gfx_fill_rect(x, y, SCREENSAVER_CARD_W, SCREENSAVER_CARD_H, COLOR_BG_DARK);
    gfx_draw_rect(x, y, SCREENSAVER_CARD_W, SCREENSAVER_CARD_H, COLOR_CYAN_DIM);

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
    gfx_draw_string(x + 28, y + 10, time_buf, COLOR_CYAN, COLOR_BG_DARK, 3);

    char temp_buf[36];
    snprintf(temp_buf, sizeof(temp_buf), "上火%4.1fC 下火%4.1fC", top_temp, bot_temp);
    gfx_draw_utf8(x + 8, y + 46, temp_buf, COLOR_AMBER, COLOR_BG_DARK);

    char status_buf[40];
    snprintf(status_buf, sizeof(status_buf), "%s  [輕觸喚醒]",
             mode_text ? mode_text : "待機");
    gfx_draw_utf8(x + 12, y + 68, status_buf, COLOR_GRAY, COLOR_BG_DARK);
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
