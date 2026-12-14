/**
 * @file ui_main.c
 * @brief Core 0 全繁體中文觸控介面實作（雙區調溫、優格/烘焙切換、輔助預約、安全鎖定與休眠整合）
 */

#include "ui_main.h"
#include "app_state.h"
#include "display_gfx.h"
#include "touch_xpt2046.h"
#include "audio_sfx.h"
#include "boot_anim.h"
#include "screensaver.h"
#include "net_server.h"
#include "ui_wifi_kb.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "UI_CORE0";

typedef enum {
    UI_PAGE_HOME = 0,
    UI_PAGE_AUX,
    UI_PAGE_SYS,
    UI_PAGE_FAULT,
} ui_page_t;

typedef struct {
    int x, y, w, h;
} rect_t;

static bool hit(const rect_t *r, int x, int y)
{
    return (x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h);
}

/* ==================== 主頁按鈕配置 ==================== */
static const rect_t R_TOP_MINUS  = { 14, 122,  60, 26 };
static const rect_t R_TOP_PLUS   = { 88, 122,  60, 26 };
static const rect_t R_BOT_MINUS  = {172, 122,  60, 26 };
static const rect_t R_BOT_PLUS   = {246, 122,  60, 26 };
static const rect_t R_BTN_YOGURT = {  8, 162, 148, 32 };
static const rect_t R_BTN_BAKE   = {164, 162, 148, 32 };
static const rect_t R_BTN_AUX    = {  8, 200, 148, 32 };
static const rect_t R_BTN_SYS    = {164, 200, 148, 32 };

/* ==================== 共用返回與輔助頁按鈕 ==================== */
static const rect_t R_BTN_BACK   = {246,   2,  68, 24 };
static const rect_t R_AUX_LIGHT  = { 10,  40, 144, 36 };
static const rect_t R_AUX_FAN    = {166,  40, 144, 36 };
static const rect_t R_AUX_BULB   = { 10,  84, 300, 34 };
static const rect_t R_DLY_MINUS  = { 10, 130,  42, 30 };
static const rect_t R_DLY_PLUS   = {112, 130,  42, 30 };
static const rect_t R_RUN_MINUS  = {166, 130,  42, 30 };
static const rect_t R_RUN_PLUS   = {268, 130,  42, 30 };
static const rect_t R_SCHED_GO   = { 10, 194, 144, 36 };
static const rect_t R_SCHED_STOP = {166, 194, 144, 36 };

/* ==================== 系統頁按鈕 ==================== */
static const rect_t R_SYS_SLEEP  = { 10,  36, 144, 34 };
static const rect_t R_SYS_CAL    = {166,  36, 144, 34 };
static const rect_t R_SYS_ANIM   = { 10,  76, 144, 34 };
static const rect_t R_SYS_MUTE   = {166,  76, 144, 34 };
static const rect_t R_SYS_WIFI   = { 10, 116, 300, 34 };
static const rect_t R_SYS_FAULT1 = { 10, 156, 144, 34 };
static const rect_t R_SYS_FAULT2 = {166, 156, 144, 34 };

/* ==================== 故障頁按鈕 ==================== */
static const rect_t R_FAULT_CLR  = { 60, 180, 200, 42 };

static ui_page_t s_page = UI_PAGE_HOME;
static uint32_t s_cfg_delay_min = 0;    /* 預約延遲啟動（分鐘） */
static uint32_t s_cfg_run_min = 480;    /* 預約運轉時間（預設 480 分 = 8 小時優格） */

static void send_simple_cmd(oven_cmd_type_t type)
{
    oven_cmd_t cmd = { .type = type };
    app_state_send_cmd(&cmd);
}

