/**
 * @file display_gfx.c
 * @brief ST7789 橫向（320x240）繪圖引擎、5x7 點陣字型與 LEDC PWM 背光驅動
 */

#include "display_gfx.h"
#include "board_pins.h"
#include "font_zh16.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "driver/spi_master.h"
#include "driver/ledc.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

static const char *TAG = "DISPLAY_GFX";

#define BL_LEDC_TIMER       LEDC_TIMER_0
#define BL_LEDC_MODE        LEDC_LOW_SPEED_MODE
#define BL_LEDC_CHANNEL     LEDC_CHANNEL_0
#define BL_LEDC_FREQ_HZ     5000

static esp_lcd_panel_handle_t s_panel = NULL;
static uint16_t *s_dma_buf = NULL;
static SemaphoreHandle_t s_dma_done_sem = NULL;
static uint8_t s_backlight_pct = 0;

/**
 * @brief SPI LCD DMA 傳送完成回呼，確保不會在傳送中途覆寫共享緩衝區
 */
static bool IRAM_ATTR lcd_on_color_trans_done(esp_lcd_panel_io_handle_t panel_io,
                                              esp_lcd_panel_io_event_data_t *edata,
                                              void *user_ctx)
{
    (void)panel_io;
    (void)edata;
    (void)user_ctx;
    BaseType_t high_task_awoken = pdFALSE;
    if (s_dma_done_sem != NULL) {
        xSemaphoreGiveFromISR(s_dma_done_sem, &high_task_awoken);
    }
    return (high_task_awoken == pdTRUE);
}

static void lcd_draw_sync(int x0, int y0, int x1, int y1, const void *color_data)
{
    esp_lcd_panel_draw_bitmap(s_panel, x0, y0, x1, y1, color_data);
    if (s_dma_done_sem != NULL) {
        xSemaphoreTake(s_dma_done_sem, pdMS_TO_TICKS(100));
    }
}

/* 預分配 320x20 像素的 DMA 繪圖緩衝（約 12.8 KB），避免頻繁 malloc/free */
#define DMA_BUF_LINES   20
#define DMA_BUF_PIXELS  (GFX_WIDTH * DMA_BUF_LINES)

