/**
 ****************************************************************************************************
 * @file        bsp_init.h
 * @brief       板级 / 系统初始化接口
 ****************************************************************************************************
 */

#ifndef __BSP_INIT_H
#define __BSP_INIT_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 板级驱动初始化：SPI2、IIC、XL9555 等
 */
void bsp_init(void);

/**
 * @brief LVGL 系统初始化：lv_init() + 显示对接 + 1ms tick 时钟
 * @note  须在使用任何 LVGL API 之前调用
 */
void bsp_lvgl_init(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_INIT_H */