/**
 * @file app_state.c
 * @brief 跨核心狀態互斥鎖與指令佇列實作
 */

#include "app_state.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_log.h"

static const char *TAG = "APP_STATE";

static SemaphoreHandle_t s_state_mutex = NULL;
static QueueHandle_t s_cmd_queue = NULL;
static oven_state_t s_state = {0};

esp_err_t app_state_init(void)
{
    s_state_mutex = xSemaphoreCreateMutex();
    if (s_state_mutex == NULL) {
        ESP_LOGE(TAG, "建立狀態互斥鎖失敗");
        return ESP_ERR_NO_MEM;
    }

    s_cmd_queue = xQueueCreate(16, sizeof(oven_cmd_t));
    if (s_cmd_queue == NULL) {
        ESP_LOGE(TAG, "建立指令佇列失敗");
        return ESP_ERR_NO_MEM;
    }

    memset(&s_state, 0, sizeof(s_state));
    s_state.mode = OVEN_MODE_STANDBY;
    s_state.fault = FAULT_NONE;
#ifdef CONFIG_OVEN_SIMULATION_MODE
    s_state.sim_mode = true;
#else
    s_state.sim_mode = false;
#endif
    s_state.top_temp = 26.0f;
    s_state.bot_temp = 26.0f;
    s_state.top_target = 42.0f;
    s_state.bot_target = 42.0f;
    s_state.yogurt_bulb_assist = false; /* 預設關閉：優格模式預設完全由發熱管低溫防過衝 PID 控溫 */

    return ESP_OK;
}

void app_state_get_snapshot(oven_state_t *out_state)
{
    if (out_state == NULL || s_state_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        memcpy(out_state, &s_state, sizeof(oven_state_t));
        xSemaphoreGive(s_state_mutex);
    }
}

void app_state_update(const oven_state_t *new_state)
{
    if (new_state == NULL || s_state_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        memcpy(&s_state, new_state, sizeof(oven_state_t));
        xSemaphoreGive(s_state_mutex);
    }
}

bool app_state_send_cmd(const oven_cmd_t *cmd)
{
    if (cmd == NULL || s_cmd_queue == NULL) {
        return false;
    }
    return (xQueueSend(s_cmd_queue, cmd, pdMS_TO_TICKS(20)) == pdTRUE);
}

bool app_state_recv_cmd(oven_cmd_t *out_cmd)
{
    if (out_cmd == NULL || s_cmd_queue == NULL) {
        return false;
    }
    return (xQueueReceive(s_cmd_queue, out_cmd, 0) == pdTRUE);
}

const char *oven_mode_to_zh(oven_mode_t mode)
{
    switch (mode) {
        case OVEN_MODE_STANDBY: return "待機";
        case OVEN_MODE_YOGURT:  return "優格發酵";
        case OVEN_MODE_BAKE:    return "一般烘焙";
        case OVEN_MODE_FAULT:   return "安全鎖定";
        default:                return "待機";
    }
}

const char *oven_fault_to_zh(oven_fault_t fault)
{
    switch (fault) {
        case FAULT_NONE:             return "正常";
        case FAULT_TC_TOP_OPEN:      return "上火熱電偶斷線異常";
        case FAULT_TC_BOT_OPEN:      return "下火熱電偶斷線異常";
        case FAULT_OVER_TEMP:        return "超溫保護強制斷電";
        case FAULT_SSR_RUNAWAY:      return "SSR異常持續升溫斷電";
        case FAULT_NO_HEAT_RESPONSE: return "加熱無反應感測異常";
        case FAULT_I2C_BUS:          return "I2C擴充異常強制斷電";
        default:                     return "系統安全異常";
    }
}