/* 標準 5x7 ASCII 點陣字型（涵蓋 0x20 空白 至 0x7E '~'） */
static const uint8_t s_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /*   */ {0x00,0x00,0x5F,0x00,0x00}, /* ! */
    {0x00,0x07,0x00,0x07,0x00}, /* " */ {0x14,0x7F,0x14,0x7F,0x14}, /* # */
    {0x24,0x2A,0x7F,0x2A,0x12}, /* $ */ {0x23,0x13,0x08,0x64,0x62}, /* % */
    {0x36,0x49,0x55,0x22,0x50}, /* & */ {0x00,0x05,0x03,0x00,0x00}, /* ' */
    {0x00,0x1C,0x22,0x41,0x00}, /* ( */ {0x00,0x41,0x22,0x1C,0x00}, /* ) */
    {0x14,0x08,0x3E,0x08,0x14}, /* * */ {0x08,0x08,0x3E,0x08,0x08}, /* + */
    {0x00,0x50,0x30,0x00,0x00}, /* , */ {0x08,0x08,0x08,0x08,0x08}, /* - */
    {0x00,0x60,0x60,0x00,0x00}, /* . */ {0x20,0x10,0x08,0x04,0x02}, /* / */
    {0x3E,0x51,0x49,0x45,0x3E}, /* 0 */ {0x00,0x42,0x7F,0x40,0x00}, /* 1 */
    {0x42,0x61,0x51,0x49,0x46}, /* 2 */ {0x21,0x41,0x45,0x4B,0x31}, /* 3 */
    {0x18,0x14,0x12,0x7F,0x10}, /* 4 */ {0x27,0x45,0x45,0x45,0x39}, /* 5 */
    {0x3C,0x4A,0x49,0x49,0x30}, /* 6 */ {0x01,0x71,0x09,0x05,0x03}, /* 7 */
    {0x36,0x49,0x49,0x49,0x36}, /* 8 */ {0x06,0x49,0x49,0x29,0x1E}, /* 9 */
    {0x00,0x36,0x36,0x00,0x00}, /* : */ {0x00,0x56,0x36,0x00,0x00}, /* ; */
    {0x08,0x14,0x22,0x41,0x00}, /* < */ {0x14,0x14,0x14,0x14,0x14}, /* = */
    {0x00,0x41,0x22,0x14,0x08}, /* > */ {0x02,0x01,0x51,0x09,0x06}, /* ? */
    {0x32,0x49,0x79,0x41,0x3E}, /* @ */ {0x7E,0x11,0x11,0x11,0x7E}, /* A */
    {0x7F,0x49,0x49,0x49,0x36}, /* B */ {0x3E,0x41,0x41,0x41,0x22}, /* C */
    {0x7F,0x41,0x41,0x22,0x1C}, /* D */ {0x7F,0x49,0x49,0x49,0x41}, /* E */
    {0x7F,0x09,0x09,0x09,0x01}, /* F */ {0x3E,0x41,0x49,0x49,0x7A}, /* G */
    {0x7F,0x08,0x08,0x08,0x7F}, /* H */ {0x00,0x41,0x7F,0x41,0x00}, /* I */
    {0x20,0x40,0x41,0x3F,0x01}, /* J */ {0x7F,0x08,0x14,0x22,0x41}, /* K */
    {0x7F,0x40,0x40,0x40,0x40}, /* L */ {0x7F,0x02,0x0C,0x02,0x7F}, /* M */
    {0x7F,0x04,0x08,0x10,0x7F}, /* N */ {0x3E,0x41,0x41,0x41,0x3E}, /* O */
    {0x7F,0x09,0x09,0x09,0x06}, /* P */ {0x3E,0x41,0x51,0x21,0x5E}, /* Q */
    {0x7F,0x09,0x19,0x29,0x46}, /* R */ {0x46,0x49,0x49,0x49,0x31}, /* S */
    {0x01,0x01,0x7F,0x01,0x01}, /* T */ {0x3F,0x40,0x40,0x40,0x3F}, /* U */
    {0x1F,0x20,0x40,0x20,0x1F}, /* V */ {0x3F,0x40,0x38,0x40,0x3F}, /* W */
    {0x63,0x14,0x08,0x14,0x63}, /* X */ {0x07,0x08,0x70,0x08,0x07}, /* Y */
    {0x61,0x51,0x49,0x45,0x43}, /* Z */ {0x00,0x7F,0x41,0x41,0x00}, /* [ */
    {0x02,0x04,0x08,0x10,0x20}, /* \ */ {0x00,0x41,0x41,0x7F,0x00}, /* ] */
    {0x04,0x02,0x01,0x02,0x04}, /* ^ */ {0x40,0x40,0x40,0x40,0x40}, /* _ */
    {0x00,0x01,0x02,0x04,0x00}, /* ` */ {0x20,0x54,0x54,0x54,0x78}, /* a */
    {0x7F,0x48,0x44,0x44,0x38}, /* b */ {0x38,0x44,0x44,0x44,0x20}, /* c */
    {0x38,0x44,0x44,0x48,0x7F}, /* d */ {0x38,0x54,0x54,0x54,0x18}, /* e */
    {0x08,0x7E,0x09,0x01,0x02}, /* f */ {0x0C,0x52,0x52,0x52,0x3E}, /* g */
    {0x7F,0x08,0x04,0x04,0x78}, /* h */ {0x00,0x44,0x7D,0x40,0x00}, /* i */
    {0x20,0x40,0x44,0x3D,0x00}, /* j */ {0x7F,0x10,0x28,0x44,0x00}, /* k */
    {0x00,0x41,0x7F,0x40,0x00}, /* l */ {0x7C,0x04,0x18,0x04,0x78}, /* m */
    {0x7C,0x08,0x04,0x04,0x78}, /* n */ {0x38,0x44,0x44,0x44,0x38}, /* o */
    {0x7C,0x14,0x14,0x14,0x08}, /* p */ {0x08,0x14,0x14,0x18,0x7C}, /* q */
    {0x7C,0x08,0x04,0x04,0x08}, /* r */ {0x48,0x54,0x54,0x54,0x20}, /* s */
    {0x04,0x3F,0x44,0x40,0x20}, /* t */ {0x3C,0x40,0x40,0x20,0x7C}, /* u */
    {0x1C,0x20,0x40,0x20,0x1C}, /* v */ {0x3C,0x40,0x30,0x40,0x3C}, /* w */
    {0x44,0x28,0x10,0x28,0x44}, /* x */ {0x0C,0x50,0x50,0x50,0x3C}, /* y */
    {0x44,0x64,0x54,0x4C,0x44}, /* z */ {0x00,0x08,0x36,0x41,0x00}, /* { */
    {0x00,0x00,0x7F,0x00,0x00}, /* | */ {0x00,0x41,0x36,0x08,0x00}, /* } */
    {0x10,0x08,0x08,0x10,0x08}  /* ~ */
};

