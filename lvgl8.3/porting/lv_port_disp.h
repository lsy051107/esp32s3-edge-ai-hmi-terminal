/**
 * @file lv_port_disp.h
 */

/* 1: 启用本文件内容 */
#if 1

#ifndef LV_PORT_DISP_H
#define LV_PORT_DISP_H

#ifdef __cplusplus
extern "C" {
#endif

/*********************
 *      INCLUDES
 *********************/
#if defined(LV_LVGL_H_INCLUDE_SIMPLE)
#include "lvgl.h"
#else
#include "lvgl/lvgl.h"
#endif

/**********************
 * GLOBAL PROTOTYPES
 **********************/
/* 初始化低层显示驱动（LCD + LVGL 双缓冲 + SPI DMA 异步刷新） */
void lv_port_disp_init(void);

/* 允许/禁止把内容刷到屏幕 */
void disp_enable_update(void);
void disp_disable_update(void);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /*LV_PORT_DISP_H*/

#endif /*Disable/Enable content*/