/* ==================== 繪製各頁面 ==================== */
static void draw_home_dynamic(const oven_state_t *st)
{
    char buf[40];

    /* 1. 頂部狀態列 */
    uint16_t mode_color = COLOR_CYAN;
    if (st->mode == OVEN_MODE_YOGURT) mode_color = COLOR_GREEN;
    else if (st->mode == OVEN_MODE_BAKE) mode_color = COLOR_ORANGE;
    else if (st->mode == OVEN_MODE_FAULT) mode_color = COLOR_RED;

    gfx_fill_rect(0, 0, GFX_WIDTH, 28, COLOR_PANEL);
    gfx_draw_hline(0, 28, GFX_WIDTH, COLOR_CYAN_DIM);

    snprintf(buf, sizeof(buf), "%s",
             (st->recipe_name[0] != '\0') ? st->recipe_name : oven_mode_to_zh(st->mode));
    gfx_draw_utf8(8, 6, buf, mode_color, COLOR_PANEL);

    if (st->sim_mode && st->recipe_name[0] == '\0') {
        gfx_draw_utf8(92, 6, "[模擬]", COLOR_AMBER, COLOR_PANEL);
    }

    if (st->sched.state == SCHED_WAITING_START) {
        snprintf(buf, sizeof(buf), "延遲 %02lu:%02lu",
                 (unsigned long)(st->sched.delay_remain_sec / 60),
                 (unsigned long)(st->sched.delay_remain_sec % 60));
        gfx_draw_utf8(180, 6, buf, COLOR_CYAN, COLOR_PANEL);
    } else if (st->sched.state == SCHED_RUNNING && st->sched.run_remain_sec > 0) {
        snprintf(buf, sizeof(buf), "剩餘 %02lu:%02lu",
                 (unsigned long)(st->sched.run_remain_sec / 60),
                 (unsigned long)(st->sched.run_remain_sec % 60));
        gfx_draw_utf8(180, 6, buf, COLOR_GREEN, COLOR_PANEL);
    } else {
        snprintf(buf, sizeof(buf), "燈:%s 風:%s",
                 st->relay_light_on ? "開" : "關",
                 st->relay_fan_on ? "開" : "關");
        gfx_draw_utf8(192, 6, buf, COLOR_GRAY, COLOR_PANEL);
    }

    /* 2. 左區：上火溫度與輸出條 */
    gfx_draw_utf8(16, 40, "上火", COLOR_ORANGE, COLOR_PANEL);
    gfx_draw_utf8(100, 40, st->top_ssr_on ? "加熱" : "待機",
                  st->top_ssr_on ? COLOR_RED : COLOR_GRAY, COLOR_PANEL);

    snprintf(buf, sizeof(buf), "%5.1fC", st->top_temp);
    gfx_draw_string(20, 64, buf, COLOR_WHITE, COLOR_PANEL, 2);

    snprintf(buf, sizeof(buf), "目標 %3.0fC", st->top_target);
    gfx_draw_utf8(16, 88, buf, COLOR_AMBER, COLOR_PANEL);

    gfx_draw_rect(16, 108, 130, 8, COLOR_PANEL_BORDER);
    int top_w = (int)((st->top_output_pct * 126.0f) / 100.0f);
    gfx_fill_rect(18, 110, top_w, 4, COLOR_ORANGE);
    if (top_w < 126) {
        gfx_fill_rect(18 + top_w, 110, 126 - top_w, 4, COLOR_BG_DARK);
    }

    /* 3. 右區：下火溫度與輸出條 */
    gfx_draw_utf8(174, 40, "下火", COLOR_AMBER, COLOR_PANEL);
    gfx_draw_utf8(258, 40, st->bot_ssr_on ? "加熱" : "待機",
                  st->bot_ssr_on ? COLOR_RED : COLOR_GRAY, COLOR_PANEL);

    snprintf(buf, sizeof(buf), "%5.1fC", st->bot_temp);
    gfx_draw_string(178, 64, buf, COLOR_WHITE, COLOR_PANEL, 2);

    snprintf(buf, sizeof(buf), "目標 %3.0fC", st->bot_target);
    gfx_draw_utf8(174, 88, buf, COLOR_AMBER, COLOR_PANEL);

    gfx_draw_rect(174, 108, 130, 8, COLOR_PANEL_BORDER);
    int bot_w = (int)((st->bot_output_pct * 126.0f) / 100.0f);
    gfx_fill_rect(176, 110, bot_w, 4, COLOR_AMBER);
    if (bot_w < 126) {
        gfx_fill_rect(176 + bot_w, 110, 126 - bot_w, 4, COLOR_BG_DARK);
    }

    /* 4. 動態更新主模式按鈕（運轉中變紅色停止鍵） */
    if (st->mode == OVEN_MODE_YOGURT) {
        gfx_draw_button_utf8(R_BTN_YOGURT.x, R_BTN_YOGURT.y, R_BTN_YOGURT.w, R_BTN_YOGURT.h,
                             "停止優格", COLOR_RED, COLOR_WHITE, COLOR_WHITE);
    } else {
        gfx_draw_button_utf8(R_BTN_YOGURT.x, R_BTN_YOGURT.y, R_BTN_YOGURT.w, R_BTN_YOGURT.h,
                             "啟動優格", COLOR_PANEL, COLOR_GREEN, COLOR_GREEN);
    }

    if (st->mode == OVEN_MODE_BAKE) {
        gfx_draw_button_utf8(R_BTN_BAKE.x, R_BTN_BAKE.y, R_BTN_BAKE.w, R_BTN_BAKE.h,
                             "停止烘焙", COLOR_RED, COLOR_WHITE, COLOR_WHITE);
    } else {
        gfx_draw_button_utf8(R_BTN_BAKE.x, R_BTN_BAKE.y, R_BTN_BAKE.w, R_BTN_BAKE.h,
                             "啟動烘焙", COLOR_PANEL, COLOR_ORANGE, COLOR_ORANGE);
    }
}

