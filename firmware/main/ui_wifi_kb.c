/**
 * @file ui_wifi_kb.c
 * @brief ESP32 320x240 觸控 Wi-Fi 熱點列表與 QWERTY/123 觸控小鍵盤實作
 */

#include "ui_wifi_kb.h"
#include "net_server.h"
#include "display_gfx.h"
#include "touch_xpt2046.h"
#include "audio_sfx.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi_types.h"

#define MAX_SCAN_ITEMS  5
#define MAX_PASS_LEN    48

typedef enum {
    KB_LAYER_LOWER = 0,
    KB_LAYER_UPPER,
    KB_LAYER_NUM,
} kb_layer_t;

static const char *s_rows_lower[3] = {
    "qwertyuiop",
    "asdfghjkl",
    "^zxcvbnm<",
};

static const char *s_rows_upper[3] = {
    "QWERTYUIOP",
    "ASDFGHJKL",
    "vZXCVBNM<",
};

static const char *s_rows_num[3] = {
    "1234567890",
    "-_@#$%&*+=",
    "!?.,:;/\\<",
};

static void wait_release(void)
{
    while (touch_is_pressed()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    vTaskDelay(pdMS_TO_TICKS(60));
}

static void draw_keyboard(const char *ssid, const char *pass, kb_layer_t layer)
{
    gfx_fill_screen(COLOR_BG_DARK);

    /* 頂部標題與取消鈕 */
    gfx_fill_rect(0, 0, GFX_WIDTH, 26, COLOR_PANEL);
    char hdr[40];
    snprintf(hdr, sizeof(hdr), "Wi-Fi:%-.18s", ssid);
    gfx_draw_string(6, 9, hdr, COLOR_CYAN, COLOR_PANEL, 1);
    gfx_draw_button_utf8(256, 2, 60, 22, "取消", COLOR_BG_DARK, COLOR_RED, COLOR_RED);

    /* 密碼輸入框 */
    gfx_fill_rect(6, 30, 308, 26, COLOR_PANEL);
    gfx_draw_rect(6, 30, 308, 26, COLOR_CYAN);
    char disp[52];
    int len = (int)strlen(pass);
    const char *shown = (len > 36) ? (pass + len - 36) : pass;
    snprintf(disp, sizeof(disp), "%s_", shown);
    gfx_draw_string(12, 39, disp, COLOR_WHITE, COLOR_PANEL, 1);

    /* 繪製 3 排字元按鍵 */
    const char **rows = (layer == KB_LAYER_LOWER) ? s_rows_lower :
                        (layer == KB_LAYER_UPPER) ? s_rows_upper : s_rows_num;

    for (int r = 0; r < 3; r++) {
        int n = (int)strlen(rows[r]);
        int key_w = 308 / n;
        int start_x = 6 + (308 - key_w * n) / 2;
        int y = 62 + r * 42;
        for (int c = 0; c < n; c++) {
            char ch_str[2] = { rows[r][c], '\0' };
            uint16_t border = COLOR_PANEL_BORDER;
            uint16_t fg = COLOR_WHITE;
            if (rows[r][c] == '<') { border = COLOR_ORANGE; fg = COLOR_ORANGE; }
            else if (r == 2 && c == 0 && layer != KB_LAYER_NUM) { border = COLOR_CYAN; fg = COLOR_CYAN; }
            gfx_draw_button(start_x + c * key_w + 1, y, key_w - 2, 38,
                            ch_str, COLOR_PANEL, border, fg, 2);
        }
    }

    /* 第 4 排功能鍵：切換層 / 空白 / 清除 / 連線 */
    const char *mode_lbl = (layer == KB_LAYER_NUM) ? "abc" : "123";
    gfx_draw_button(6, 190, 68, 42, mode_lbl, COLOR_PANEL, COLOR_CYAN, COLOR_CYAN, 2);
    gfx_draw_button_utf8(80, 190, 74, 42, "空白", COLOR_PANEL, COLOR_PANEL_BORDER, COLOR_WHITE);
    gfx_draw_button_utf8(160, 190, 68, 42, "清除", COLOR_PANEL, COLOR_AMBER, COLOR_AMBER);
    gfx_draw_button_utf8(234, 190, 80, 42, "連線", COLOR_PANEL, COLOR_GREEN, COLOR_GREEN);
}

static bool run_password_keyboard(const char *ssid, char *out_pass, size_t pass_cap)
{
    kb_layer_t layer = KB_LAYER_LOWER;
    out_pass[0] = '\0';
    draw_keyboard(ssid, out_pass, layer);

    while (1) {
        touch_point_t pt;
        if (touch_read(&pt)) {
            /* 取消 */
            if (pt.x >= 256 && pt.y <= 26) {
                audio_sfx_play(SFX_TOUCH_CLICK);
                wait_release();
                return false;
            }

            /* 3 排字元鍵區域 (y = 62..186) */
            if (pt.y >= 62 && pt.y < 188) {
                int r = (pt.y - 62) / 42;
                if (r >= 0 && r < 3) {
                    const char **rows = (layer == KB_LAYER_LOWER) ? s_rows_lower :
                                        (layer == KB_LAYER_UPPER) ? s_rows_upper : s_rows_num;
                    int n = (int)strlen(rows[r]);
                    int key_w = 308 / n;
                    int start_x = 6 + (308 - key_w * n) / 2;
                    int c = (pt.x - start_x) / key_w;
                    if (c >= 0 && c < n) {
                        char ch = rows[r][c];
                        audio_sfx_play(SFX_TOUCH_CLICK);
                        if (ch == '<') {
                            size_t len = strlen(out_pass);
                            if (len > 0) out_pass[len - 1] = '\0';
                        } else if (r == 2 && c == 0 && layer != KB_LAYER_NUM) {
                            layer = (layer == KB_LAYER_LOWER) ? KB_LAYER_UPPER : KB_LAYER_LOWER;
                        } else {
                            size_t len = strlen(out_pass);
                            if (len + 1 < pass_cap) {
                                out_pass[len] = ch;
                                out_pass[len + 1] = '\0';
                            }
                        }
                        draw_keyboard(ssid, out_pass, layer);
                    }
                }
            } else if (pt.y >= 190) {
                /* 第 4 排功能鍵 */
                if (pt.x >= 6 && pt.x < 74) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    layer = (layer == KB_LAYER_NUM) ? KB_LAYER_LOWER : KB_LAYER_NUM;
                    draw_keyboard(ssid, out_pass, layer);
                } else if (pt.x >= 80 && pt.x < 154) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    size_t len = strlen(out_pass);
                    if (len + 1 < pass_cap) {
                        out_pass[len] = ' ';
                        out_pass[len + 1] = '\0';
                    }
                    draw_keyboard(ssid, out_pass, layer);
                } else if (pt.x >= 160 && pt.x < 228) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    out_pass[0] = '\0';
                    draw_keyboard(ssid, out_pass, layer);
                } else if (pt.x >= 234 && pt.x <= 314) {
                    audio_sfx_play(SFX_CONFIRM);
                    wait_release();
                    return true;
                }
            }
            wait_release();
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

static void draw_wifi_list(const wifi_ap_record_t *aps, uint16_t count)
{
    gfx_fill_screen(COLOR_BG_DARK);
    gfx_fill_rect(0, 0, GFX_WIDTH, 28, COLOR_PANEL);
    gfx_draw_hline(0, 28, GFX_WIDTH, COLOR_CYAN_DIM);
    gfx_draw_utf8(8, 6, "選擇 Wi-Fi 網路", COLOR_CYAN, COLOR_PANEL);
    gfx_draw_button_utf8(184, 2, 60, 24, "重掃", COLOR_BG_DARK, COLOR_AMBER, COLOR_AMBER);
    gfx_draw_button_utf8(250, 2, 64, 24, "返回", COLOR_BG_DARK, COLOR_CYAN, COLOR_WHITE);

    if (count == 0) {
        gfx_draw_utf8_centered(110, "找不到 Wi-Fi 熱點", COLOR_GRAY, COLOR_BG_DARK);
        return;
    }

    for (uint16_t i = 0; i < count && i < MAX_SCAN_ITEMS; i++) {
        int y = 36 + i * 40;
        gfx_fill_rect(10, y, 300, 34, COLOR_PANEL);
        gfx_draw_rect(10, y, 300, 34, COLOR_PANEL_BORDER);

        char line[48];
        snprintf(line, sizeof(line), "%-.22s", (const char *)aps[i].ssid);
        gfx_draw_string(18, y + 13, line, COLOR_WHITE, COLOR_PANEL, 1);

        char rssi[16];
        snprintf(rssi, sizeof(rssi), "%ddB", aps[i].rssi);
        uint16_t rc = (aps[i].rssi > -65) ? COLOR_GREEN : (aps[i].rssi > -80) ? COLOR_AMBER : COLOR_RED;
        gfx_draw_string(256, y + 13, rssi, rc, COLOR_PANEL, 1);
    }
}

void ui_wifi_setup_run(void)
{
    wifi_ap_record_t aps[MAX_SCAN_ITEMS] = {0};
    uint16_t count = 0;

    bool do_scan = true;
    while (1) {
        if (do_scan) {
            gfx_fill_screen(COLOR_BG_DARK);
            gfx_draw_utf8_centered(106, "正在掃描 Wi-Fi...", COLOR_CYAN, COLOR_BG_DARK);
            net_server_scan_wifi(aps, MAX_SCAN_ITEMS, &count);
            draw_wifi_list(aps, count);
            do_scan = false;
        }

        touch_point_t pt;
        if (touch_read(&pt)) {
            if (pt.y <= 28 && pt.x >= 250) {
                audio_sfx_play(SFX_TOUCH_CLICK);
                wait_release();
                return;
            }
            if (pt.y <= 28 && pt.x >= 184 && pt.x < 246) {
                audio_sfx_play(SFX_TOUCH_CLICK);
                wait_release();
                do_scan = true;
                continue;
            }

            if (pt.y >= 36 && count > 0) {
                int idx = (pt.y - 36) / 40;
                if (idx >= 0 && idx < count) {
                    audio_sfx_play(SFX_TOUCH_CLICK);
                    wait_release();

                    char ssid[33] = {0};
                    strncpy(ssid, (const char *)aps[idx].ssid, 32);
                    char pass[MAX_PASS_LEN] = {0};

                    if (run_password_keyboard(ssid, pass, sizeof(pass))) {
                        net_server_save_and_connect(ssid, pass);
                        gfx_fill_screen(COLOR_BG_DARK);
                        gfx_draw_utf8_centered(96, "Wi-Fi 已儲存並連線中", COLOR_GREEN, COLOR_BG_DARK);
                        gfx_draw_string_centered(126, ssid, COLOR_CYAN, COLOR_BG_DARK, 2);
                        vTaskDelay(pdMS_TO_TICKS(1500));
                        return;
                    } else {
                        draw_wifi_list(aps, count);
                    }
                }
            }
            wait_release();
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}
