/**
 * @file oven_hal.c
 * @brief 虛擬烤箱雙區熱力學模擬器 ＋ 實機 MAX31855 (VSPI) / PCF8574T (I2C) 驅動實作
 */

#include "oven_hal.h"
#include "board_pins.h"

#include <math.h>
#include <string.h>
#include "esp_log.h"

#ifndef CONFIG_OVEN_SIMULATION_MODE
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#endif

static const char *TAG = "OVEN_HAL";

#ifdef CONFIG_OVEN_SIMULATION_MODE

/* 虛擬烤箱狀態：包含加熱管餘熱慣性、上下區熱傳導、燈泡微幅發熱與風扇均溫 */
static float s_sim_ambient = 26.0f;
static float s_sim_top_temp = 26.0f;
static float s_sim_bot_temp = 26.0f;
static float s_sim_coil_top = 0.0f;   /* 加熱管儲存餘熱能量 (0~100) */
static float s_sim_coil_bot = 0.0f;
static oven_outputs_t s_sim_out = {0};
static oven_fault_t s_sim_fault = FAULT_NONE;

esp_err_t oven_hal_init(void)
{
    memset(&s_sim_out, 0, sizeof(s_sim_out));
    s_sim_top_temp = s_sim_ambient;
    s_sim_bot_temp = s_sim_ambient;
    s_sim_coil_top = 0.0f;
    s_sim_coil_bot = 0.0f;
    s_sim_fault = FAULT_NONE;
    ESP_LOGI(TAG, "已啟動【虛擬烤箱熱力學模擬模式】");
    return ESP_OK;
}

esp_err_t oven_hal_read_tc(bool is_top, tc_reading_t *out_read)
{
    if (out_read == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out_read, 0, sizeof(*out_read));

    if (is_top && s_sim_fault == FAULT_TC_TOP_OPEN) {
        out_read->fault = true;
        out_read->open_circuit = true;
        out_read->temp_c = NAN;
        return ESP_OK;
    }
    if (!is_top && s_sim_fault == FAULT_TC_BOT_OPEN) {
        out_read->fault = true;
        out_read->open_circuit = true;
        out_read->temp_c = NAN;
        return ESP_OK;
    }

    out_read->temp_c = is_top ? s_sim_top_temp : s_sim_bot_temp;
    return ESP_OK;
}

esp_err_t oven_hal_write_outputs(const oven_outputs_t *outputs)
{
    if (outputs == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_sim_out = *outputs;
    return ESP_OK;
}

void oven_hal_sim_step(float dt_sec)
{
    if (dt_sec <= 0.0f) {
        return;
    }

    /* 只有在 30A 總控繼電器閉合時，SSR 才能實際對加熱管供電 */
    bool top_powered = s_sim_out.relay_main && (s_sim_out.ssr_top || s_sim_fault == FAULT_SSR_RUNAWAY);
    bool bot_powered = s_sim_out.relay_main && s_sim_out.ssr_bot;

    /* 加熱管蓄熱與餘熱釋放（模擬真實金屬加熱管熱慣性） */
    float top_target_coil = top_powered ? 100.0f : 0.0f;
    float bot_target_coil = bot_powered ? 100.0f : 0.0f;
    s_sim_coil_top += (top_target_coil - s_sim_coil_top) * (dt_sec / 6.0f);
    s_sim_coil_bot += (bot_target_coil - s_sim_coil_bot) * (dt_sec / 6.0f);

    /* 25W 傳統烤箱燈泡提供溫和保溫熱量（約可維持 40~44°C） */
    float bulb_heat = s_sim_out.relay_light ? 0.16f : 0.0f;

    /* 腔體散熱與上下火熱交換（開循環風扇時上下區快速均溫） */
    float fan_mix = s_sim_out.relay_fan ? 0.12f : 0.025f;
    float cool_rate = s_sim_out.relay_fan ? 0.0085f : 0.0065f;

    float d_top = (s_sim_coil_top * 0.055f + bulb_heat
                   - (s_sim_top_temp - s_sim_ambient) * cool_rate
                   + (s_sim_bot_temp - s_sim_top_temp) * fan_mix) * dt_sec;

    float d_bot = (s_sim_coil_bot * 0.055f + bulb_heat * 0.7f
                   - (s_sim_bot_temp - s_sim_ambient) * cool_rate
                   + (s_sim_top_temp - s_sim_bot_temp) * fan_mix) * dt_sec;

    s_sim_top_temp += d_top;
    s_sim_bot_temp += d_bot;

    if (s_sim_fault == FAULT_OVER_TEMP) {
        s_sim_top_temp = 272.0f;
    }
}

void oven_hal_sim_inject_fault(oven_fault_t fault)
{
    s_sim_fault = fault;
    if (fault == FAULT_NONE && s_sim_top_temp > 250.0f) {
        s_sim_top_temp = 42.0f;
        s_sim_bot_temp = 42.0f;
    }
}

#else /* ==================== 實機硬體模式（方案 A） ==================== */

static spi_device_handle_t s_tc_top = NULL;
static spi_device_handle_t s_tc_bot = NULL;
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_pcf_dev = NULL;

esp_err_t oven_hal_init(void)
{
    /* 1. 初始化 VSPI（TF 卡槽排線：GPIO 18 CLK, 19 MISO, 5 CS_TOP, 23 CS_BOT） */
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = -1,
        .miso_io_num = BOARD_TC_PIN_MISO,
        .sclk_io_num = BOARD_TC_PIN_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 8,
    };
    esp_err_t ret = spi_bus_initialize(BOARD_TC_SPI_HOST, &bus_cfg, SPI_DMA_DISABLED);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "MAX31855 VSPI 初始化失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = 1 * 1000 * 1000,  /* 1 MHz 抗排線干擾 */
        .mode = 0,
        .spics_io_num = BOARD_TC_PIN_CS_TOP,
        .queue_size = 1,
    };
    ret = spi_bus_add_device(BOARD_TC_SPI_HOST, &dev_cfg, &s_tc_top);
    if (ret != ESP_OK) {
        return ret;
    }

    dev_cfg.spics_io_num = BOARD_TC_PIN_CS_BOT;
    ret = spi_bus_add_device(BOARD_TC_SPI_HOST, &dev_cfg, &s_tc_bot);
    if (ret != ESP_OK) {
        return ret;
    }

    /* 2. 初始化 I2C（4P 擴充座：GPIO 22 SCL, 27 SDA -> 準位板 -> PCF8574T） */
    i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_PIN_SDA,
        .scl_io_num = BOARD_I2C_PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ret = i2c_new_master_bus(&i2c_cfg, &s_i2c_bus);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C Bus 初始化失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    i2c_device_config_t pcf_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_PCF8574_ADDR,
        .scl_speed_hz = 100000,
    };
    ret = i2c_master_bus_add_device(s_i2c_bus, &pcf_cfg, &s_pcf_dev);
    if (ret != ESP_OK) {
        return ret;
    }

    /* 上電預設寫入 0xFF（Active-LOW 全關閉，保證所有繼電器與 SSR 安全斷開） */
    oven_outputs_t all_off = {0};
    return oven_hal_write_outputs(&all_off);
}

