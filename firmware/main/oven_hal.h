/**
 * @file oven_hal.h
 * @brief 烤箱硬體抽象層（支援 CONFIG_OVEN_SIMULATION_MODE 虛擬熱力學模擬與實機 MAX31855/PCF8574T 無縫切換）
 */

#ifndef OVEN_HAL_H
#define OVEN_HAL_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "app_state.h"

typedef struct {
    float temp_c;
    bool fault;
    bool open_circuit;
    bool short_gnd;
    bool short_vcc;
} tc_reading_t;

typedef struct {
    bool ssr_top;
    bool ssr_bot;
    bool relay_main;
    bool relay_light;
    bool relay_fan;
} oven_outputs_t;

/**
 * @brief 初始化硬體抽象層（實機模式：VSPI MAX31855 + I2C PCF8574T；模擬模式：熱力學模型）
 */
esp_err_t oven_hal_init(void);

/**
 * @brief 讀取上火或下火熱電偶溫度與故障旗標
 */
esp_err_t oven_hal_read_tc(bool is_top, tc_reading_t *out_read);

/**
 * @brief 更新所有輸出狀態（雙 SSR + 30A 總控 + 燈 + 風扇）；安全預設全關閉
 */
esp_err_t oven_hal_write_outputs(const oven_outputs_t *outputs);

/**
 * @brief 推進虛擬烤箱物理模擬一步（僅模擬模式有效，實機模式為空操作）
 */
void oven_hal_sim_step(float dt_sec);

/**
 * @brief 模擬模式專用：注入或清除測試故障（驗證安全斷電鎖定機制）
 */
void oven_hal_sim_inject_fault(oven_fault_t fault);

#endif /* OVEN_HAL_H */
