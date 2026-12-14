/**
 * @file control_task.c
 * @brief Core 1 雙迴路獨立 PID、時間比例輸出（TPO）、優格燈泡保溫、安全保護與預約定時實作
 */

#include "control_task.h"
#include "app_state.h"
#include "pid_controller.h"
#include "oven_hal.h"
#include "audio_sfx.h"

#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

static const char *TAG = "CTRL_CORE1";

#define CTRL_TICK_MS            200     /* 200ms 固定控制週期 */
#define CTRL_DT_SEC             0.2f
#define HARD_MAX_TEMP_C         260.0f  /* 絕對硬上限溫度 */
#define YOGURT_ABS_CEILING_C    48.0f   /* 優格模式絕對安全上限 */
#define FAULT_DEBOUNCE_COUNT    3       /* 連續 3 次感測異常（0.6s）才觸發鎖定 */

static oven_state_t s_local = {0};
static pid_ctrl_t s_pid_top = {0};
static pid_ctrl_t s_pid_bot = {0};
static bool s_manual_light = false;
static bool s_manual_fan = false;

static void enter_fault_lockout(oven_fault_t fault)
{
    if (s_local.mode != OVEN_MODE_FAULT) {
        ESP_LOGE(TAG, "觸發安全鎖定！故障碼=%d (%s)", (int)fault, oven_fault_to_zh(fault));
        audio_sfx_play(SFX_ALARM);
    }
    s_local.mode = OVEN_MODE_FAULT;
    s_local.fault = fault;
    s_local.top_output_pct = 0.0f;
    s_local.bot_output_pct = 0.0f;
    s_local.top_ssr_on = false;
    s_local.bot_ssr_on = false;
    s_local.relay_main_on = false;
    s_local.sched.state = SCHED_IDLE;

    oven_outputs_t safe_off = {
        .ssr_top = false,
        .ssr_bot = false,
        .relay_main = false,
        .relay_light = s_manual_light,
        .relay_fan = false,
    };
    oven_hal_write_outputs(&safe_off);
}

static void apply_mode_switch(oven_mode_t new_mode)
{
    if (s_local.mode == OVEN_MODE_FAULT && new_mode != OVEN_MODE_STANDBY) {
        return; /* 故障鎖定狀態下必須先人工清除故障 */
    }

    s_local.mode = new_mode;
    pid_profile_t prof;

    if (new_mode == OVEN_MODE_YOGURT) {
        /* 切換到優格模式時，自動將過高目標拉回合理範圍 (35~46°C) */
        if (s_local.top_target < 35.0f || s_local.top_target > 46.0f) s_local.top_target = 42.0f;
        if (s_local.bot_target < 35.0f || s_local.bot_target > 46.0f) s_local.bot_target = 42.0f;
        pid_get_default_profile(true, &prof);
        pid_reset(&s_pid_top, &prof, s_local.top_temp);
        pid_reset(&s_pid_bot, &prof, s_local.bot_temp);
        ESP_LOGI(TAG, "啟動優格發酵模式（目標 %.1f / %.1f C）", s_local.top_target, s_local.bot_target);
    } else if (new_mode == OVEN_MODE_BAKE) {
        if (s_local.top_target < 60.0f) s_local.top_target = 180.0f;
        if (s_local.bot_target < 60.0f) s_local.bot_target = 180.0f;
        pid_get_default_profile(false, &prof);
        pid_reset(&s_pid_top, &prof, s_local.top_temp);
        pid_reset(&s_pid_bot, &prof, s_local.bot_temp);
        ESP_LOGI(TAG, "啟動一般烘焙模式（目標 %.1f / %.1f C）", s_local.top_target, s_local.bot_target);
    } else {
        s_local.top_output_pct = 0.0f;
        s_local.bot_output_pct = 0.0f;
        s_local.top_ssr_on = false;
        s_local.bot_ssr_on = false;
        s_local.relay_main_on = false;
        s_local.recipe_name[0] = '\0';
        ESP_LOGI(TAG, "切換至待機模式（總控與 SSR 全關）");
    }
}