esp_err_t oven_hal_read_tc(bool is_top, tc_reading_t *out_read)
{
    if (out_read == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out_read, 0, sizeof(*out_read));

    spi_device_handle_t dev = is_top ? s_tc_top : s_tc_bot;
    uint8_t rx[4] = {0};
    spi_transaction_t t = {
        .length = 32,
        .rx_buffer = rx,
    };
    esp_err_t ret = spi_device_transmit(dev, &t);
    if (ret != ESP_OK) {
        out_read->fault = true;
        out_read->temp_c = NAN;
        return ret;
    }

    uint32_t raw = ((uint32_t)rx[0] << 24) | ((uint32_t)rx[1] << 16) |
                   ((uint32_t)rx[2] << 8)  | (uint32_t)rx[3];

    if (raw & (1UL << 16)) {
        out_read->fault = true;
        out_read->open_circuit = (raw & 0x01) != 0;
        out_read->short_gnd = (raw & 0x02) != 0;
        out_read->short_vcc = (raw & 0x04) != 0;
        out_read->temp_c = NAN;
        return ESP_OK;
    }

    /* 解析 14-bit 有號溫度值（bit 31..18，解析度 0.25°C） */
    int16_t tc_val = (int16_t)(raw >> 18);
    if (raw & 0x80000000UL) {
        tc_val |= (int16_t)0xC000;
    }
    out_read->temp_c = (float)tc_val * 0.25f;
    return ESP_OK;
}

esp_err_t oven_hal_write_outputs(const oven_outputs_t *outputs)
{
    if (outputs == NULL || s_pcf_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Active-LOW：bit=1 關閉、bit=0 導通 */
    uint8_t byte = 0xFF;
    if (outputs->ssr_top)     byte &= (uint8_t)(~PCF_BIT_SSR_TOP);
    if (outputs->ssr_bot)     byte &= (uint8_t)(~PCF_BIT_SSR_BOT);
    if (outputs->relay_main)  byte &= (uint8_t)(~PCF_BIT_RELAY_MAIN);
    if (outputs->relay_light) byte &= (uint8_t)(~PCF_BIT_RELAY_LIGHT);
    if (outputs->relay_fan)   byte &= (uint8_t)(~PCF_BIT_RELAY_FAN);

    esp_err_t ret = i2c_master_transmit(s_pcf_dev, &byte, 1, 50);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "PCF8574T I2C 寫入失敗: %s", esp_err_to_name(ret));
    }
    return ret;
}

void oven_hal_sim_step(float dt_sec) { (void)dt_sec; }
void oven_hal_sim_inject_fault(oven_fault_t fault) { (void)fault; }

#endif /* CONFIG_OVEN_SIMULATION_MODE */
