/**
 * @file display_gfx.h
 * @brief ESP32-2432S028 橫向（320x240）ST7789 繪圖引擎與 LEDC PWM 背光控制
 */

#ifndef DISPLAY_GFX_H
#define DISPLAY_GFX_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/* 橫向螢幕解析度（USB 接口位於右側） */
#define GFX_WIDTH   320
#define GFX_HEIGHT  240

/* 常用科技感深色系 RGB565（大端序，直接寫入 SPI LCD） */
#define GFX_RGB565(r, g, b) ((uint16_t)( \
    ((((uint16_t)(((r) & 0xF8) << 8) | ((uint16_t)((g) & 0xFC) << 3) | ((uint16_t)(b) >> 3)) >> 8) & 0x00FF) | \
    ((((uint16_t)(((r) & 0xF8) << 8) | ((uint16_t)((g) & 0xFC) << 3) | ((uint16_t)(b) >> 3)) << 8) & 0xFF00) \
))

#define COLOR_BLACK         GFX_RGB565(0, 0, 0)
#define COLOR_BG_DARK       GFX_RGB565(8, 13, 22)
#define COLOR_PANEL         GFX_RGB565(18, 28, 44)
#define COLOR_PANEL_BORDER  GFX_RGB565(36, 62, 92)
#define COLOR_CYAN          GFX_RGB565(0, 225, 255)
#define COLOR_CYAN_DIM      GFX_RGB565(0, 90, 120)
#define COLOR_ORANGE        GFX_RGB565(255, 110, 30)
#define COLOR_AMBER         GFX_RGB565(255, 185, 40)
#define COLOR_GREEN         GFX_RGB565(40, 230, 120)
#define COLOR_RED           GFX_RGB565(255, 65, 65)
#define COLOR_WHITE         GFX_RGB565(240, 248, 255)
#define COLOR_GRAY          GFX_RGB565(130, 150, 175)

/**
 * @brief 初始化 ST7789 橫向顯示器與 PWM 背光
 */
esp_err_t gfx_init(void);

/**
 * @brief 設定背光亮度（0~100%）
 */
void gfx_set_backlight(uint8_t percent);

/**
 * @brief 平滑漸變背光亮度（用於開機淡入與螢幕保護漸暗）
 */
void gfx_fade_backlight(uint8_t target_percent, uint32_t duration_ms);

/**
 * @brief 取得目前背光亮度百分比
 */
uint8_t gfx_get_backlight(void);

/**
 * @brief 全螢幕填色
 */
void gfx_fill_screen(uint16_t color);

/**
 * @brief 繪製實心矩形
 */
void gfx_fill_rect(int x, int y, int w, int h, uint16_t color);

/**
 * @brief 繪製空心矩形邊框
 */
void gfx_draw_rect(int x, int y, int w, int h, uint16_t color);

/**
 * @brief 繪製水平線與垂直線
 */
void gfx_draw_hline(int x, int y, int w, uint16_t color);
void gfx_draw_vline(int x, int y, int h, uint16_t color);

/**
 * @brief 繪製十字準星（觸控校正與科技感 UI 用）
 */
void gfx_draw_crosshair(int cx, int cy, int radius, uint16_t color);

/**
 * @brief 繪製單一 ASCII 字元（5x7 點陣，支援任意整數倍率縮放）
 */
void gfx_draw_char(int x, int y, char c, uint16_t fg, uint16_t bg, uint8_t scale);

/**
 * @brief 繪製 ASCII 字串
 */
void gfx_draw_string(int x, int y, const char *str, uint16_t fg, uint16_t bg, uint8_t scale);

/**
 * @brief 水平置中繪製 ASCII 字串
 */
void gfx_draw_string_centered(int y, const char *str, uint16_t fg, uint16_t bg, uint8_t scale);

/**
 * @brief 繪製帶邊框與標籤的按鈕（純 ASCII）
 */
void gfx_draw_button(int x, int y, int w, int h, const char *label,
                     uint16_t bg, uint16_t border, uint16_t text_color, uint8_t scale);

/**
 * @brief 繪製 UTF-8 中英混排字串（繁體中文 16x16，ASCII 自動對齊 16px 高度）
 */
void gfx_draw_utf8(int x, int y, const char *utf8_str, uint16_t fg, uint16_t bg);

/**
 * @brief 水平置中繪製 UTF-8 中英混排字串
 */
void gfx_draw_utf8_centered(int y, const char *utf8_str, uint16_t fg, uint16_t bg);

/**
 * @brief 繪製帶邊框與繁體中文標籤的按鈕
 */
void gfx_draw_button_utf8(int x, int y, int w, int h, const char *label,
                          uint16_t bg, uint16_t border, uint16_t text_color);

/**
 * @brief 從 SPIFFS 檔案串流繪製大端序 RGB565 圖片（例如 80x80 食譜縮圖）
 */
bool gfx_draw_rgb565_file(int x, int y, int w, int h, const char *path);

#endif /* DISPLAY_GFX_H */
