/**
 ****************************************************************************************************
 * @file        ui_wifi.c
 * @brief       WiFi 交互页实现（状态卡 + AP 列表 + 操作按钮）
 *
 * ------------------------------------------------------------------------------------------------
 * 【页面布局】页面区 320x168
 *
 *   y=4    ┌──────────────────────────────────────────┐
 *          │ NET  DISCONNECTED            [wifi]-45dBm│  状态卡 312x62
 *          │ SSID ALIENTEK_AP                         │  上半：NET/SSID/IP + 右侧 信号/MAC
 *          │ IP   192.168.1.123   MAC 14:2B:2F:xx:xx  │
 *   y=70   ├──────────────────────────────────────────┤
 *          │ ALIENTEK_AP               [save]-45dBm   │  AP 列表 312x62 (可上下滚动)
 *          │ FACTORY_2G                [save]-63dBm   │  每行 = 一个可聚焦按钮
 *   y=136  ├──────────────────────────────────────────┤
 *          │ [SCAN]        [CONN]        [DISC]       │  三个操作按钮
 *   y=164  └──────────────────────────────────────────┘
 *
 * 【数据流】业务 ←→ 界面
 *      业务(esp_wifi)                                  界面
 *      ────────────                                    ────────────
 *      ui_wifi_set_event_cb(scan_cb, connect_cb, disc_cb)   ← 用户点按钮时被调用
 *      ui_wifi_set_state()/set_ssid()/set_ip()/set_rssi()   ← 拿到结果后刷新状态卡
 *      ui_wifi_ap_clear()+ui_wifi_ap_add()                  ← 刷新 AP 列表
 *
 * 【"页面销毁重建"模型下的写法】
 *      框架每次切页都会删掉本页所有控件并重新 create()，因此：
 *        · 所有控件指针都是 static，create() 里重新赋值；
 *        · on_hide() 里必须全部置 NULL；
 *        · 每个刷新函数都要先判指针是否为 NULL(页面未显示时直接返回)。
 *      而 AP 列表数据(s_ap[])放在静态数组里，切页不会丢。
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#include "ui_wifi.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_terminal.h"        /* 把交互过程打到终端页，方便调试 */
#include "lvgl_app_ui.h"        /* ui_statusbar_set_wifi()：同步状态栏指示 */
#include "wifi_scan.h"
#include "ui_wifi_keyboard.h"     /* 加密 AP：跳到密码输入页 */
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

#include "esp_mac.h"            /* esp_read_mac()：上电读一次本机 MAC */

#define TAG "WIFI"

/* ============================== 1. 布局常量 ==================================== */
#define WIFI_INFO_X     4                               /* 状态卡左上角 */
#define WIFI_INFO_Y     4
#define WIFI_INFO_W     (UI_PAGE_W - 8)                 /* 312 */
#define WIFI_INFO_H     62

#define WIFI_LIST_X     4                               /* AP 列表位置/大小 */
#define WIFI_LIST_Y     70
#define WIFI_LIST_W     (UI_PAGE_W - 8)
#define WIFI_LIST_H     62

#define WIFI_BTN_Y      136                             /* 三个按钮的 y */
#define WIFI_BTN_W      100                             /* 单个按钮宽 */
#define WIFI_BTN_H      28
#define WIFI_BTN_GAP    6                               /* 按钮间距 */

#define WIFI_ROW_H      20                              /* AP 每行高度 */
#define WIFI_ROW_STEP   (WIFI_ROW_H + 1)                /* 行间距(多 1px 分隔) */

#define WIFI_MAX_AP     6                               /* 列表最多显示几条 */

/* ============================== 2. 数据模型 ==================================== */

/** 一条扫描结果 */
typedef struct {
    char ssid[33];          /* 32 字节 + '\0' */
    int  dbm;               /* 信号强度，负数，如 -45 */
    bool secure;            /* 是否加密(决定显示 锁/无锁 图标) */
} wifi_ap_t;

/* ---- 业务数据(不随页面销毁而丢) ---- */
static wifi_ap_t s_ap[WIFI_MAX_AP];
static uint32_t  s_ap_cnt;

static ui_wifi_state_t s_state = UI_WIFI_ST_DISCONNECTED;
static char s_ssid[33] = "--";
static char s_ip[20]   = "--";
static char s_mac[20]  = "--";
static int  s_rssi     = 0;

