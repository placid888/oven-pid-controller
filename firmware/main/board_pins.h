/**
 * @file board_pins.h
 * @brief ESP32-2432S028（雙 USB 改版）與方案 A 外部擴充腳位集中定義
 *
 * 所有 GPIO 與 PCF8574T 位元皆集中管理於此檔，避免各模組硬編碼腳位造成衝突。
 */

#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "driver/gpio.h"
#include "driver/spi_master.h"

/* =========================================================================
 * 1. 板載 2.8 吋 TFT 螢幕（HSPI / SPI2_HOST）
 * ========================================================================= */
#define BOARD_TFT_SPI_HOST      SPI2_HOST
#define BOARD_TFT_PIN_MOSI      GPIO_NUM_13
#define BOARD_TFT_PIN_MISO      GPIO_NUM_12
#define BOARD_TFT_PIN_SCLK      GPIO_NUM_14
#define BOARD_TFT_PIN_CS        GPIO_NUM_15
#define BOARD_TFT_PIN_DC        GPIO_NUM_2
#define BOARD_TFT_PIN_RST       GPIO_NUM_NC   /* 面板未獨立引出 RST，採軟體復位 */
#define BOARD_TFT_PIN_BL        GPIO_NUM_21   /* 背光控制（高電位點亮） */

#define BOARD_TFT_WIDTH         240
#define BOARD_TFT_HEIGHT        320

/* =========================================================================
 * 2. 板載 XPT2046 電阻式觸控（獨立軟體 SPI，避免佔用 VSPI）
 * ========================================================================= */
#define BOARD_TOUCH_PIN_CLK     GPIO_NUM_25
#define BOARD_TOUCH_PIN_MOSI    GPIO_NUM_32
#define BOARD_TOUCH_PIN_MISO    GPIO_NUM_39   /* 僅支援輸入（無內建上下拉） */
#define BOARD_TOUCH_PIN_CS      GPIO_NUM_33
#define BOARD_TOUCH_PIN_IRQ     GPIO_NUM_36   /* 低電位代表觸控按下（僅支援輸入） */

/* =========================================================================
 * 3. 雙路 MAX31855 K 型熱電偶（TF 卡槽排線，VSPI / SPI3_HOST）
 *    注意：GPIO 5 為 Strapping Pin（開機預設 HIGH），適合作為 Active-LOW CS
 * ========================================================================= */
#define BOARD_TC_SPI_HOST       SPI3_HOST
#define BOARD_TC_PIN_CLK        GPIO_NUM_18
#define BOARD_TC_PIN_MISO       GPIO_NUM_19
#define BOARD_TC_PIN_CS_TOP     GPIO_NUM_5    /* 上火感測器 CS（低電位有效） */
#define BOARD_TC_PIN_CS_BOT     GPIO_NUM_23   /* 下火感測器 CS（取代未用的 MOSI） */

/* =========================================================================
 * 4. 外部 I2C 擴充（4P 1.25mm 擴充座 -> 3.3V/5V 準位轉換 -> PCF8574T）
 * ========================================================================= */
#define BOARD_I2C_PIN_SCL       GPIO_NUM_22
#define BOARD_I2C_PIN_SDA       GPIO_NUM_27
#define BOARD_PCF8574_ADDR      0x20          /* 預設位址（A0=A1=A2=GND） */

/* PCF8574T 位元分配（5V 供電，上電預設全 HIGH = 全部安全關閉，LOW = 導通） */
#define PCF_BIT_SSR_TOP         (1U << 0)     /* P0: 上火 SSR- */
#define PCF_BIT_SSR_BOT         (1U << 1)     /* P1: 下火 SSR- */
#define PCF_BIT_RELAY_MAIN      (1U << 2)     /* P2: 30A 總控安全繼電器 */
#define PCF_BIT_RELAY_LIGHT     (1U << 3)     /* P3: 烤箱照明燈繼電器 */
#define PCF_BIT_RELAY_FAN       (1U << 4)     /* P4: 循環風扇繼電器 */
/* P5 ~ P7 預留給蜂鳴器、烤箱門微動開關等未來擴充 */

/* =========================================================================
 * 5. 板載預留語音接口（未來擴充）
 * ========================================================================= */
#define BOARD_SPEAKER_PIN       GPIO_NUM_26

#endif /* BOARD_PINS_H */
