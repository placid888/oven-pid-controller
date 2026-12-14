/**
 * @file app_main.c
 * @brief 階段 1：ESP32-2432S028 螢幕點亮與 XPT2046 觸控驗證程式
 *
 * 驗證目標：
 * 1. 確認螢幕背光與 ST7789 驅動初始化是否正常。
 * 2. 畫面由上至下繪製「紅 / 綠 / 藍 / 白」四色區塊，確認色彩順序與反相設定。
 * 3. 讀取 XPT2046 原始觸控座標，於序列埠印出並在螢幕對應位置畫出黃色標記點。
 */

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

#include "board_pins.h"

static const char *TAG = "STAGE1_BRINGUP";

/* XPT2046 控制指令：12-bit 差動量測模式 */
#define XPT2046_CMD_READ_X      0xD0
#define XPT2046_CMD_READ_Y      0x90

/**
 * @brief 將 8-bit RGB 轉為 SPI 螢幕所需的大端序（Big-Endian）RGB565 格式
 */
static inline uint16_t rgb565_be(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t val = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return (uint16_t)((val >> 8) | (val << 8));
}

/**
 * @brief 填滿指定矩形區域為單一顏色（分段傳送，避免佔用過大靜態 RAM）
 */
static esp_err_t lcd_fill_rect(esp_lcd_panel_handle_t panel,
                               int x0, int y0, int x1, int y1,
                               uint16_t color_be)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > BOARD_TFT_WIDTH) x1 = BOARD_TFT_WIDTH;
    if (y1 > BOARD_TFT_HEIGHT) y1 = BOARD_TFT_HEIGHT;
    if (x0 >= x1 || y0 >= y1) {
        return ESP_OK;
    }

    const int width = x1 - x0;
    const int chunk_lines = 20;
    uint16_t *line_buf = heap_caps_malloc((size_t)(width * chunk_lines) * sizeof(uint16_t), MALLOC_CAP_DMA);
    if (line_buf == NULL) {
        ESP_LOGE(TAG, "DMA 緩衝區配置失敗");
        return ESP_ERR_NO_MEM;
    }

    for (int i = 0; i < width * chunk_lines; i++) {
        line_buf[i] = color_be;
    }

    esp_err_t ret = ESP_OK;
    for (int y = y0; y < y1; y += chunk_lines) {
        int y_end = (y + chunk_lines < y1) ? (y + chunk_lines) : y1;
        ret = esp_lcd_panel_draw_bitmap(panel, x0, y, x1, y_end, line_buf);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "繪圖失敗 (y=%d): %s", y, esp_err_to_name(ret));
            break;
        }
    }

    free(line_buf);
    return ret;
}

/**
 * @brief 初始化 2.8 吋 TFT 螢幕（HSPI + ST7789）與背光
 */
static esp_err_t lcd_init(esp_lcd_panel_handle_t *out_panel)
{
    /* 1. 先將背光腳位設為關閉，待螢幕初始化完成再點亮，避免開機白屏閃爍 */
    gpio_config_t bl_cfg = {
        .pin_bit_mask = (1ULL << BOARD_TFT_PIN_BL),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&bl_cfg);
    if (ret != ESP_OK) {
        return ret;
    }
    gpio_set_level(BOARD_TFT_PIN_BL, 0);

    /* 2. 初始化 HSPI 匯流排 */
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_TFT_PIN_MOSI,
        .miso_io_num = BOARD_TFT_PIN_MISO,
        .sclk_io_num = BOARD_TFT_PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BOARD_TFT_WIDTH * 40 * sizeof(uint16_t),
    };
    ret = spi_bus_initialize(BOARD_TFT_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TFT SPI 匯流排初始化失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 3. 建立 SPI LCD IO 控制介面 */
    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = BOARD_TFT_PIN_DC,
        .cs_gpio_num = BOARD_TFT_PIN_CS,
        .pclk_hz = 20 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ret = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_TFT_SPI_HOST, &io_cfg, &io_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "建立 LCD IO 失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 4. 建立 ST7789 面板驅動（雙 USB 版 ESP32-2432S028 常見驅動） */
    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_TFT_PIN_RST,
#ifdef CONFIG_OVEN_LCD_BGR_ORDER
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
#else
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
#endif
        .bits_per_pixel = 16,
    };
    ret = esp_lcd_new_panel_st7789(io_handle, &panel_cfg, out_panel);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "建立 ST7789 面板失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_ERROR_CHECK(esp_lcd_panel_reset(*out_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(*out_panel));

#ifdef CONFIG_OVEN_LCD_INVERT_COLOR
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(*out_panel, true));
#else
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(*out_panel, false));
#endif

    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(*out_panel, true));

    /* 點亮背光 */
    gpio_set_level(BOARD_TFT_PIN_BL, 1);
    return ESP_OK;
}

/**
 * @brief 初始化 XPT2046 觸控軟體 SPI 腳位
 */