/* ---- 当前选中的 AP ---- */
static int32_t s_sel = -1;                  /* -1 = 没选 */
static char    s_sel_ssid[33];              /* 选中项的 SSID(CONN 按钮要用) */

/* ---- 业务回调(由 ui_wifi_set_event_cb 注册) ---- */
static ui_wifi_scan_cb_t       s_cb_scan;
static ui_wifi_connect_cb_t    s_cb_connect;
static ui_wifi_disconnect_cb_t s_cb_disconnect;

/* ---- 控件指针(页面未显示时为 NULL) ---- */
static lv_obj_t *s_info;                                    /* 状态卡容器 */
static lv_obj_t *s_lb_state;                                /* 状态文字 */
static lv_obj_t *s_lb_ssid;
static lv_obj_t *s_lb_ip;
static lv_obj_t *s_lb_mac;
static lv_obj_t *s_lb_rssi;
static lv_obj_t *s_list;                                    /* AP 列表容器 */
static lv_obj_t *s_row[WIFI_MAX_AP];                        /* 每行的按钮 */

/* ============================================================================
 *  [3] 文本映射：状态/信号 → 文字与颜色
 * ========================================================================== */

/** 连接状态 → 显示文字 */
static const char *state_text(ui_wifi_state_t st)
{
    switch (st) {
        case UI_WIFI_ST_CONNECTING: return "CONNECTING";
        case UI_WIFI_ST_CONNECTED:  return "CONNECTED";
        case UI_WIFI_ST_FAILED:     return "FAILED";
        default:                    return "DISCONNECTED";
    }
}

/** 连接状态 → 颜色(绿/琥珀/红/灰) */
static lv_color_t state_color(ui_wifi_state_t st)
{
    switch (st) {
        case UI_WIFI_ST_CONNECTED:  return UI_COL_OK;
        case UI_WIFI_ST_CONNECTING: return UI_COL_WARN;
        case UI_WIFI_ST_FAILED:     return UI_COL_ERR;
        default:                    return UI_COL_DIM;
    }
}

/** 信号强度 → 档位文字 */
static const char *dbm_text(int dbm)
{
    if (dbm >= -55) return "GOOD";
    if (dbm >= -70) return "FAIR";
    return "WEAK";
}

/* ============================================================================
 *  [4] 刷新：状态卡 / 状态栏
 * ========================================================================== */

/**
 * @brief 把 s_state/s_ssid/s_ip/s_mac/s_rssi 刷到状态卡的 5 个 label 上
 * @note  ★页面未显示时 s_lb_state == NULL，直接返回★(销毁重建模型的固定写法)
 */
static void wifi_info_refresh(void)
{
    if (s_lb_state == NULL) {
        return;
    }

    /* 第一行：连接状态(带颜色) */
    lv_label_set_text(s_lb_state, state_text(s_state));
    lv_obj_set_style_text_color(s_lb_state, state_color(s_state), 0);

    /* 第二/三行：SSID / IP / MAC */
    lv_label_set_text(s_lb_ssid, s_ssid[0] ? s_ssid : "--");
    lv_label_set_text(s_lb_ip,   s_ip[0]   ? s_ip   : "--");
    lv_label_set_text(s_lb_mac,  s_mac[0]  ? s_mac  : "--");

    /* 第一行右侧：信号图标 + dBm + 档位 */
    char buf[32];
    snprintf(buf, sizeof(buf), "%s %d dBm %s", LV_SYMBOL_WIFI, s_rssi, dbm_text(s_rssi));
    lv_label_set_text(s_lb_rssi, buf);

    /* 同步到顶部状态栏(短文本，避免和时间重叠) */
    const char *code;
    lv_color_t  col;
    switch (s_state) {
        case UI_WIFI_ST_CONNECTED:  code = "LINK"; col = UI_COL_OK;   break;
        case UI_WIFI_ST_CONNECTING: code = "SYNC"; col = UI_COL_WARN; break;
        case UI_WIFI_ST_FAILED:     code = "ERR";  col = UI_COL_ERR;  break;
        default:                    code = "OFF";  col = UI_COL_DIM;  break;
    }
    char sb[24];
    snprintf(sb, sizeof(sb), LV_SYMBOL_WIFI " %s", code);
    ui_statusbar_set_wifi(sb, col);
}

/* ============================================================================
 *  [5] AP 列表：高亮选中项 / 建一行 / 整体重建
 * ========================================================================== */