esp_err_t gfx_init(void)
{
    /* 1. 初始化 LEDC PWM 背光（初始亮度 0%，避免開機白屏閃爍） */
    ledc_timer_config_t timer_cfg = {
        .speed_mode = BL_LEDC_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = BL_LEDC_TIMER,
        .freq_hz = BL_LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t ret = ledc_timer_config(&timer_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "LEDC Timer 初始化失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    ledc_channel_config_t ch_cfg = {
        .gpio_num = BOARD_TFT_PIN_BL,
        .speed_mode = BL_LEDC_MODE,
        .channel = BL_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BL_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ret = ledc_channel_config(&ch_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "LEDC Channel 初始化失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 2. 配置共享 DMA 繪圖緩衝與傳送完成同步訊號量 */
    s_dma_done_sem = xSemaphoreCreateBinary();
    if (s_dma_done_sem == NULL) {
        ESP_LOGE(TAG, "無法建立 LCD DMA 同步訊號量");
        return ESP_ERR_NO_MEM;
    }
    s_dma_buf = heap_caps_malloc(DMA_BUF_PIXELS * sizeof(uint16_t), MALLOC_CAP_DMA);
    if (s_dma_buf == NULL) {
        ESP_LOGE(TAG, "無法配置 LCD DMA 緩衝區");
        return ESP_ERR_NO_MEM;
    }

    /* 3. 初始化 HSPI 匯流排 */
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_TFT_PIN_MOSI,
        .miso_io_num = BOARD_TFT_PIN_MISO,
        .sclk_io_num = BOARD_TFT_PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = DMA_BUF_PIXELS * sizeof(uint16_t),
    };
    ret = spi_bus_initialize(BOARD_TFT_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TFT SPI 初始化失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = BOARD_TFT_PIN_DC,
        .cs_gpio_num = BOARD_TFT_PIN_CS,
        .pclk_hz = 26 * 1000 * 1000,   /* 26 MHz 提升動畫流暢度 */
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
        .on_color_trans_done = lcd_on_color_trans_done,
    };
    ret = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_TFT_SPI_HOST, &io_cfg, &io_handle);
    if (ret != ESP_OK) {
        return ret;
    }

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_TFT_PIN_RST,
#ifdef CONFIG_OVEN_LCD_BGR_ORDER
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
#else
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
#endif
        .bits_per_pixel = 16,
    };
    ret = esp_lcd_new_panel_st7789(io_handle, &panel_cfg, &s_panel);
    if (ret != ESP_OK) {
        return ret;
    }

    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));

#ifdef CONFIG_OVEN_LCD_INVERT_COLOR
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
#else
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, false));
#endif

    /* 設定橫向 320x240（USB 接口於右側，對應使用者實拍方向，正向無鏡像） */
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, true, true));

    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
    gfx_fill_screen(COLOR_BG_DARK);
    return ESP_OK;
}

void gfx_set_backlight(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    s_backlight_pct = percent;
    uint32_t duty = (percent * 255U) / 100U;
    ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty);
    ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
}

void gfx_fade_backlight(uint8_t target_percent, uint32_t duration_ms)
{
    if (target_percent > 100) {
        target_percent = 100;
    }
    int start = s_backlight_pct;
    int diff = (int)target_percent - start;
    if (diff == 0 || duration_ms == 0) {
        gfx_set_backlight(target_percent);
        return;
    }

    const int steps = 20;
    uint32_t step_delay = duration_ms / steps;
    if (step_delay < 10) {
        step_delay = 10;
    }
    for (int i = 1; i <= steps; i++) {
        int val = start + (diff * i) / steps;
        gfx_set_backlight((uint8_t)val);
        vTaskDelay(pdMS_TO_TICKS(step_delay));
    }
}

uint8_t gfx_get_backlight(void)
{
    return s_backlight_pct;
}

void gfx_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (s_panel == NULL || s_dma_buf == NULL || w <= 0 || h <= 0) {
        return;
    }

    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > GFX_WIDTH) ? GFX_WIDTH : (x + w);
    int y1 = (y + h > GFX_HEIGHT) ? GFX_HEIGHT : (y + h);
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    int rw = x1 - x0;
    int max_lines = DMA_BUF_PIXELS / rw;
    if (max_lines < 1) {
        max_lines = 1;
    }

    int fill_count = rw * ((y1 - y0 < max_lines) ? (y1 - y0) : max_lines);
    for (int i = 0; i < fill_count; i++) {
        s_dma_buf[i] = color;
    }

    for (int cy = y0; cy < y1; cy += max_lines) {
        int cy_end = (cy + max_lines < y1) ? (cy + max_lines) : y1;
        lcd_draw_sync(x0, cy, x1, cy_end, s_dma_buf);
    }
}