static void draw_home_full(const oven_state_t *st)
{
    gfx_fill_screen(COLOR_BG_DARK);

    /* 左右溫控外框 */
    gfx_fill_rect(8, 34, 148, 120, COLOR_PANEL);
    gfx_draw_rect(8, 34, 148, 120, COLOR_ORANGE);
    gfx_fill_rect(164, 34, 148, 120, COLOR_PANEL);
    gfx_draw_rect(164, 34, 148, 120, COLOR_AMBER);

    /* 上下火加減按鈕 */
    gfx_draw_button(R_TOP_MINUS.x, R_TOP_MINUS.y, R_TOP_MINUS.w, R_TOP_MINUS.h,
                    "-", COLOR_BG_DARK, COLOR_PANEL_BORDER, COLOR_WHITE, 2);
    gfx_draw_button(R_TOP_PLUS.x, R_TOP_PLUS.y, R_TOP_PLUS.w, R_TOP_PLUS.h,
                    "+", COLOR_BG_DARK, COLOR_PANEL_BORDER, COLOR_WHITE, 2);
    gfx_draw_button(R_BOT_MINUS.x, R_BOT_MINUS.y, R_BOT_MINUS.w, R_BOT_MINUS.h,
                    "-", COLOR_BG_DARK, COLOR_PANEL_BORDER, COLOR_WHITE, 2);
    gfx_draw_button(R_BOT_PLUS.x, R_BOT_PLUS.y, R_BOT_PLUS.w, R_BOT_PLUS.h,
                    "+", COLOR_BG_DARK, COLOR_PANEL_BORDER, COLOR_WHITE, 2);

    /* 下排導覽按鈕 */
    gfx_draw_button_utf8(R_BTN_AUX.x, R_BTN_AUX.y, R_BTN_AUX.w, R_BTN_AUX.h,
                         "輔助與預約", COLOR_PANEL, COLOR_CYAN, COLOR_WHITE);
    gfx_draw_button_utf8(R_BTN_SYS.x, R_BTN_SYS.y, R_BTN_SYS.w, R_BTN_SYS.h,
                         "系統設定", COLOR_PANEL, COLOR_CYAN_DIM, COLOR_WHITE);

    draw_home_dynamic(st);
}