/**
 * @brief 高亮第 sel 行(琥珀文字 + USER_1 底色)，其余行恢复普通样式
 * @param sel 行下标；-1 = 全部取消高亮
 */
static void wifi_mark_selected(int32_t sel)
{
    for (uint32_t i = 0; i < WIFI_MAX_AP; i++) {
        lv_obj_t *row = s_row[i];
        if (row == NULL) {
            continue;
        }

        lv_obj_t *lb_ssid = lv_obj_get_child(row, 0);       /* 行里第 0 个子对象 = SSID 文字 */
        bool      on      = ((int32_t)i == sel);

        if (on) lv_obj_add_state(row, LV_STATE_USER_1);
        else    lv_obj_clear_state(row, LV_STATE_USER_1);

        if (lb_ssid) {
            lv_obj_set_style_text_color(lb_ssid, on ? UI_COL_ACCENT : UI_COL_TEXT, 0);
        }
    }
}

/**
 * @brief AP 行被"点击/BOOT 确定"：记录下来 + 高亮 + 往终端打一行日志
 * @note  这里【只选中，不连接】—— 真正连接由 CONN 按钮触发，交互更清楚
 */
static void wifi_ap_click_cb(lv_event_t *e)
{
    uint32_t idx = (uint32_t)(uintptr_t)lv_event_get_user_data(e);   /* 行下标 */
    if (idx >= s_ap_cnt) {
        return;
    }

    s_sel = (int32_t)idx;
    snprintf(s_sel_ssid, sizeof(s_sel_ssid), "%s", s_ap[idx].ssid);
    wifi_mark_selected(s_sel);

    ui_terminal_printf(TAG, "selected: %s (%d dBm, %s)",
                       s_ap[idx].ssid, s_ap[idx].dbm,
                       s_ap[idx].secure ? "WPA" : "OPEN");
}

/**
 * @brief 建一行 AP：左边 SSID，右边"锁图标 + dBm"
 * @param i 数据下标(= 行下标)
 * @return 行按钮对象
 */
