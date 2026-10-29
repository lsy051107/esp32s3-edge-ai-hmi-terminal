/**
 ****************************************************************************************************
 * @file        ui_wifi_keyboard.h
 * @brief       密码输入页（用 LVGL 的 lv_keyboard 屏幕键盘 + 板上 5 个按键操作）
 *
 * ------------------------------------------------------------------------------------------------
 * 用法（业务侧只需要这两个函数）：
 *      // ① 打开：告诉它给哪个 AP 输密码、按"确认"后交给谁
 *      ui_wifi_keyboard_open("MyAP", my_on_ok);
 *
 *      // ② 回调里拿 ssid + 明文密码，去连 WiFi
 *      static void my_on_ok(const char *ssid, const char *pwd)
 *      {
 *          wifi_sta_connect(ssid, pwd);        // 你/我实现好的连接函数
 *      }
 *
 * 按键操作（5 键 -> 屏幕键盘）：
 *      ← → ↑ ↓ : 在键盘上移动（lv_keyboard 就是 btnmatrix，自带方向键导航）
 *      BOOT    : 按下当前键（打字）
 *      键盘右下角 ✓ 键  = 确认（LV_EVENT_READY）
 *      键盘左下角 ⌨ 键  = 取消返回（LV_EVENT_CANCEL）
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#ifndef __UI_WIFI_KEYBOARD_H
#define __UI_WIFI_KEYBOARD_H

#include <stdbool.h>

/** 按"确认"时的回调：ssid = 目标 AP，pwd = 输入的密码(明文) */
typedef void (*ui_wifi_keyboard_ok_cb_t)(const char *ssid, const char *pwd);

/** 注册密码页(由 lvgl_app_ui.c 的 ui_app_init() 调用，业务侧不用管) */
void ui_wifi_keyboard_init(void);

/**
 * @brief 打开密码输入页
 * @param ssid  目标 AP 名称(只用于显示，可为 NULL)
 * @param on_ok 按确认时回调(可为 NULL，那就只往终端页打日志)
 */
void ui_wifi_keyboard_open(const char *ssid, ui_wifi_keyboard_ok_cb_t on_ok);

#endif /* __UI_WIFI_KEYBOARD_H */