void gfx_fill_screen(uint16_t color)
{
    gfx_fill_rect(0, 0, GFX_WIDTH, GFX_HEIGHT, color);
}

void gfx_draw_hline(int x, int y, int w, uint16_t color)
{
    gfx_fill_rect(x, y, w, 1, color);
}

void gfx_draw_vline(int x, int y, int h, uint16_t color)
{
    gfx_fill_rect(x, y, 1, h, color);
}

void gfx_draw_rect(int x, int y, int w, int h, uint16_t color)
{
    gfx_draw_hline(x, y, w, color);
    gfx_draw_hline(x, y + h - 1, w, color);
    gfx_draw_vline(x, y, h, color);
    gfx_draw_vline(x + w - 1, y, h, color);
}

void gfx_draw_crosshair(int cx, int cy, int radius, uint16_t color)
{
    gfx_draw_hline(cx - radius, cy, radius * 2 + 1, color);
    gfx_draw_vline(cx, cy - radius, radius * 2 + 1, color);
    gfx_draw_rect(cx - 4, cy - 4, 9, 9, color);
}

void gfx_draw_char(int x, int y, char c, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (s_panel == NULL || s_dma_buf == NULL || scale == 0) {
        return;
    }
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const uint8_t *glyph = s_font5x7[(int)c - 0x20];
    int cw = 6 * scale;
    int ch = 8 * scale;
    if (x < 0 || y < 0 || x + cw > GFX_WIDTH || y + ch > GFX_HEIGHT) {
        return;
    }
    if (cw * ch > DMA_BUF_PIXELS) {
        return;
    }

    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 6; col++) {
            bool on = (col < 5 && row < 7) ? ((glyph[col] >> row) & 0x01) : false;
            uint16_t px = on ? fg : bg;
            for (int sy = 0; sy < scale; sy++) {
                int py = row * scale + sy;
                for (int sx = 0; sx < scale; sx++) {
                    s_dma_buf[py * cw + (col * scale + sx)] = px;
                }
            }
        }
    }
    lcd_draw_sync(x, y, x + cw, y + ch, s_dma_buf);
}

void gfx_draw_string(int x, int y, const char *str, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (str == NULL) {
        return;
    }
    int cx = x;
    int step = 6 * scale;
    while (*str != '\0') {
        if (cx + step > GFX_WIDTH) {
            break;
        }
        gfx_draw_char(cx, y, *str, fg, bg, scale);
        cx += step;
        str++;
    }
}

void gfx_draw_string_centered(int y, const char *str, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (str == NULL) {
        return;
    }
    int len = (int)strlen(str);
    int total_w = len * 6 * scale;
    int x = (GFX_WIDTH - total_w) / 2;
    if (x < 0) {
        x = 0;
    }
    gfx_draw_string(x, y, str, fg, bg, scale);
}

void gfx_draw_button(int x, int y, int w, int h, const char *label,
                     uint16_t bg, uint16_t border, uint16_t text_color, uint8_t scale)
{
    gfx_fill_rect(x, y, w, h, bg);
    gfx_draw_rect(x, y, w, h, border);
    if (label != NULL) {
        int len = (int)strlen(label);
        int tw = len * 6 * scale;
        int th = 8 * scale;
        int tx = x + (w - tw) / 2;
        int ty = y + (h - th) / 2;
        gfx_draw_string(tx, ty, label, text_color, bg, scale);
    }
}

/**
 * @brief 二分搜尋 16x16 繁體中文字庫
 */
static const uint8_t *find_zh16_glyph(uint32_t cp)
{
    int lo = 0;
    int hi = FONT_ZH16_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t mcp = s_font_zh16[mid].codepoint;
        if (mcp == cp) {
            return s_font_zh16[mid].rows;
        } else if (mcp < cp) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return NULL;
}

static void draw_zh16_glyph(int x, int y, const uint8_t *rows, uint16_t fg, uint16_t bg)
{
    if (s_panel == NULL || s_dma_buf == NULL || rows == NULL) {
        return;
    }
    if (x < 0 || y < 0 || x + 16 > GFX_WIDTH || y + 16 > GFX_HEIGHT) {
        return;
    }

    for (int r = 0; r < 16; r++) {
        uint8_t b0 = rows[r * 2];
        uint8_t b1 = rows[r * 2 + 1];
        for (int c = 0; c < 8; c++) {
            s_dma_buf[r * 16 + c]     = (b0 & (0x80 >> c)) ? fg : bg;
            s_dma_buf[r * 16 + c + 8] = (b1 & (0x80 >> c)) ? fg : bg;
        }
    }
    lcd_draw_sync(x, y, x + 16, y + 16, s_dma_buf);
}