static lv_obj_t *wifi_make_row(uint32_t i)
{
    /* 行本身就是一个"空按钮"，这样它天然有 默认/按下/焦点 三种样式 */
    lv_obj_t *row = ui_btn_raw(s_list);
    lv_obj_add_style(row, ui_style_tab_active(), LV_STATE_USER_1);  /* "选中"样式 */
    lv_obj_set_size(row, WIFI_LIST_W - 12, WIFI_ROW_H);
    lv_obj_set_pos(row, 0, (lv_coord_t)(i * WIFI_ROW_STEP));
    lv_obj_set_style_pad_hor(row, 4, 0);

    /* 左：SSID */
    lv_obj_t *lb_ssid = lv_label_create(row);
    lv_obj_remove_style_all(lb_ssid);
    lv_obj_set_style_text_font(lb_ssid, LV_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(lb_ssid, UI_COL_TEXT, 0);
    lv_label_set_text(lb_ssid, s_ap[i].ssid);
    lv_obj_align(lb_ssid, LV_ALIGN_LEFT_MID, 0, 0);

    /* 右：加密图标 + 信号强度 */
    lv_obj_t *lb_info = lv_label_create(row);
    lv_obj_remove_style_all(lb_info);
    lv_obj_set_style_text_font(lb_info, LV_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(lb_info, UI_COL_DIM, 0);
    lv_label_set_text_fmt(lb_info, "%s %d dBm%s",
                          s_ap[i].secure ? LV_SYMBOL_SAVE : LV_SYMBOL_WIFI,
                          s_ap[i].dbm,
                          s_ap[i].secure ? "" : " ");
    lv_obj_align(lb_info, LV_ALIGN_RIGHT_MID, 0, 0);

    ui_focus_add(row);                          /* 能被 ↑/↓ 选中、BOOT 点击 */
    lv_obj_add_event_cb(row, wifi_ap_click_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);

    return row;
}

/**
 * @brief 按 s_ap[] 重建整个列表(数据变化或页面重新创建时调用)
 * @note  没数据时显示一行提示，引导用户按 SCAN
 */
static void wifi_ap_rows_build(void)
{
    if (s_list == NULL) {
        return;                                 /* 页面未显示：数据留着，等 on_show 再建 */
    }

    lv_obj_clean(s_list);                       /* 清掉旧行 */
    for (uint32_t i = 0; i < WIFI_MAX_AP; i++) {
        s_row[i] = NULL;
    }

    if (s_ap_cnt == 0) {
        lv_obj_t *empty = ui_label(s_list, "no AP, press SCAN", UI_COL_DIM);
        lv_obj_align(empty, LV_ALIGN_CENTER, 0, 0);
        s_sel = -1;
        return;
    }

    for (uint32_t i = 0; i < s_ap_cnt; i++) {
        s_row[i] = wifi_make_row(i);
    }

    /* 重建后保持原来的选中项 */
    if (s_sel >= 0 && s_sel < (int32_t)s_ap_cnt) {
        wifi_mark_selected(s_sel);
    }
}

/* ============================================================================
 *  [6] 对外接口：数据刷新(业务侧调用)
 * ========================================================================== */

void ui_wifi_set_event_cb(ui_wifi_scan_cb_t on_scan,
                          ui_wifi_connect_cb_t on_connect,
                          ui_wifi_disconnect_cb_t on_disconnect)
{
    s_cb_scan       = on_scan;
    s_cb_connect    = on_connect;
    s_cb_disconnect = on_disconnect;
}

void ui_wifi_set_state(ui_wifi_state_t st)
{
    s_state = st;
    wifi_info_refresh();
}

void ui_wifi_set_ssid(const char *ssid)
{
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid ? ssid : "--");
    wifi_info_refresh();
}

void ui_wifi_set_ip(const char *ip)
{
    snprintf(s_ip, sizeof(s_ip), "%s", ip ? ip : "--");
    wifi_info_refresh();
}

void ui_wifi_set_mac(const char *mac)
{
    snprintf(s_mac, sizeof(s_mac), "%s", mac ? mac : "--");
    wifi_info_refresh();
}

void ui_wifi_set_rssi(int dbm)
{
    s_rssi = dbm;
    wifi_info_refresh();
}

void ui_wifi_ap_clear(void)
{
    s_ap_cnt = 0;
    s_sel = -1;
    s_sel_ssid[0] = '\0';

    wifi_ap_rows_build();
    wifi_mark_selected(-1);
}

void ui_wifi_ap_add(const char *ssid, int dbm, bool secure)
{
    if (ssid == NULL || s_ap_cnt >= WIFI_MAX_AP) {
        return;                                 /* 满了就丢，避免越界；想显示更多改 WIFI_MAX_AP */
    }

    snprintf(s_ap[s_ap_cnt].ssid, sizeof(s_ap[s_ap_cnt].ssid), "%s", ssid);
    s_ap[s_ap_cnt].dbm    = dbm;
    s_ap[s_ap_cnt].secure = secure;
    s_ap_cnt++;

    wifi_ap_rows_build();
}

/* ============================================================================
 *  [7] 三个操作按钮的回调：打日志 → 调业务回调 → 刷新界面
 * ========================================================================== */

/** SCAN：请求扫描(结果由业务侧用 ui_wifi_ap_add() 灌进来) */
static void wifi_btn_scan_cb(lv_event_t *e)
{
    (void)e;
    ui_terminal_printf(TAG, "scan requested");
    if (s_cb_scan) {
        s_cb_scan();
    }
}

/** CONN：连接当前选中的 AP */
static void wifi_btn_conn_cb(lv_event_t *e)
{
    (void)e;

    if (s_sel_ssid[0] == '\0') {                /* 没选 AP 就先提示 */
        ui_terminal_log(UI_LOG_WARN, TAG, "no AP selected");
        return;
    }

    ui_terminal_printf(TAG, "connecting to %s ...", s_sel_ssid);
    ui_wifi_set_state(UI_WIFI_ST_CONNECTING);

    if (s_cb_connect) {
        s_cb_connect(s_sel_ssid);               /* 真连接交给业务 */
    }
}

/** DISC：断开连接，并清掉界面上的 SSID/IP/信号 */
static void wifi_btn_disc_cb(lv_event_t *e)
{
    (void)e;
    ui_terminal_printf(TAG, "disconnect requested");

    if (s_cb_disconnect) {
        s_cb_disconnect();
    }

    ui_wifi_set_ssid("--");
    ui_wifi_set_ip("--");
    ui_wifi_set_rssi(0);
    ui_wifi_set_state(UI_WIFI_ST_DISCONNECTED);
}

/* ============================================================================
 *  [8] 页面回调(由框架调用)
 * ========================================================================== */

/**
 * @brief ↑/↓ 键：在"AP 行 + 三个按钮 + 标签按钮"之间移动焦点
 * @note  移动完要把焦点项滚进可视区 —— LVGL 不会自动滚(它只对 CHECKABLE 对象处理方向键)
 */
static bool wifi_on_key(uint32_t key)
{
    if (key != LV_KEY_UP && key != LV_KEY_DOWN) {
        return false;                       /* ←/→ 交回框架(切换页面) */
    }

    lv_group_t *g = ui_input_group();
    if (g == NULL) {
        return false;
    }

    if (key == LV_KEY_DOWN) {
        lv_group_focus_next(g);
    } else {
        lv_group_focus_prev(g);
    }

    /* 让焦点项自动滚入可视区（AP 列表会跟着上下滚） */
    lv_obj_t *focused = lv_group_get_focused(g);
    if (focused) {
        lv_obj_scroll_to_view(focused, LV_ANIM_ON);
    }
    return true;                            /* 已处理 */
}

/** ★本页即将被销毁★：所有控件指针置 NULL */
static void wifi_on_hide(void)
{
    s_info     = NULL;
    s_lb_state = NULL;
    s_lb_ssid  = NULL;
    s_lb_ip    = NULL;
    s_lb_mac   = NULL;
    s_lb_rssi  = NULL;
    s_list     = NULL;

    for (uint32_t i = 0; i < WIFI_MAX_AP; i++) {
        s_row[i] = NULL;
    }
}

/** 切到本页：把数据刷到刚建好的控件上 */
static void wifi_on_show(void)
{
    wifi_info_refresh();
    wifi_ap_rows_build();
}

/**
 * @brief 建"状态卡"：三行 NET/SSID/IP(+ 右侧 信号/MAC)
 * @param root 页面根
 */
static void wifi_make_info_card(lv_obj_t *root)
{
    s_info = lv_obj_create(root);
    lv_obj_add_style(s_info, ui_style_panel(), 0);
    lv_obj_set_size(s_info, WIFI_INFO_W, WIFI_INFO_H);
    lv_obj_set_pos(s_info, WIFI_INFO_X, WIFI_INFO_Y);
    lv_obj_set_style_pad_all(s_info, 4, 0);

    /* 第一行：左边 "NET" + 状态值；右边 信号 */
    lv_obj_t *lb = ui_label(s_info, "NET", UI_COL_DIM);
    lv_obj_set_pos(lb, 0, 0);

    s_lb_state = ui_label(s_info, "DISCONNECTED", UI_COL_DIM);
    lv_obj_set_pos(s_lb_state, 34, 0);

    s_lb_rssi = ui_label(s_info, LV_SYMBOL_WIFI " 0 dBm WEAK", UI_COL_DIM);
    lv_obj_align(s_lb_rssi, LV_ALIGN_TOP_RIGHT, 0, 0);

    /* 第二行：SSID */
    lb = ui_label(s_info, "SSID", UI_COL_DIM);
    lv_obj_set_pos(lb, 0, 18);
    s_lb_ssid = ui_label(s_info, "--", UI_COL_TEXT);
    lv_obj_set_pos(s_lb_ssid, 40, 18);

    /* 第三行：IP(左) + MAC(右) */
    lb = ui_label(s_info, "IP", UI_COL_DIM);
    lv_obj_set_pos(lb, 0, 36);
    s_lb_ip = ui_label(s_info, "--", UI_COL_TEXT);
    lv_obj_set_pos(s_lb_ip, 40, 36);

    s_lb_mac = ui_label(s_info, "--", UI_COL_DIM);
    lv_obj_align(s_lb_mac, LV_ALIGN_TOP_RIGHT, 0, 36);
}

/** 建"AP 列表"容器(只是容器，行由 wifi_ap_rows_build() 建) */
static void wifi_make_ap_list(lv_obj_t *root)
{
    s_list = lv_obj_create(root);
    lv_obj_add_style(s_list, ui_style_panel(), 0);
    lv_obj_set_size(s_list, WIFI_LIST_W, WIFI_LIST_H);
    lv_obj_set_pos(s_list, WIFI_LIST_X, WIFI_LIST_Y);
    lv_obj_set_style_pad_all(s_list, 4, 0);
    lv_obj_set_style_pad_row(s_list, 1, 0);

    lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);        /* 行多了要能上下滚 */
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_AUTO);
}

