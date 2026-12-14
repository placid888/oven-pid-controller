/**
 * @file touch_xpt2046.c
 * @brief XPT2046 軟體 SPI 驅動、中位數抗干擾濾波與 3 點線性校正實作
 */

#include "touch_xpt2046.h"
#include "board_pins.h"
#include "display_gfx.h"
#include "audio_sfx.h"

#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"

static const char *TAG = "TOUCH_XPT2046";

#define XPT2046_CMD_READ_X  0xD0
#define XPT2046_CMD_READ_Y  0x90

#define TOUCH_NVS_NS        "touch_cal"
#define TOUCH_NVS_KEY       "cal_v1"
#define TOUCH_CAL_MAGIC     0x5443414DU /* "TCAM" - 翻正橫向後重新校正 */

/* 3 點校正目標座標（橫向 320x240） */
#define CAL_X1              35
#define CAL_Y1              35
#define CAL_X2              285
#define CAL_Y2              35
#define CAL_X3              285
#define CAL_Y3              205

typedef struct {
    uint32_t magic;
    uint8_t swap_xy;        /* 1 代表原始 X/Y 需互換對應至橫向螢幕 */
    int32_t raw_left;       /* 對應螢幕 X = CAL_X1 的原始值 */
    int32_t raw_right;      /* 對應螢幕 X = CAL_X2 的原始值 */
    int32_t raw_top;        /* 對應螢幕 Y = CAL_Y2 的原始值 */
    int32_t raw_bottom;     /* 對應螢幕 Y = CAL_Y3 的原始值 */
} touch_cal_data_t;

static touch_cal_data_t s_cal = {0};
static bool s_calibrated = false;

static uint16_t xpt_read_channel(uint8_t cmd)
{
    uint16_t result = 0;

    gpio_set_level(BOARD_TOUCH_PIN_CS, 0);
    esp_rom_delay_us(2);

    for (int i = 7; i >= 0; i--) {
        gpio_set_level(BOARD_TOUCH_PIN_MOSI, (cmd >> i) & 0x01);
        esp_rom_delay_us(2);
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 1);
        esp_rom_delay_us(2);
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 0);
    }

    gpio_set_level(BOARD_TOUCH_PIN_MOSI, 0);
    for (int i = 0; i < 12; i++) {
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 1);
        esp_rom_delay_us(2);
        result = (uint16_t)((result << 1) | (gpio_get_level(BOARD_TOUCH_PIN_MISO) & 0x01));
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 0);
        esp_rom_delay_us(2);
    }

    for (int i = 0; i < 4; i++) {
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 1);
        esp_rom_delay_us(2);
        gpio_set_level(BOARD_TOUCH_PIN_CLK, 0);
        esp_rom_delay_us(2);
    }

    gpio_set_level(BOARD_TOUCH_PIN_CS, 1);
    return result;
}

static int cmp_u16(const void *a, const void *b)
{
    uint16_t va = *(const uint16_t *)a;
    uint16_t vb = *(const uint16_t *)b;
    return (va > vb) - (va < vb);
}

/**
 * @brief 取 5 次樣本的中位數，濾除電阻觸控瞬間雜訊
 */
static bool xpt_read_raw_median(uint16_t *raw_x, uint16_t *raw_y)
{
    if (gpio_get_level(BOARD_TOUCH_PIN_IRQ) != 0) {
        return false;
    }

    uint16_t xs[5];
    uint16_t ys[5];
    for (int i = 0; i < 5; i++) {
        xs[i] = xpt_read_channel(XPT2046_CMD_READ_X);
        ys[i] = xpt_read_channel(XPT2046_CMD_READ_Y);
    }

    qsort(xs, 5, sizeof(uint16_t), cmp_u16);
    qsort(ys, 5, sizeof(uint16_t), cmp_u16);

    *raw_x = xs[2];
    *raw_y = ys[2];
    return (*raw_x > 50 && *raw_x < 4050 && *raw_y > 50 && *raw_y < 4050);
}