static esp_err_t touch_init(void)
{
    gpio_config_t out_cfg = {
        .pin_bit_mask = (1ULL << BOARD_TOUCH_PIN_CLK) |
                        (1ULL << BOARD_TOUCH_PIN_MOSI) |
                        (1ULL << BOARD_TOUCH_PIN_CS),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&out_cfg);
    if (ret != ESP_OK) {
        return ret;
    }

    gpio_set_level(BOARD_TOUCH_PIN_CS, 1);
    gpio_set_level(BOARD_TOUCH_PIN_CLK, 0);
    gpio_set_level(BOARD_TOUCH_PIN_MOSI, 0);

    gpio_config_t in_cfg = {
        .pin_bit_mask = (1ULL << BOARD_TOUCH_PIN_MISO) |
                        (1ULL << BOARD_TOUCH_PIN_IRQ),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,   /* GPIO 36/39 無內建上下拉 */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&in_cfg);
}

/**
 * @brief 透過軟體 SPI 讀取 XPT2046 單一通道 12-bit 原始數值
 */
static uint16_t touch_read_channel(uint8_t cmd)
{
    uint16_t result = 0;

    gpio_set_level(BOARD_TOUCH_PIN_CS, 0);
    esp_rom_delay_us(2);

    /* 送出 8-bit 指令 */
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(BOARD_TOUCH_PIN_MOSI, (cmd >> i) & 0x01);
        esp_rom_delay_us(2);
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 1);
        esp_rom_delay_us(2);
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 0);
    }

    /* 等待忙碌週期並讀回 12-bit 數值 */
    gpio_set_level(BOARD_TOUCH_PIN_MOSI, 0);
    for (int i = 0; i < 12; i++) {
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 1);
        esp_rom_delay_us(2);
        result = (uint16_t)((result << 1) | (gpio_get_level(BOARD_TOUCH_PIN_MISO) & 0x01));
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 0);
        esp_rom_delay_us(2);
    }

    /* 補完剩餘 4 個時脈 */
    for (int i = 0; i < 4; i++) {
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 1);
        esp_rom_delay_us(2);
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 0);
        esp_rom_delay_us(2);
    }

    gpio_set_level(BOARD_TOUCH_PIN_CS, 1);
    return result;
}

/**
 * @brief 檢查是否觸碰並取 3 次平均原始座標
 */
static bool touch_get_raw(uint16_t *raw_x, uint16_t *raw_y)
{
    if (gpio_get_level(BOARD_TOUCH_PIN_IRQ) != 0) {
        return false;
    }

    uint32_t sum_x = 0;
    uint32_t sum_y = 0;
    const int samples = 3;

    for (int i = 0; i < samples; i++) {
        sum_x += touch_read_channel(XPT2046_CMD_READ_X);
        sum_y += touch_read_channel(XPT2046_CMD_READ_Y);
    }

    *raw_x = (uint16_t)(sum_x / samples);
    *raw_y = (uint16_t)(sum_y / samples);

    /* 過濾無效邊界雜訊（0 或 4095） */
    return (*raw_x > 50 && *raw_x < 4050 && *raw_y > 50 && *raw_y < 4050);
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== 烤箱雙 PID 溫控系統：階段 1 螢幕與觸控驗證 ===");
#ifdef CONFIG_OVEN_SIMULATION_MODE
    ESP_LOGI(TAG, "目前模式：虛擬烤箱模擬模式 (SIMULATION_MODE=ON)");
#else
    ESP_LOGI(TAG, "目前模式：真實硬體模式 (SIMULATION_MODE=OFF)");
#endif

    esp_lcd_panel_handle_t panel = NULL;
    esp_err_t ret = lcd_init(&panel);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "螢幕初始化失敗，停止啟動");
        return;
    }

    ret = touch_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "觸控初始化失敗: %s", esp_err_to_name(ret));
        return;
    }

    /* 由上至下繪製四色測試區塊：紅 -> 綠 -> 藍 -> 白 */
    ESP_LOGI(TAG, "開始繪製四色測試區塊（由上而下應為：紅、綠、藍、白）");
    ESP_ERROR_CHECK(lcd_fill_rect(panel, 0,   0, 240,  80, rgb565_be(255,   0,   0)));
    ESP_ERROR_CHECK(lcd_fill_rect(panel, 0,  80, 240, 160, rgb565_be(  0, 255,   0)));
    ESP_ERROR_CHECK(lcd_fill_rect(panel, 0, 160, 240, 240, rgb565_be(  0,   0, 255)));
    ESP_ERROR_CHECK(lcd_fill_rect(panel, 0, 240, 240, 320, rgb565_be(255, 255, 255)));

    ESP_LOGI(TAG, "測試畫面繪製完成！請輕觸螢幕四個角落觀察座標輸出。");

    const uint16_t marker_color = rgb565_be(255, 255, 0); /* 黃色觸控標記點 */
    while (1) {
        uint16_t raw_x = 0;
        uint16_t raw_y = 0;
        if (touch_get_raw(&raw_x, &raw_y)) {
            /* 粗略對應至 240x320，實測四角原始值後再做精準校正 */
            int px = (int)((raw_x * BOARD_TFT_WIDTH) / 4096);
            int py = (int)((raw_y * BOARD_TFT_HEIGHT) / 4096);
            ESP_LOGI(TAG, "觸控偵測 -> raw_x=%u, raw_y=%u (粗略座標 x=%d, y=%d)",
                     raw_x, raw_y, px, py);
            lcd_fill_rect(panel, px - 4, py - 4, px + 5, py + 5, marker_color);
            vTaskDelay(pdMS_TO_TICKS(120));
        } else {
            vTaskDelay(pdMS_TO_TICKS(30));
        }
    }
}