/** 建三个操作按钮(SCAN / CONN / DISC)，横向等距排开 */
static void wifi_make_buttons(lv_obj_t *root)
{
    static const struct {
        const char   *text;
        lv_event_cb_t cb;
    } btn[3] = {
        { LV_SYMBOL_REFRESH " SCAN", wifi_btn_scan_cb },
        { LV_SYMBOL_OK      " CONN", wifi_btn_conn_cb },
        { LV_SYMBOL_POWER   " DISC", wifi_btn_disc_cb },
    };

    for (uint32_t i = 0; i < 3; i++) {
        lv_obj_t *b = ui_btn(root, btn[i].text);
        lv_obj_set_size(b, WIFI_BTN_W, WIFI_BTN_H);
        lv_obj_set_pos(b, WIFI_INFO_X + (lv_coord_t)(i * (WIFI_BTN_W + WIFI_BTN_GAP)),
                       WIFI_BTN_Y);

        ui_focus_add(b);                                    /* 可被 ↑/↓ 选中 + BOOT 点击 */
        lv_obj_add_event_cb(b, btn[i].cb, LV_EVENT_CLICKED, NULL);
    }
}

/** 页面 create() */
static lv_obj_t *wifi_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_size(root, UI_PAGE_W, UI_PAGE_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);        /* 页面根只当容器 */
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_radius(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);

    wifi_make_info_card(root);      /* ① 状态卡 */
    wifi_make_ap_list(root);        /* ② AP 列表容器 */
    wifi_make_buttons(root);        /* ③ 三个按钮 */

    return root;
}