static esp_err_t touch_load_nvs(void)
{
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(TOUCH_NVS_NS, NVS_READONLY, &handle);
    if (ret != ESP_OK) {
        return ret;
    }

    size_t len = sizeof(s_cal);
    ret = nvs_get_blob(handle, TOUCH_NVS_KEY, &s_cal, &len);
    nvs_close(handle);

    if (ret == ESP_OK && len == sizeof(s_cal) && s_cal.magic == TOUCH_CAL_MAGIC &&
        s_cal.raw_right != s_cal.raw_left && s_cal.raw_bottom != s_cal.raw_top) {
        s_calibrated = true;
        ESP_LOGI(TAG, "已從 NVS 載入觸控校正資料 (swap=%u, L=%ld R=%ld T=%ld B=%ld)",
                 s_cal.swap_xy, (long)s_cal.raw_left, (long)s_cal.raw_right,
                 (long)s_cal.raw_top, (long)s_cal.raw_bottom);
        return ESP_OK;
    }
    return ESP_ERR_NOT_FOUND;
}

static esp_err_t touch_save_nvs(void)
{
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(TOUCH_NVS_NS, NVS_READWRITE, &handle);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = nvs_set_blob(handle, TOUCH_NVS_KEY, &s_cal, sizeof(s_cal));
    if (ret == ESP_OK) {
        ret = nvs_commit(handle);
    }
    nvs_close(handle);
    return ret;
}

esp_err_t touch_init(void)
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
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ret = gpio_config(&in_cfg);
    if (ret != ESP_OK) {
        return ret;
    }

    touch_load_nvs();
    return ESP_OK;
}

bool touch_is_calibrated(void)
{
    return s_calibrated;
}

bool touch_is_pressed(void)
{
    return (gpio_get_level(BOARD_TOUCH_PIN_IRQ) == 0);
}