static void process_commands(void)
{
    oven_cmd_t cmd;
    while (app_state_recv_cmd(&cmd)) {
        switch (cmd.type) {
            case CMD_SET_MODE:
                apply_mode_switch(cmd.mode_val);
                break;
            case CMD_SET_TOP_TARGET: {
                float lo = (s_local.mode == OVEN_MODE_YOGURT) ? 35.0f : 35.0f;
                float hi = (s_local.mode == OVEN_MODE_YOGURT) ? 46.0f : 250.0f;
                float v = cmd.float_val;
                if (v < lo) v = lo;
                if (v > hi) v = hi;
                s_local.top_target = v;
                break;
            }
            case CMD_SET_BOT_TARGET: {
                float lo = (s_local.mode == OVEN_MODE_YOGURT) ? 35.0f : 35.0f;
                float hi = (s_local.mode == OVEN_MODE_YOGURT) ? 46.0f : 250.0f;
                float v = cmd.float_val;
                if (v < lo) v = lo;
                if (v > hi) v = hi;
                s_local.bot_target = v;
                break;
            }
            case CMD_TOGGLE_LIGHT:
                s_manual_light = !s_manual_light;
                break;
            case CMD_TOGGLE_FAN:
                s_manual_fan = !s_manual_fan;
                break;
            case CMD_TOGGLE_BULB_ASSIST:
                s_local.yogurt_bulb_assist = !s_local.yogurt_bulb_assist;
                break;
            case CMD_SET_SCHEDULE:
                s_local.sched.target_mode = (cmd.mode_val == OVEN_MODE_BAKE) ? OVEN_MODE_BAKE : OVEN_MODE_YOGURT;
                s_local.sched.delay_remain_sec = cmd.delay_sec;
                s_local.sched.run_remain_sec = cmd.run_sec;
                if (cmd.delay_sec > 0) {
                    s_local.sched.state = SCHED_WAITING_START;
                    apply_mode_switch(OVEN_MODE_STANDBY);
                } else {
                    s_local.sched.state = SCHED_RUNNING;
                    apply_mode_switch(s_local.sched.target_mode);
                }
                break;
            case CMD_CANCEL_SCHEDULE:
                s_local.sched.state = SCHED_IDLE;
                s_local.sched.delay_remain_sec = 0;
                s_local.sched.run_remain_sec = 0;
                break;
            case CMD_CLEAR_FAULT:
                oven_hal_sim_inject_fault(FAULT_NONE);
                s_local.fault = FAULT_NONE;
                s_local.mode = OVEN_MODE_STANDBY;
                ESP_LOGI(TAG, "使用者已手動清除安全鎖定");
                break;
            case CMD_SIM_INJECT_FAULT:
                oven_hal_sim_inject_fault(cmd.fault_val);
                break;
            case CMD_APPLY_RECIPE: {
                if (s_local.mode == OVEN_MODE_FAULT) break;
                s_local.top_target = cmd.float_val;
                s_local.bot_target = cmd.float_val2;
                s_manual_fan = cmd.bool_val;
                snprintf(s_local.recipe_name, sizeof(s_local.recipe_name), "%s", cmd.text);
                s_local.sched.target_mode = (cmd.mode_val == OVEN_MODE_YOGURT) ? OVEN_MODE_YOGURT : OVEN_MODE_BAKE;
                s_local.sched.delay_remain_sec = 0;
                s_local.sched.run_remain_sec = cmd.run_sec;
                s_local.sched.state = (cmd.run_sec > 0) ? SCHED_RUNNING : SCHED_IDLE;
                apply_mode_switch(s_local.sched.target_mode);
                /* apply_mode_switch 會保留有效目標，再次確保上下火為食譜設定值 */
                s_local.top_target = cmd.float_val;
                s_local.bot_target = cmd.float_val2;
                audio_sfx_play(SFX_CONFIRM);
                ESP_LOGI(TAG, "套用食譜 [%s]: 上%.0fC 下%.0fC %lus 風扇=%d",
                         s_local.recipe_name, s_local.top_target, s_local.bot_target,
                         (unsigned long)cmd.run_sec, (int)s_manual_fan);
                break;
            }
            case CMD_RECIPE_IMG_UPDATED:
                s_local.recipe_img_ver++;
                break;
            default:
                break;
        }
    }
}

