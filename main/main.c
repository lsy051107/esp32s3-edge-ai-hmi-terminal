/**
 ****************************************************************************************************
 * @file        main.c
 * @brief       应用入口：只负责按顺序编排各模块初始化
 * @note        目录结构：
 *                  bsp_init/  板级驱动 + LVGL 系统初始化
 *                  ui_app/    LVGL 界面构建
 *                  task_app/  FreeRTOS 任务与同步原语
 ****************************************************************************************************
 */

#include "bsp_init.h"
#include "lvgl_app_ui.h"
#include "task_app.h"



void app_main(void)
{
    /* 1. 板级驱动初始化：SPI2 / IIC / XL9555 */
    bsp_init();
    
    /* 2. LVGL 系统初始化：lv_init + 显示对接 + 1ms tick 时钟 */
    bsp_lvgl_init();

    /* 3. 构建界面 */
    ui_app_init();

    /* 4. 创建同步原语并启动应用任务 */
    task_app_init();
}