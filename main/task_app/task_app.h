/**
 ****************************************************************************************************
 * @file        task_app.h
 * @brief       应用任务与同步原语接口
 ****************************************************************************************************
 */

#ifndef __TASK_APP_H
#define __TASK_APP_H

#ifdef __cplusplus
extern "C" {
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
/**
 * @brief 创建应用所需的同步原语与 FreeRTOS 任务
 * @note  须在板级 / LVGL 初始化完成之后调用
 */
void task_app_init(void);
TaskHandle_t wifi_task_handle_get(void);
#ifdef __cplusplus
}
#endif

#endif /* __TASK_APP_H */