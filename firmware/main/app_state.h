/**
 * @file app_state.h
 * @brief 跨核心（Core 1 溫控 <-> Core 0 UI/網路）共享系統狀態與指令佇列
 */

#ifndef APP_STATE_H
#define APP_STATE_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define OVEN_HISTORY_LEN    60      /* 每 5 秒紀錄一筆，保留最近 5 分鐘曲線供 UI/App 使用 */

typedef enum {
    OVEN_MODE_STANDBY = 0,          /* 待機（總控繼電器與雙 SSR 全關） */
    OVEN_MODE_YOGURT,               /* 低溫優格發酵（預設 42°C，防過衝） */
    OVEN_MODE_BAKE,                 /* 一般烘焙（60~250°C，雙迴路獨立 PID） */
    OVEN_MODE_FAULT,                /* 安全鎖定（強制切斷 30A 總控繼電器） */
} oven_mode_t;

typedef enum {
    FAULT_NONE = 0,
    FAULT_TC_TOP_OPEN,              /* 上火熱電偶斷線或短路 */
    FAULT_TC_BOT_OPEN,              /* 下火熱電偶斷線或短路 */
    FAULT_OVER_TEMP,                /* 超過安全上限溫度 */
    FAULT_SSR_RUNAWAY,              /* SSR 疑似擊穿（指令關閉仍持續升溫） */
    FAULT_NO_HEAT_RESPONSE,         /* 加熱無反應（熱電偶脫落或加熱管異常） */
    FAULT_I2C_BUS,                  /* PCF8574T I2C 匯流排連續失敗 */
} oven_fault_t;

typedef enum {
    SCHED_IDLE = 0,                 /* 未啟用預約 */
    SCHED_WAITING_START,            /* 等待延遲倒數或指定時間到達 */
    SCHED_RUNNING,                  /* 運轉倒數中 */
} sched_state_t;

typedef struct {
    sched_state_t state;
    oven_mode_t target_mode;        /* 預約到達後要啟動的模式 */
    uint32_t delay_remain_sec;      /* 距離啟動剩餘秒數 */
    uint32_t run_remain_sec;        /* 運轉剩餘秒數（0 表示不限時） */
} oven_schedule_t;

typedef struct {
    oven_mode_t mode;
    oven_fault_t fault;
    bool sim_mode;

    /* 實測與目標溫度（°C） */
    float top_temp;
    float bot_temp;
    float top_target;
    float bot_target;

    /* PID 輸出百分比（0~100%）與即時 SSR 導通狀態 */
    float top_output_pct;
    float bot_output_pct;
    bool top_ssr_on;
    bool bot_ssr_on;

    /* 輔助與安全繼電器狀態 */
    bool relay_main_on;             /* 30A 總控安全繼電器 */
    bool relay_light_on;            /* 烤箱照明燈 */
    bool relay_fan_on;              /* 循環風扇 */
    bool yogurt_bulb_assist;        /* 優格模式：傳統燈泡輔助保溫開關 */

    /* 預約定時狀態 */
    oven_schedule_t sched;

    /* 目前執行中的食譜名稱與縮圖版本號（手機傳圖時遞增以通知 UI 重繪） */
    char recipe_name[32];
    uint32_t recipe_img_ver;

    /* 歷史溫度曲線環形緩衝 */
    float history_top[OVEN_HISTORY_LEN];
    float history_bot[OVEN_HISTORY_LEN];
    uint16_t history_count;
    uint16_t history_head;
} oven_state_t;

typedef enum {
    CMD_SET_MODE = 1,
    CMD_SET_TOP_TARGET,
    CMD_SET_BOT_TARGET,
    CMD_TOGGLE_LIGHT,
    CMD_TOGGLE_FAN,
    CMD_TOGGLE_BULB_ASSIST,
    CMD_SET_SCHEDULE,
    CMD_CANCEL_SCHEDULE,
    CMD_CLEAR_FAULT,
    CMD_SIM_INJECT_FAULT,           /* 模擬模式專用：注入測試故障驗證保護邏輯 */
    CMD_APPLY_RECIPE,               /* 一鍵套用食譜（模式、上下火、時間、風扇、名稱） */
    CMD_RECIPE_IMG_UPDATED,         /* 通知 UI 已有新版 80x80 食譜圖片存入 SPIFFS */
} oven_cmd_type_t;

typedef struct {
    oven_cmd_type_t type;
    oven_mode_t mode_val;
    oven_fault_t fault_val;
    float float_val;
    float float_val2;               /* 食譜套用時代表下火目標溫度 */
    bool bool_val;                  /* 食譜套用時代表循環風扇開關 */
    uint32_t delay_sec;
    uint32_t run_sec;
    char text[32];                  /* 食譜名稱 */
} oven_cmd_t;

/**
 * @brief 初始化跨核心狀態互斥鎖與指令佇列
 */
esp_err_t app_state_init(void);

/**
 * @brief 讀取一份完整的系統狀態快照（供 Core 0 UI 與網路安全讀取）
 */
void app_state_get_snapshot(oven_state_t *out_state);

/**
 * @brief 由 Core 1 溫控核心更新系統狀態快照
 */
void app_state_update(const oven_state_t *new_state);

/**
 * @brief 由 Core 0 UI 或網路非阻塞送出控制指令給 Core 1
 */
bool app_state_send_cmd(const oven_cmd_t *cmd);

/**
 * @brief 由 Core 1 溫控核心非阻塞接收下一筆控制指令
 */
bool app_state_recv_cmd(oven_cmd_t *out_cmd);

/**
 * @brief 取得模式對應繁體中文名稱
 */
const char *oven_mode_to_zh(oven_mode_t mode);

/**
 * @brief 取得故障碼對應繁體中文說明
 */
const char *oven_fault_to_zh(oven_fault_t fault);

#endif /* APP_STATE_H */