/** 页面描述 */
static const ui_page_t s_wifi_page = {
    .name    = "WIFI",
    .create  = wifi_create,
    .on_show = wifi_on_show,
    .on_hide = wifi_on_hide,
    .on_key  = wifi_on_key,     /* ↑/↓ 自己处理：在焦点项之间移动并滚动到可见 */
};

/**
 * @note scan回调函数开启wifi——scan
 * 
 */
static void wifi_on_scan(void)
{
    esp_err_t err;
    err =wifi_start_scan();
    if(err ==ESP_FAIL)
    {
        ESP_LOGE("wifi scan","wifi start scan failure\r\n");
        ui_terminal_printf("WIFI","failing......");
    }
    ui_terminal_printf("WIFI","scaning......");
}

/**
 * @note 密码页按"确认"后拿到密码 -> 真正去连接
 */
static void wifi_pwd_ok(const char *ssid, const char *pwd)
{
    ui_wifi_set_state(UI_WIFI_ST_CONNECTING);
    wifi_sta_connect(ssid, pwd);        /* 连接实现放在 main/WIFI/wifi_scan.c */
}

/**
 * @note CONN 按钮的业务处理：加密 AP 先弹密码输入页，开放 AP 直接连
 */
static void wifi_on_connect(const char *ssid)
{
    bool need_pwd = false;

    if (s_sel >= 0 && s_sel < (int32_t)s_ap_cnt) {
        need_pwd = s_ap[s_sel].secure;      /* 选中的 AP 是否加密 */
    }

    if (need_pwd) {
        ui_terminal_printf(TAG, "[%s] needs password", ssid);
        ui_wifi_keyboard_open(ssid, wifi_pwd_ok);   /* ★跳到密码页★ */
        return;
    }

    ui_terminal_printf(TAG, "connecting to [%s] (open)", ssid);
    ui_wifi_set_state(UI_WIFI_ST_CONNECTING);
    wifi_sta_connect(ssid, "");             /* 开放 AP：空密码 */
}

/**
 * @brief 注册 WiFi 页 + 读本机 MAC + 塞演示数据
 * @note  最后那段 ui_wifi_ap_add() 是"界面先画好"用的假数据，
 *        接上真实 esp_wifi 后把它们删掉，改成在扫描回调里 ui_wifi_ap_add() 即可
 */
void ui_wifi_page_init(void)
{
    ui_page_register(&s_wifi_page);

    /* 本机 MAC：真实值，业务侧可直接用 */
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(s_mac, sizeof(s_mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    ui_wifi_set_event_cb(wifi_on_scan, wifi_on_connect, NULL);
   

    ui_terminal_printf(TAG, "page ready (demo data, %u AP)", (unsigned)s_ap_cnt);
}