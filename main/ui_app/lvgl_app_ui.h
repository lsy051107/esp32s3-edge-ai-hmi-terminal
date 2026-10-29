/**
 ****************************************************************************************************
 * @file        lvgl_app_ui.h
 * @brief       界面层对外的入口(应用层只暴露这两个用途)
 *
 *  ui_app_init()            —— 建整个界面并显示首页(app_main 里调用一次)
 *  ui_statusbar_set_wifi()  —— 状态栏右上角的 WiFi 指示(ui_wifi.c 在刷新状态时调用)
 ****************************************************************************************************
 */

#ifndef __LVGL_APP_UI_H
#define __LVGL_APP_UI_H

#include "lvgl/lvgl.h"

/**
 * @brief 构建整个界面框架并显示首页
 * @note  调用时机：lv_init() / 显示对接 / 输入设备都就绪之后，LVGL 任务启动之前。
 *        在 app_main 里就是 bsp_lvgl_init() 之后、task_app_init() 之前。
 */
void ui_app_init(void);

/* ============================== 状态栏(预留扩展) ================================ */
/** 取状态栏容器：想往状态栏加自己的控件(图标/告警灯)可以用它当父对象 */
lv_obj_t *ui_statusbar(void);

/**
 * @brief 设置状态栏右上角的 WiFi 指示
 * @param text  显示文字(建议 "LV_SYMBOL_WIFI XXX" 这种短文本，太长会和右侧时间重叠)
 * @param color 颜色，例如 UI_COL_OK / UI_COL_WARN / UI_COL_ERR
 */
void ui_statusbar_set_wifi(const char *text, lv_color_t color);

#endif /* __LVGL_APP_UI_H */