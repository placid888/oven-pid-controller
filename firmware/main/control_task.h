/**
 * @file control_task.h
 * @brief Core 1 高優先權溫控、安全聯鎖、預約定時與看門狗任務
 */

#ifndef CONTROL_TASK_H
#define CONTROL_TASK_H

#include "esp_err.h"

/**
 * @brief 啟動固定於 Core 1（Priority 5）的溫控與安全保護任務
 */
esp_err_t control_task_start(void);

#endif /* CONTROL_TASK_H */