static void draw_aux_page(const oven_state_t *st)
{
    gfx_fill_screen(COLOR_BG_DARK);
    gfx_fill_rect(0, 0, GFX_WIDTH, 28, COLOR_PANEL);
    gfx_draw_hline(0, 28, GFX_WIDTH, COLOR_CYAN_DIM);
    gfx_draw_utf8(8, 6, "輔助控制與預約定時", COLOR_CYAN, COLOR_PANEL);
    gfx_draw_button_utf8(R_BTN_BACK.x, R_BTN_BACK.y, R_BTN_BACK.w, R_BTN_BACK.h,
                         "返回", COLOR_BG_DARK, COLOR_CYAN, COLOR_WHITE);

    char buf[40];
    snprintf(buf, sizeof(buf), "照明燈:%s", st->relay_light_on ? "開啟" : "關閉");
    gfx_draw_button_utf8(R_AUX_LIGHT.x, R_AUX_LIGHT.y, R_AUX_LIGHT.w, R_AUX_LIGHT.h,
                         buf, COLOR_PANEL, st->relay_light_on ? COLOR_GREEN : COLOR_PANEL_BORDER,
                         st->relay_light_on ? COLOR_GREEN : COLOR_WHITE);

    snprintf(buf, sizeof(buf), "風扇:%s", st->relay_fan_on ? "開啟" : "關閉");
    gfx_draw_button_utf8(R_AUX_FAN.x, R_AUX_FAN.y, R_AUX_FAN.w, R_AUX_FAN.h,
                         buf, COLOR_PANEL, st->relay_fan_on ? COLOR_GREEN : COLOR_PANEL_BORDER,
                         st->relay_fan_on ? COLOR_GREEN : COLOR_WHITE);

    snprintf(buf, sizeof(buf), "優格燈泡保溫:%s", st->yogurt_bulb_assist ? "開啟" : "關閉");
    gfx_draw_button_utf8(R_AUX_BULB.x, R_AUX_BULB.y, R_AUX_BULB.w, R_AUX_BULB.h,
                         buf, COLOR_PANEL, st->yogurt_bulb_assist ? COLOR_AMBER : COLOR_PANEL_BORDER,
                         st->yogurt_bulb_assist ? COLOR_AMBER : COLOR_WHITE);

    /* 延遲啟動與運轉時間微調 */
    gfx_draw_button(R_DLY_MINUS.x, R_DLY_MINUS.y, R_DLY_MINUS.w, R_DLY_MINUS.h,
                    "-", COLOR_PANEL, COLOR_PANEL_BORDER, COLOR_WHITE, 2);
    gfx_draw_button(R_DLY_PLUS.x, R_DLY_PLUS.y, R_DLY_PLUS.w, R_DLY_PLUS.h,
                    "+", COLOR_PANEL, COLOR_PANEL_BORDER, COLOR_WHITE, 2);
    snprintf(buf, sizeof(buf), "%lu分", (unsigned long)s_cfg_delay_min);
    gfx_draw_utf8(58, 137, buf, COLOR_CYAN, COLOR_BG_DARK);
    gfx_draw_utf8(26, 166, "延遲啟動", COLOR_GRAY, COLOR_BG_DARK);

    gfx_draw_button(R_RUN_MINUS.x, R_RUN_MINUS.y, R_RUN_MINUS.w, R_RUN_MINUS.h,
                    "-", COLOR_PANEL, COLOR_PANEL_BORDER, COLOR_WHITE, 2);
    gfx_draw_button(R_RUN_PLUS.x, R_RUN_PLUS.y, R_RUN_PLUS.w, R_RUN_PLUS.h,
                    "+", COLOR_PANEL, COLOR_PANEL_BORDER, COLOR_WHITE, 2);
    snprintf(buf, sizeof(buf), "%lu分", (unsigned long)s_cfg_run_min);
    gfx_draw_utf8(214, 137, buf, COLOR_GREEN, COLOR_BG_DARK);
    gfx_draw_utf8(186, 166, "運轉時間", COLOR_GRAY, COLOR_BG_DARK);

    gfx_draw_button_utf8(R_SCHED_GO.x, R_SCHED_GO.y, R_SCHED_GO.w, R_SCHED_GO.h,
                         "啟動預約優格", COLOR_PANEL, COLOR_GREEN, COLOR_GREEN);
    gfx_draw_button_utf8(R_SCHED_STOP.x, R_SCHED_STOP.y, R_SCHED_STOP.w, R_SCHED_STOP.h,
                         "取消預約", COLOR_PANEL, COLOR_RED, COLOR_RED);
}