static void wait_calibration_tap(int target_x, int target_y, const char *step_label,
                                 uint16_t *out_rx, uint16_t *out_ry)
{
    gfx_fill_screen(COLOR_BG_DARK);
    gfx_draw_string_centered(86, "TOUCH CALIBRATION", COLOR_CYAN, COLOR_BG_DARK, 2);
    gfx_draw_string_centered(116, step_label, COLOR_WHITE, COLOR_BG_DARK, 1);
    gfx_draw_string_centered(136, "Tap the crosshair accurately", COLOR_GRAY, COLOR_BG_DARK, 1);
    gfx_draw_crosshair(target_x, target_y, 14, COLOR_ORANGE);

    /* 等待上一次觸碰完全放開 */
    while (touch_is_pressed()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    vTaskDelay(pdMS_TO_TICKS(120));

    /* 連續確認 3 次穩定按壓 */
    uint32_t sum_x = 0, sum_y = 0;
    int valid_cnt = 0;
    while (valid_cnt < 3) {
        uint16_t rx = 0, ry = 0;
        if (xpt_read_raw_median(&rx, &ry)) {
            sum_x += rx;
            sum_y += ry;
            valid_cnt++;
            vTaskDelay(pdMS_TO_TICKS(30));
        } else {
            sum_x = 0;
            sum_y = 0;
            valid_cnt = 0;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

    *out_rx = (uint16_t)(sum_x / 3);
    *out_ry = (uint16_t)(sum_y / 3);
    audio_sfx_play(SFX_TOUCH_CLICK);
    gfx_draw_crosshair(target_x, target_y, 14, COLOR_GREEN);

    while (touch_is_pressed()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    vTaskDelay(pdMS_TO_TICKS(200));
}

esp_err_t touch_run_calibration(void)
{
    uint16_t rx1 = 0, ry1 = 0;
    uint16_t rx2 = 0, ry2 = 0;
    uint16_t rx3 = 0, ry3 = 0;

    wait_calibration_tap(CAL_X1, CAL_Y1, "STEP 1/3: TOP-LEFT", &rx1, &ry1);
    wait_calibration_tap(CAL_X2, CAL_Y2, "STEP 2/3: TOP-RIGHT", &rx2, &ry2);
    wait_calibration_tap(CAL_X3, CAL_Y3, "STEP 3/3: BOTTOM-RIGHT", &rx3, &ry3);

    int32_t dx = abs((int32_t)rx2 - (int32_t)rx1);
    int32_t dy = abs((int32_t)ry2 - (int32_t)ry1);

    s_cal.magic = TOUCH_CAL_MAGIC;
    if (dx >= dy) {
        /* 原始 X 對應橫向螢幕 X，原始 Y 對應橫向螢幕 Y */
        s_cal.swap_xy = 0;
        s_cal.raw_left = rx1;
        s_cal.raw_right = rx2;
        s_cal.raw_top = ry2;
        s_cal.raw_bottom = ry3;
    } else {
        /* 原始 Y 對應橫向螢幕 X，原始 X 對應橫向螢幕 Y */
        s_cal.swap_xy = 1;
        s_cal.raw_left = ry1;
        s_cal.raw_right = ry2;
        s_cal.raw_top = rx2;
        s_cal.raw_bottom = rx3;
    }

    if (s_cal.raw_right == s_cal.raw_left || s_cal.raw_bottom == s_cal.raw_top) {
        ESP_LOGE(TAG, "觸控校正數值異常，請重新校正");
        return ESP_ERR_INVALID_STATE;
    }

    s_calibrated = true;
    esp_err_t ret = touch_save_nvs();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "校正資料寫入 NVS 失敗: %s", esp_err_to_name(ret));
    } else {
        ESP_LOGI(TAG, "觸控校正完成並已儲存 (swap=%u, L=%ld R=%ld T=%ld B=%ld)",
                 s_cal.swap_xy, (long)s_cal.raw_left, (long)s_cal.raw_right,
                 (long)s_cal.raw_top, (long)s_cal.raw_bottom);
    }

    audio_sfx_play(SFX_CONFIRM);
    gfx_fill_screen(COLOR_BG_DARK);
    gfx_draw_string_centered(105, "CALIBRATION SAVED!", COLOR_GREEN, COLOR_BG_DARK, 2);
    vTaskDelay(pdMS_TO_TICKS(650));
    return ESP_OK;
}

bool touch_read(touch_point_t *out_pt)
{
    if (out_pt == NULL) {
        return false;
    }

    uint16_t rx = 0, ry = 0;
    if (!xpt_read_raw_median(&rx, &ry)) {
        return false;
    }

    out_pt->raw_x = rx;
    out_pt->raw_y = ry;

    if (!s_calibrated) {
        out_pt->x = (int)((rx * GFX_WIDTH) / 4096);
        out_pt->y = (int)((ry * GFX_HEIGHT) / 4096);
        return true;
    }

    int32_t axis_x = s_cal.swap_xy ? (int32_t)ry : (int32_t)rx;
    int32_t axis_y = s_cal.swap_xy ? (int32_t)rx : (int32_t)ry;

    int32_t sx = CAL_X1 + ((axis_x - s_cal.raw_left) * (CAL_X2 - CAL_X1)) / (s_cal.raw_right - s_cal.raw_left);
    int32_t sy = CAL_Y2 + ((axis_y - s_cal.raw_top) * (CAL_Y3 - CAL_Y2)) / (s_cal.raw_bottom - s_cal.raw_top);

    if (sx < 0) sx = 0;
    if (sx >= GFX_WIDTH) sx = GFX_WIDTH - 1;
    if (sy < 0) sy = 0;
    if (sy >= GFX_HEIGHT) sy = GFX_HEIGHT - 1;

    out_pt->x = (int)sx;
    out_pt->y = (int)sy;
    return true;
}
