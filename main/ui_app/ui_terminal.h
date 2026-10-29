/**
 ****************************************************************************************************
 * @file        ui_terminal.h
 * @brief       终端页：滚动日志显示 + 命令行区(预留)
 *
 * ------------------------------------------------------------------------------------------------
 * 它是什么
 *      把系统/业务日志打到屏幕上，替代串口打印。分三块：
 *        ① 日志区(可滚动) —— 带颜色的等级标签：INFO 青 / WARN 琥珀 / ERR 红
 *        ② 命令行区(预留) —— 目前是静态的 "> _  READY"，接上命令解析后把内容喂进来即可
 *        ③ ↑/↓ 键在本页 = 滚动日志(而不是移动焦点)
 *
 * 怎么用(业务侧只需要这一个接口)
 *      ui_terminal_printf("WIFI", "ssid=%s rssi=%d", ssid, rssi);     // INFO 级
 *      ui_terminal_log(UI_LOG_WARN, "WIFI", "connect timeout");       // 指定等级
 *      ui_terminal_clear();                                          // 清屏
 *
 * 注意
 *      ① 必须在 LVGL 任务上下文里调用(其它任务里请用 lv_async_call 包一层)；
 *      ② 页面还没显示过也没关系：日志会先缓存，切到终端页时一次性显示出来。
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#ifndef __UI_TERMINAL_H
#define __UI_TERMINAL_H

#include "lvgl/lvgl.h"

/* 日志等级：决定终端里那一行 [TAG] 的颜色 */
typedef enum {
    UI_LOG_INFO = 0,        /* 青 —— 普通信息 */
    UI_LOG_WARN,            /* 琥珀 —— 警告/进行中 */
    UI_LOG_ERR,             /* 红 —— 错误 */
} ui_log_level_t;

/** 注册终端页(由 lvgl_app_ui.c 的 ui_app_init() 调用，业务侧不用管) */
void ui_terminal_page_init(void);

/** 打一行 INFO 日志：tag 是方括号里的分类(如 "WIFI"/"SYS") */
void ui_terminal_printf(const char *tag, const char *fmt, ...);

/** 打一行指定等级的日志 */
void ui_terminal_log(ui_log_level_t level, const char *tag, const char *fmt, ...);

/** 清空终端显示(不影响 LVGL 其它部分) */
void ui_terminal_clear(void);

#endif /* __UI_TERMINAL_H */