static void draw_sys_page(const oven_state_t *st)
{
    gfx_fill_screen(COLOR_BG_DARK);
    gfx_fill_rect(0, 0, GFX_WIDTH, 28, COLOR_PANEL);
    gfx_draw_hline(0, 28, GFX_WIDTH, COLOR_CYAN_DIM);
    gfx_draw_utf8(8, 6, "系統設定與測試", COLOR_CYAN, COLOR_PANEL);
    gfx_draw_button_utf8(R_BTN_BACK.x, R_BTN_BACK.y, R_BTN_BACK.w, R_BTN_BACK.h,
                         "返回", COLOR_BG_DARK, COLOR_CYAN, COLOR_WHITE);

    gfx_draw_button_utf8(R_SYS_SLEEP.x, R_SYS_SLEEP.y, R_SYS_SLEEP.w, R_SYS_SLEEP.h,
                         "進入螢幕保護", COLOR_PANEL, COLOR_CYAN, COLOR_WHITE);
    gfx_draw_button_utf8(R_SYS_CAL.x, R_SYS_CAL.y, R_SYS_CAL.w, R_SYS_CAL.h,
                         "觸控重新校正", COLOR_PANEL, COLOR_AMBER, COLOR_WHITE);
    gfx_draw_button_utf8(R_SYS_ANIM.x, R_SYS_ANIM.y, R_SYS_ANIM.w, R_SYS_ANIM.h,
                         "重播開機動畫", COLOR_PANEL, COLOR_CYAN_DIM, COLOR_WHITE);
    gfx_draw_button_utf8(R_SYS_MUTE.x, R_SYS_MUTE.y, R_SYS_MUTE.w, R_SYS_MUTE.h,
                         audio_sfx_is_muted() ? "音效:靜音" : "音效:開啟",
                         COLOR_PANEL, COLOR_GREEN, COLOR_WHITE);

    gfx_draw_button_utf8(R_SYS_WIFI.x, R_SYS_WIFI.y, R_SYS_WIFI.w, R_SYS_WIFI.h,
                         "Wi-Fi 觸控設定", COLOR_PANEL, COLOR_CYAN, COLOR_CYAN);

    if (st->sim_mode) {
        gfx_draw_button_utf8(R_SYS_FAULT1.x, R_SYS_FAULT1.y, R_SYS_FAULT1.w, R_SYS_FAULT1.h,
                             "模擬斷線警報", COLOR_PANEL, COLOR_RED, COLOR_RED);
        gfx_draw_button_utf8(R_SYS_FAULT2.x, R_SYS_FAULT2.y, R_SYS_FAULT2.w, R_SYS_FAULT2.h,
                             "模擬超溫警報", COLOR_PANEL, COLOR_RED, COLOR_RED);
    }

    char net_buf[48];
    char ip_str[32];
    net_server_get_status_str(ip_str, sizeof(ip_str));
    snprintf(net_buf, sizeof(net_buf), "網路: %s", ip_str);
    gfx_draw_utf8_centered(204, net_buf, COLOR_AMBER, COLOR_BG_DARK);
}

static void draw_fault_page(const oven_state_t *st)
{
    gfx_fill_screen(COLOR_RED);
    gfx_fill_rect(12, 12, GFX_WIDTH - 24, GFX_HEIGHT - 24, COLOR_BG_DARK);
    gfx_draw_rect(12, 12, GFX_WIDTH - 24, GFX_HEIGHT - 24, COLOR_RED);

    gfx_draw_utf8_centered(32, "安全鎖定 - 已切斷總電", COLOR_RED, COLOR_BG_DARK);
    gfx_draw_utf8_centered(76, oven_fault_to_zh(st->fault), COLOR_WHITE, COLOR_BG_DARK);

    char buf[40];
    snprintf(buf, sizeof(buf), "上火:%4.1fC  下火:%4.1fC", st->top_temp, st->bot_temp);
    gfx_draw_utf8_centered(120, buf, COLOR_AMBER, COLOR_BG_DARK);

    gfx_draw_button_utf8(R_FAULT_CLR.x, R_FAULT_CLR.y, R_FAULT_CLR.w, R_FAULT_CLR.h,
                         "排除異常重設", COLOR_PANEL, COLOR_GREEN, COLOR_GREEN);
}