/**
 * @brief 解碼下一個 UTF-8 字元並回傳前進位元組數
 */
static int decode_utf8_next(const char *s, uint32_t *out_cp)
{
    uint8_t c0 = (uint8_t)s[0];
    if (c0 < 0x80) {
        *out_cp = c0;
        return 1;
    } else if ((c0 & 0xE0) == 0xC0 && s[1] != '\0') {
        *out_cp = ((uint32_t)(c0 & 0x1F) << 6) | (uint32_t)((uint8_t)s[1] & 0x3F);
        return 2;
    } else if ((c0 & 0xF0) == 0xE0 && s[1] != '\0' && s[2] != '\0') {
        *out_cp = ((uint32_t)(c0 & 0x0F) << 12) |
                  ((uint32_t)((uint8_t)s[1] & 0x3F) << 6) |
                  (uint32_t)((uint8_t)s[2] & 0x3F);
        return 3;
    }
    *out_cp = '?';
    return 1;
}

static int measure_utf8_width(const char *s)
{
    int w = 0;
    while (*s != '\0') {
        uint32_t cp = 0;
        int step = decode_utf8_next(s, &cp);
        w += (cp < 0x80) ? 8 : 16;
        s += step;
    }
    return w;
}

void gfx_draw_utf8(int x, int y, const char *utf8_str, uint16_t fg, uint16_t bg)
{
    if (utf8_str == NULL) {
        return;
    }
    int cx = x;
    const char *p = utf8_str;
    while (*p != '\0') {
        uint32_t cp = 0;
        int step = decode_utf8_next(p, &cp);
        if (cp < 0x80) {
            if (cx + 8 > GFX_WIDTH) {
                break;
            }
            /* ASCII 垂直置中對齊 16px 中文字高度 */
            gfx_fill_rect(cx, y, 8, 16, bg);
            gfx_draw_char(cx + 1, y + 4, (char)cp, fg, bg, 1);
            cx += 8;
        } else {
            if (cx + 16 > GFX_WIDTH) {
                break;
            }
            const uint8_t *rows = find_zh16_glyph(cp);
            if (rows != NULL) {
                draw_zh16_glyph(cx, y, rows, fg, bg);
            } else {
                gfx_fill_rect(cx, y, 16, 16, bg);
                gfx_draw_char(cx + 5, y + 4, '?', fg, bg, 1);
            }
            cx += 16;
        }
        p += step;
    }
}

void gfx_draw_utf8_centered(int y, const char *utf8_str, uint16_t fg, uint16_t bg)
{
    if (utf8_str == NULL) {
        return;
    }
    int total_w = measure_utf8_width(utf8_str);
    int x = (GFX_WIDTH - total_w) / 2;
    if (x < 0) {
        x = 0;
    }
    gfx_draw_utf8(x, y, utf8_str, fg, bg);
}

void gfx_draw_button_utf8(int x, int y, int w, int h, const char *label,
                          uint16_t bg, uint16_t border, uint16_t text_color)
{
    gfx_fill_rect(x, y, w, h, bg);
    gfx_draw_rect(x, y, w, h, border);
    if (label != NULL) {
        int tw = measure_utf8_width(label);
        int tx = x + (w - tw) / 2;
        int ty = y + (h - 16) / 2;
        gfx_draw_utf8(tx, ty, label, text_color, bg);
    }
}

bool gfx_draw_rgb565_file(int x, int y, int w, int h, const char *path)
{
    if (s_panel == NULL || s_dma_buf == NULL || path == NULL || w <= 0 || h <= 0) {
        return false;
    }
    if (x < 0 || y < 0 || x + w > GFX_WIDTH || y + h > GFX_HEIGHT) {
        return false;
    }

    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }

    int max_lines = DMA_BUF_PIXELS / w;
    if (max_lines < 1) {
        fclose(fp);
        return false;
    }

    bool ok = true;
    for (int row = 0; row < h; row += max_lines) {
        int chunk = (row + max_lines <= h) ? max_lines : (h - row);
        size_t need = (size_t)(w * chunk) * sizeof(uint16_t);
        if (fread(s_dma_buf, 1, need, fp) != need) {
            ok = false;
            break;
        }
        lcd_draw_sync(x, y + row, x + w, y + row + chunk, s_dma_buf);
    }

    fclose(fp);
    return ok;
}
