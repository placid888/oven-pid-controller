/**
 * @file pid_controller.h
 * @brief 雙迴路獨立 PID 控制器（支援優格低溫防過衝：輸出限幅、積分分離、量測值微分煞車）
 */

#ifndef PID_CONTROLLER_H
#define PID_CONTROLLER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float kp;
    float ki;
    float kd;
    float output_max;           /* 最大輸出上限（烘焙 100%，優格限幅 12%） */
    float integral_band;        /* 積分分離區間（超過此誤差暫停積分） */
    float integral_max;         /* 積分項抗飽和上限 */
    float brake_slope_c_per_s;  /* 升溫斜率煞車門檻（>0 時啟用） */
    float hard_ceiling_offset;  /* 超出目標此溫差時強制歸零（>0 時啟用） */
} pid_profile_t;

typedef struct {
    pid_profile_t profile;
    float integral;
    float prev_measured;
    bool has_prev;
} pid_ctrl_t;

/**
 * @brief 取得預設烘焙模式或優格模式的 PID 參數組
 */
void pid_get_default_profile(bool is_yogurt, pid_profile_t *out_profile);

/**
 * @brief 重置 PID 內部積分與微分狀態
 */
void pid_reset(pid_ctrl_t *pid, const pid_profile_t *profile, float initial_temp);

/**
 * @brief 執行單次 PID 運算，回傳 0.0 ~ output_max 百分比
 */
float pid_compute(pid_ctrl_t *pid, float target, float measured, float dt_sec);

#endif /* PID_CONTROLLER_H */