static void control_loop_task(void *arg)
{
    (void)arg;
    esp_task_wdt_add(NULL);

    app_state_get_snapshot(&s_local);

    int tc_top_err_cnt = 0;
    int tc_bot_err_cnt = 0;
    int i2c_err_cnt = 0;
    uint32_t tick_counter = 0;
    int64_t tpo_window_start_ms = esp_timer_get_time() / 1000LL;

    TickType_t last_wake = xTaskGetTickCount();

    while (1) {
        esp_task_wdt_reset();
        tick_counter++;

        /* 1. 消化來自 UI 與網路的控制指令 */
        process_commands();

        /* 2. 推進模擬器一步（實機模式為空操作） */
        oven_hal_sim_step(CTRL_DT_SEC);

        /* 3. 讀取雙迴路 MAX31855 溫度與故障濾波 */
        tc_reading_t r_top = {0}, r_bot = {0};
        oven_hal_read_tc(true, &r_top);
        oven_hal_read_tc(false, &r_bot);

        bool top_bad = r_top.fault || isnan(r_top.temp_c) || r_top.temp_c < -10.0f || r_top.temp_c > 320.0f;
        bool bot_bad = r_bot.fault || isnan(r_bot.temp_c) || r_bot.temp_c < -10.0f || r_bot.temp_c > 320.0f;

        if (top_bad) {
            if (++tc_top_err_cnt >= FAULT_DEBOUNCE_COUNT) {
                enter_fault_lockout(FAULT_TC_TOP_OPEN);
            }
        } else {
            tc_top_err_cnt = 0;
            s_local.top_temp = r_top.temp_c;
        }

        if (bot_bad) {
            if (++tc_bot_err_cnt >= FAULT_DEBOUNCE_COUNT) {
                enter_fault_lockout(FAULT_TC_BOT_OPEN);
            }
        } else {
            tc_bot_err_cnt = 0;
            s_local.bot_temp = r_bot.temp_c;
        }

        /* 4. 絕對超溫安全檢查 */
        if (s_local.mode != OVEN_MODE_FAULT) {
            if (s_local.top_temp >= HARD_MAX_TEMP_C || s_local.bot_temp >= HARD_MAX_TEMP_C) {
                enter_fault_lockout(FAULT_OVER_TEMP);
            }
        }

        /* 5. 每 1 秒更新一次預約定時倒數（5 ticks * 200ms = 1s） */
        if ((tick_counter % 5) == 0 && s_local.mode != OVEN_MODE_FAULT) {
            if (s_local.sched.state == SCHED_WAITING_START) {
                if (s_local.sched.delay_remain_sec > 0) {
                    s_local.sched.delay_remain_sec--;
                }
                if (s_local.sched.delay_remain_sec == 0) {
                    s_local.sched.state = SCHED_RUNNING;
                    apply_mode_switch(s_local.sched.target_mode);
                    audio_sfx_play(SFX_CONFIRM);
                }
            } else if (s_local.sched.state == SCHED_RUNNING && s_local.sched.run_remain_sec > 0) {
                s_local.sched.run_remain_sec--;
                if (s_local.sched.run_remain_sec == 0) {
                    s_local.sched.state = SCHED_IDLE;
                    apply_mode_switch(OVEN_MODE_STANDBY);
                    audio_sfx_play(SFX_DONE);
                    ESP_LOGI(TAG, "預約運轉時間結束，已自動關閉烤箱並切斷總控繼電器");
                }
            }
        }

        /* 6. 雙迴路獨立 PID 運算與時間比例控制（TPO） */
        oven_outputs_t out = {
            .ssr_top = false,
            .ssr_bot = false,
            .relay_main = false,
            .relay_light = s_manual_light,
            .relay_fan = s_manual_fan,
        };

        if (s_local.mode == OVEN_MODE_YOGURT || s_local.mode == OVEN_MODE_BAKE) {
            bool is_yogurt = (s_local.mode == OVEN_MODE_YOGURT);
            int64_t tpo_period_ms = is_yogurt ? 15000LL : 2000LL;
            out.relay_main = true;

            /* 優格模式強制開啟循環風扇均溫 */
            if (is_yogurt) {
                out.relay_fan = true;
            }

            /* 優格模式超過 48°C 絕對天花板強制關火 */
            if (is_yogurt && (s_local.top_temp >= YOGURT_ABS_CEILING_C || s_local.bot_temp >= YOGURT_ABS_CEILING_C)) {
                s_local.top_output_pct = 0.0f;
                s_local.bot_output_pct = 0.0f;
            } else if (is_yogurt && s_local.yogurt_bulb_assist &&
                       s_local.bot_temp >= (s_local.bot_target - 2.0f)) {
                /* 優格燈泡輔助保溫區間：關閉大功率加熱管，改以 25W 燈泡微幅保溫，幾乎零過衝 */
                s_local.top_output_pct = 0.0f;
                s_local.bot_output_pct = 0.0f;
                if (s_local.bot_temp < s_local.bot_target + 0.3f) {
                    out.relay_light = true;
                }
            } else {
                /* 優格低溫升溫階段僅使用下火點放，避免雙管同時發熱造成過衝 */
                s_local.top_output_pct = is_yogurt ? 0.0f
                    : pid_compute(&s_pid_top, s_local.top_target, s_local.top_temp, CTRL_DT_SEC);
                s_local.bot_output_pct = pid_compute(&s_pid_bot, s_local.bot_target, s_local.bot_temp, CTRL_DT_SEC);
            }

            /* TPO 時間比例視窗換算 */
            int64_t now_ms = esp_timer_get_time() / 1000LL;
            int64_t elapsed_ms = now_ms - tpo_window_start_ms;
            if (elapsed_ms >= tpo_period_ms) {
                tpo_window_start_ms = now_ms;
                elapsed_ms = 0;
            }

            int64_t top_on_ms = (int64_t)((s_local.top_output_pct / 100.0f) * (float)tpo_period_ms);
            int64_t bot_on_ms = (int64_t)((s_local.bot_output_pct / 100.0f) * (float)tpo_period_ms);
            out.ssr_top = (top_on_ms >= 100 && elapsed_ms < top_on_ms);
            out.ssr_bot = (bot_on_ms >= 100 && elapsed_ms < bot_on_ms);
        }

        /* 7. 寫入實體或模擬輸出，檢查 I2C 寫入異常 */
        if (oven_hal_write_outputs(&out) != ESP_OK) {
            if (++i2c_err_cnt >= 3) {
                enter_fault_lockout(FAULT_I2C_BUS);
            }
        } else {
            i2c_err_cnt = 0;
        }

        s_local.top_ssr_on = out.ssr_top;
        s_local.bot_ssr_on = out.ssr_bot;
        s_local.relay_main_on = out.relay_main;
        s_local.relay_light_on = out.relay_light;
        s_local.relay_fan_on = out.relay_fan;

        /* 8. 每 5 秒紀錄一筆歷史溫度曲線（25 ticks * 200ms = 5s） */
        if ((tick_counter % 25) == 0) {
            s_local.history_top[s_local.history_head] = s_local.top_temp;
            s_local.history_bot[s_local.history_head] = s_local.bot_temp;
            s_local.history_head = (uint16_t)((s_local.history_head + 1) % OVEN_HISTORY_LEN);
            if (s_local.history_count < OVEN_HISTORY_LEN) {
                s_local.history_count++;
            }
        }

        /* 9. 推送最新狀態快照給 Core 0 UI 與網路服務 */
        app_state_update(&s_local);

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(CTRL_TICK_MS));
    }
}

esp_err_t control_task_start(void)
{
    esp_err_t ret = oven_hal_init();
    if (ret != ESP_OK) {
        return ret;
    }

    /* 固定於 Core 1、高優先權 5，確保溫控精度完全不受 Core 0 UI 或 Wi-Fi 干擾 */
    BaseType_t ok = xTaskCreatePinnedToCore(control_loop_task, "oven_ctrl", 4096, NULL, 5, NULL, 1);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "無法啟動 Core 1 溫控任務");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Core 1 高優先權溫控與安全任務已啟動");
    return ESP_OK;
}
