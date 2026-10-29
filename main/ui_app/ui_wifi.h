/**
 ****************************************************************************************************
 * @file        ui_wifi.h
 * @brief       WiFi 交互页：状态卡 + AP 列表 + 操作按钮（界面已画好，业务接口已预留）
 *
 * ------------------------------------------------------------------------------------------------
 * 业务侧只需要两个方向打交道：
 *
 *  【方向 1】注册"用户点了什么"的回调 —— UI 触发，你的代码去干活
 *      ui_wifi_set_event_cb(on_scan, on_connect, on_disconnect);
 *          on_scan()            用户按了 SCAN
 *          on_connect(ssid)     用户按了 CONN(参数是当前选中的 AP)
 *          on_disconnect()      用户按了 DISC
 *
 *  【方向 2】把结果刷新到界面上 —— 你的代码拿到数据后调这些
 *      ui_wifi_set_state(UI_WIFI_ST_CONNECTED);   // 连接状态(决定颜色/文案)
 *      ui_wifi_set_ssid("MyAP");  ui_wifi_set_ip("192.168.1.100");
 *      ui_wifi_set_mac("AA:BB:...");  ui_wifi_set_rssi(-55);
 *      ui_wifi_ap_clear();  ui_wifi_ap_add("MyAP", -45, true);   // 扫描结果列表
 *
 *  【界面交互约定】
 *      · ↑/↓ —— 在 AP 行和三个按钮之间移动焦点(被选中项有琥珀描边)
 *      · BOOT —— 点击当前焦点项：AP 行 = 选中该 AP(只选中，不立即连接)；按钮 = 触发动作
 *      · ←/→ —— 切换功能页(框架统一处理)
 *
 *  【线程安全(重要)】
 *      LVGL 不是线程安全的，上面这些接口必须在 LVGL 任务里调用。
 *      若在别的任务里拿到结果要刷新，请用 lv_async_call() 包一层：
 *          static void refresh_cb(void *arg) { ui_wifi_set_state(UI_WIFI_ST_CONNECTED); }
 *          lv_async_call(refresh_cb, NULL);
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#ifndef __UI_WIFI_H
#define __UI_WIFI_H

#include <stdbool.h>
#include "lvgl/lvgl.h"

/* ============================== 1. 连接状态 ==================================== */
typedef enum {
    UI_WIFI_ST_DISCONNECTED = 0,    /* 未连接(灰) */
    UI_WIFI_ST_CONNECTING,          /* 连接中(琥珀) */
    UI_WIFI_ST_CONNECTED,           /* 已连接(绿) */
    UI_WIFI_ST_FAILED,              /* 连接失败(红) */
} ui_wifi_state_t;

/* ============================== 2. 事件回调(预留) =============================== */
typedef void (*ui_wifi_scan_cb_t)(void);                        /* 用户按 SCAN */
typedef void (*ui_wifi_connect_cb_t)(const char *ssid);         /* 用户按 CONN(带选中的 SSID) */
typedef void (*ui_wifi_disconnect_cb_t)(void);                  /* 用户按 DISC */

/** 注册页面(由 lvgl_app_ui.c 调用，业务侧不用管) */
void ui_wifi_page_init(void);

/** 注册三个业务回调(传 NULL 表示不关心) */
void ui_wifi_set_event_cb(ui_wifi_scan_cb_t on_scan,
                          ui_wifi_connect_cb_t on_connect,
                          ui_wifi_disconnect_cb_t on_disconnect);

/* ============================== 3. 数据刷新接口(预留) =========================== */
void ui_wifi_set_state(ui_wifi_state_t st);     /* 连接状态 */
void ui_wifi_set_ssid(const char *ssid);        /* 当前/目标 SSID */
void ui_wifi_set_ip(const char *ip);            /* 拿到的 IP */
void ui_wifi_set_mac(const char *mac);          /* 本机 MAC */
void ui_wifi_set_rssi(int dbm);                 /* 信号强度(负值) */

void ui_wifi_ap_clear(void);                                    /* 清空扫描结果 */
void ui_wifi_ap_add(const char *ssid, int dbm, bool secure);    /* 追加一条扫描结果 */

#endif /* __UI_WIFI_H */