static void render_current_page(const oven_state_t *st, bool full_redraw)
{
    if (st->mode == OVEN_MODE_FAULT) {
        if (s_page != UI_PAGE_FAULT || full_redraw) {
            s_page = UI_PAGE_FAULT;
            draw_fault_page(st);
        }
        return;
    }

    if (s_page == UI_PAGE_FAULT) {
        s_page = UI_PAGE_HOME;
        full_redraw = true;
    }

    switch (s_page) {
        case UI_PAGE_HOME:
            if (full_redraw) draw_home_full(st);
            else draw_home_dynamic(st);
            break;
        case UI_PAGE_AUX:
            if (full_redraw) draw_aux_page(st);
            break;
        case UI_PAGE_SYS:
            if (full_redraw) draw_sys_page(st);
            break;
        default:
            break;
    }
}

static void ui_loop_task(void *arg)
{
    (void)arg;
    oven_state_t st = {0};
    app_state_get_snapshot(&st);

    screensaver_init(60); /* 60 秒無操作自動漸暗進入螢幕保護 */
    render_current_page(&st, true);

    int64_t last_refresh_us = esp_timer_get_time();
    uint32_t last_img_ver = st.recipe_img_ver;

    while (1) {
        app_state_get_snapshot(&st);

        /* 手機傳來新的 80x80 食譜圖片時，立即喚醒並彈出 2.5 秒精美食譜圖片預覽卡片 */
        if (st.recipe_img_ver != last_img_ver) {
            last_img_ver = st.recipe_img_ver;
            screensaver_wake();
            gfx_fill_screen(COLOR_BG_DARK);
            gfx_draw_rect(14, 14, GFX_WIDTH - 28, GFX_HEIGHT - 28, COLOR_AMBER);
            gfx_draw_utf8_centered(24, "已接收手機食譜", COLOR_CYAN, COLOR_BG_DARK);
            gfx_draw_rgb565_file(120, 52, 80, 80, "/storage/recipe_img.bin");
            gfx_draw_rect(119, 51, 82, 82, COLOR_CYAN);
            if (st.recipe_name[0] != '\0') {
                gfx_draw_utf8_centered(146, st.recipe_name, COLOR_AMBER, COLOR_BG_DARK);
            }
            char info[44];
            snprintf(info, sizeof(info), "上火%.0fC  下火%.0fC", st.top_target, st.bot_target);
            gfx_draw_utf8_centered(176, info, COLOR_WHITE, COLOR_BG_DARK);
            audio_sfx_play(SFX_CONFIRM);
            vTaskDelay(pdMS_TO_TICKS(2500));
            render_current_page(&st, true);
        }

        /* 發生安全故障時強制喚醒螢幕並跳紅頁警報 */
        if (st.mode == OVEN_MODE_FAULT && screensaver_is_active()) {
            screensaver_wake();
            render_current_page(&st, true);
        }

        touch_point_t pt;
        if (touch_read(&pt)) {
            if (screensaver_wake()) {
                render_current_page(&st, true);
                while (touch_is_pressed()) vTaskDelay(pdMS_TO_TICKS(20));
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }
            screensaver_notify_activity();

            bool need_full = false;
            if (s_page == UI_PAGE_FAULT) {
                if (hit(&R_FAULT_CLR, pt.x, pt.y)) {
                    audio_sfx_play(SFX_CONFIRM);
                    send_simple_cmd(CMD_CLEAR_FAULT);
                    s_page = UI_PAGE_HOME;
                    need_full = true;
                }
            } else if (s_page == UI_PAGE_HOME) {
                float step = (st.mode == OVEN_MODE_YOGURT) ? 1.0f : 5.0f;
                if (hit(&R_TOP_MINUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    oven_cmd_t c = { .type = CMD_SET_TOP_TARGET, .float_val = st.top_target - step };
                    app_state_send_cmd(&c);
                } else if (hit(&R_TOP_PLUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    oven_cmd_t c = { .type = CMD_SET_TOP_TARGET, .float_val = st.top_target + step };
                    app_state_send_cmd(&c);
                } else if (hit(&R_BOT_MINUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    oven_cmd_t c = { .type = CMD_SET_BOT_TARGET, .float_val = st.bot_target - step };
                    app_state_send_cmd(&c);
                } else if (hit(&R_BOT_PLUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    oven_cmd_t c = { .type = CMD_SET_BOT_TARGET, .float_val = st.bot_target + step };
                    app_state_send_cmd(&c);
                } else if (hit(&R_BTN_YOGURT, pt.x, pt.y)) {
                    audio_sfx_play(SFX_MODE_SWITCH);
                    oven_cmd_t c = {
                        .type = CMD_SET_MODE,
                        .mode_val = (st.mode == OVEN_MODE_YOGURT) ? OVEN_MODE_STANDBY : OVEN_MODE_YOGURT
                    };
                    app_state_send_cmd(&c);
                } else if (hit(&R_BTN_BAKE, pt.x, pt.y)) {
                    audio_sfx_play(SFX_MODE_SWITCH);
                    oven_cmd_t c = {
                        .type = CMD_SET_MODE,
                        .mode_val = (st.mode == OVEN_MODE_BAKE) ? OVEN_MODE_STANDBY : OVEN_MODE_BAKE
                    };
                    app_state_send_cmd(&c);
                } else if (hit(&R_BTN_AUX, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    s_page = UI_PAGE_AUX;
                    need_full = true;
                } else if (hit(&R_BTN_SYS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    s_page = UI_PAGE_SYS;
                    need_full = true;
                }
            } else if (s_page == UI_PAGE_AUX) {
                if (hit(&R_BTN_BACK, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    s_page = UI_PAGE_HOME;
                    need_full = true;
                } else if (hit(&R_AUX_LIGHT, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    send_simple_cmd(CMD_TOGGLE_LIGHT);
                    vTaskDelay(pdMS_TO_TICKS(60));
                    app_state_get_snapshot(&st);
                    need_full = true;
                } else if (hit(&R_AUX_FAN, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    send_simple_cmd(CMD_TOGGLE_FAN);
                    vTaskDelay(pdMS_TO_TICKS(60));
                    app_state_get_snapshot(&st);
                    need_full = true;
                } else if (hit(&R_AUX_BULB, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    send_simple_cmd(CMD_TOGGLE_BULB_ASSIST);
                    vTaskDelay(pdMS_TO_TICKS(60));
                    app_state_get_snapshot(&st);
                    need_full = true;
                } else if (hit(&R_DLY_MINUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    s_cfg_delay_min = (s_cfg_delay_min >= 10) ? (s_cfg_delay_min - 10) : 0;
                    need_full = true;
                } else if (hit(&R_DLY_PLUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    if (s_cfg_delay_min <= 710) s_cfg_delay_min += 10;
                    need_full = true;
                } else if (hit(&R_RUN_MINUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    s_cfg_run_min = (s_cfg_run_min >= 30) ? (s_cfg_run_min - 30) : 0;
                    need_full = true;
                } else if (hit(&R_RUN_PLUS, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    if (s_cfg_run_min <= 1410) s_cfg_run_min += 30;
                    need_full = true;
                } else if (hit(&R_SCHED_GO, pt.x, pt.y)) {
                    audio_sfx_play(SFX_CONFIRM);
                    oven_cmd_t c = {
                        .type = CMD_SET_SCHEDULE,
                        .mode_val = OVEN_MODE_YOGURT,
                        .delay_sec = s_cfg_delay_min * 60,
                        .run_sec = s_cfg_run_min * 60,
                    };
                    app_state_send_cmd(&c);
                    s_page = UI_PAGE_HOME;
                    need_full = true;
                } else if (hit(&R_SCHED_STOP, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    send_simple_cmd(CMD_CANCEL_SCHEDULE);
                    s_page = UI_PAGE_HOME;
                    need_full = true;
                }
            } else if (s_page == UI_PAGE_SYS) {
                if (hit(&R_BTN_BACK, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    s_page = UI_PAGE_HOME;
                    need_full = true;
                } else if (hit(&R_SYS_SLEEP, pt.x, pt.y)) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    while (touch_is_pressed()) vTaskDelay(pdMS_TO_TICKS(20));
                    screensaver_enter_now(st.top_temp, st.bot_temp,
                                          st.recipe_name[0] ? st.recipe_name : oven_mode_to_zh(st.mode));
                    vTaskDelay(pdMS_TO_TICKS(150));
                    continue;
                } else if (hit(&R_SYS_CAL, pt.x, pt.y)) {
                    audio_sfx_play(SFX_MODE_SWITCH);
                    touch_run_calibration();
                    screensaver_notify_activity();
                    need_full = true;
                } else if (hit(&R_SYS_ANIM, pt.x, pt.y)) {
                    audio_sfx_play(SFX_CONFIRM);
                    boot_anim_play();
                    screensaver_notify_activity();
                    need_full = true;
                } else if (hit(&R_SYS_MUTE, pt.x, pt.y)) {
                    audio_sfx_set_mute(!audio_sfx_is_muted());
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    need_full = true;
                } else if (hit(&R_SYS_WIFI, pt.x, pt.y)) {
                    audio_sfx_play(SFX_MODE_SWITCH);
                    while (touch_is_pressed()) vTaskDelay(pdMS_TO_TICKS(20));
                    ui_wifi_setup_run();
                    screensaver_notify_activity();
                    need_full = true;
                } else if (st.sim_mode && hit(&R_SYS_FAULT1, pt.x, pt.y)) {
                    oven_cmd_t c = { .type = CMD_SIM_INJECT_FAULT, .fault_val = FAULT_TC_TOP_OPEN };
                    app_state_send_cmd(&c);
                } else if (st.sim_mode && hit(&R_SYS_FAULT2, pt.x, pt.y)) {
                    oven_cmd_t c = { .type = CMD_SIM_INJECT_FAULT, .fault_val = FAULT_OVER_TEMP };
                    app_state_send_cmd(&c);
                }
            }

            if (need_full) {
                vTaskDelay(pdMS_TO_TICKS(60));
                app_state_get_snapshot(&st);
                render_current_page(&st, true);
            } else if (s_page == UI_PAGE_HOME) {
                vTaskDelay(pdMS_TO_TICKS(60));
                app_state_get_snapshot(&st);
                draw_home_dynamic(&st);
            }

            while (touch_is_pressed()) vTaskDelay(pdMS_TO_TICKS(20));
            vTaskDelay(pdMS_TO_TICKS(70));
        }

        /* 每 400ms 更新一次主畫面即時溫度與功率條 */
        int64_t now = esp_timer_get_time();
        if (!screensaver_is_active() && (now - last_refresh_us) >= 400000LL) {
            render_current_page(&st, false);
            last_refresh_us = now;
        }

        screensaver_tick(st.top_temp, st.bot_temp,
                         st.recipe_name[0] ? st.recipe_name : oven_mode_to_zh(st.mode));
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

esp_err_t ui_main_start(void)
{
    /* 固定於 Core 0、優先權 2，與 Core 1 溫控核心完全隔離 */
    BaseType_t ok = xTaskCreatePinnedToCore(ui_loop_task, "oven_ui", 4096, NULL, 2, NULL, 0);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "無法啟動 Core 0 觸控 UI 任務");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Core 0 繁體中文觸控 UI 任務已啟動");
    return ESP_OK;
}
