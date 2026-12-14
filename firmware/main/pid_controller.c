/**
 * @file pid_controller.c
 * @brief 獨立 PID 演算法實作（含積分分離、量測值微分與優格模式防過衝策略）
 */

#include "pid_controller.h"
#include <math.h>

void pid_get_default_profile(bool is_yogurt, pid_profile_t *out_profile)
{
    if (out_profile == NULL) {
        return;
    }

    if (is_yogurt) {
        /* 優格低溫發酵：嚴格限制輸出上限 12%，提前微分煞車，避免餘熱衝破 48°C */
        out_profile->kp = 2.2f;
        out_profile->ki = 0.03f;
        out_profile->kd = 18.0f;
        out_profile->output_max = 12.0f;
        out_profile->integral_band = 3.0f;
        out_profile->integral_max = 6.0f;
        out_profile->brake_slope_c_per_s = 0.035f;
        out_profile->hard_ceiling_offset = 1.2f;
    } else {
        /* 一般烘焙模式：快速響應、100% 滿載輸出 */
        out_profile->kp = 4.5f;
        out_profile->ki = 0.08f;
        out_profile->kd = 12.0f;
        out_profile->output_max = 100.0f;
        out_profile->integral_band = 15.0f;
        out_profile->integral_max = 35.0f;
        out_profile->brake_slope_c_per_s = 0.0f;
        out_profile->hard_ceiling_offset = 5.0f;
    }
}

void pid_reset(pid_ctrl_t *pid, const pid_profile_t *profile, float initial_temp)
{
    if (pid == NULL || profile == NULL) {
        return;
    }
    pid->profile = *profile;
    pid->integral = 0.0f;
    pid->prev_measured = initial_temp;
    pid->has_prev = true;
}

float pid_compute(pid_ctrl_t *pid, float target, float measured, float dt_sec)
{
    if (pid == NULL || dt_sec <= 0.001f) {
        return 0.0f;
    }

    float error = target - measured;

    /* 1. 硬切天花板：超過目標設定上限直接歸零 */
    if (pid->profile.hard_ceiling_offset > 0.0f &&
        measured >= (target + pid->profile.hard_ceiling_offset)) {
        pid->prev_measured = measured;
        return 0.0f;
    }

    /* 2. 計算實際溫度變化率（Derivative on Measurement，避免調整目標時產生微分突波） */
    float slope = 0.0f;
    if (pid->has_prev) {
        slope = (measured - pid->prev_measured) / dt_sec;
    }
    pid->prev_measured = measured;
    pid->has_prev = true;

    /* 3. 優格模式升溫斜率煞車：即將達溫且升溫過快時提前切斷，吸收加熱管餘熱 */
    if (pid->profile.brake_slope_c_per_s > 0.0f &&
        error < 2.5f && slope > pid->profile.brake_slope_c_per_s) {
        return 0.0f;
    }

    /* 4. 積分分離（Conditional Integration）：僅在接近目標時才累積積分 */
    if (fabsf(error) <= pid->profile.integral_band) {
        pid->integral += error * pid->profile.ki * dt_sec;
        if (pid->integral > pid->profile.integral_max) {
            pid->integral = pid->profile.integral_max;
        } else if (pid->integral < 0.0f) {
            pid->integral = 0.0f;
        }
    } else if (error < -pid->profile.integral_band) {
        pid->integral = 0.0f;
    }

    float p_term = pid->profile.kp * error;
    float d_term = -pid->profile.kd * slope;
    float output = p_term + pid->integral + d_term;

    if (output < 0.0f) {
        output = 0.0f;
    } else if (output > pid->profile.output_max) {
        output = pid->profile.output_max;
    }
    return output;
}
