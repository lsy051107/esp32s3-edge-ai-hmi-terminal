/**
 ****************************************************************************************************
 * @file        ui_wifi_keyboard.c
 * @brief       密码输入页：LVGL lv_keyboard 屏幕键盘 + 板上 5 个按键
 *
 * ------------------------------------------------------------------------------------------------
 * 【布局】页面内容区 320x168
 *
 *   y=0   ┌──────────────────────────────────────────┐
 *         │ PASS: MyAP        [✓]OK   [X]CANCEL      │ 标题行(左:目标AP 右:提示)
 *   y=26  ├──────────────────────────────────────────┤
 *         │ *******                                  │ 输入框(密码掩码, 312x26)
 *   y=56  ├──────────────────────────────────────────┤
 *         │                                          │
 *         │            lv_keyboard 312x108           │ 屏幕键盘(自带 ABC/1#/✓/⌨ 等键)
 *         │                                          │
 *   y=164 └──────────────────────────────────────────┘
 *
 * 【5 个按键怎么操作键盘】关键点：lv_keyboard 本身就是 lv_btnmatrix，
 *   而 lv_btnmatrix 内部实现了方向键导航(lv_btnmatrix.c 第 579~648 行)，
 *   所以 ←→↑↓ = 在键盘上移动、BOOT = 按下当前键，不需要我们写任何导航代码。
 *
 * 【为什么 on_key 要返回 true】
 *   框架默认 ←/→ 用来切页；本页必须把它们"吃掉"，否则会一边移动光标一边切页。
 *   本页策略：焦点在键盘上 -> 全部方向键返回 true(交给 btnmatrix，且框架不切页)；
 *             焦点在其它控件上 -> ↑↓ 返回 false(交回框架移动焦点)，←→ 仍返回 true。
 *
 * 【确认 / 取消】
 *   键盘自带的 ✓ 键会发出 LV_EVENT_READY  -> 我们当作"确认"
 *   键盘自带的 ⌨ 键会发出 LV_EVENT_CANCEL -> 我们当作"取消返回"
 *
 * 【生命周期约定(★必须遵守★)】
 *   本页用 static 存控件指针，切页时框架会删除页面对象，
 *   所以 on_hide() 里必须把它们全部置 NULL，否则就是野指针。
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#include "ui_wifi_keyboard.h"

#include "ui_page.h"
#include "ui_theme.h"
#include "ui_terminal.h"


#include <stdio.h>
#include <string.h>

#define TAG "WIFI_PWD"

/* ------------------------------ 布局 ------------------------------ */
#define KB_TITLE_H       26         /* 标题行高度 */
#define KB_TA_H          26         /* 输入框高度 */
#define KB_TA_Y          28         /* 输入框 y */
#define KB_KB_Y          58         /* 键盘 y */
#define KB_KB_H          (UI_PAGE_H - KB_KB_Y)      /* 键盘高度 = 110 */

/* ------------------------------ 数据(不随页面销毁) ------------------------------ */
static char     s_ssid[33];                     /* 目标 AP */
static ui_wifi_keyboard_ok_cb_t s_ok_cb;        /* 确认回调 */

/* ------------------------------ 控件指针(页面销毁后置 NULL) ------------------------------ */
static lv_obj_t *s_title;                       /* "PASS: xxx" */
static lv_obj_t *s_ta;                          /* 输入框(掩码显示) */
static lv_obj_t *s_kb;                          /* 屏幕键盘 */

/* ============================== 1. 内部操作 ==================================== */

/**
 * @brief 延迟切页（★本页最关键的一处★）
 *
 * 绝对不能在控件的事件回调里"直接切页"！因为切页 = lv_obj_clean() 删掉整个页面，
 * 而 lv_keyboard 在处理 ✓ / ⌨ 键时是这样写的（lv_keyboard.c 第 313~320 行）：
 *
 *      lv_res_t res = lv_event_send(obj, LV_EVENT_READY, NULL);   // <-- 调用我们的回调
 *      if(res != LV_RES_OK) return;
 *      if(keyboard->ta) {                                         // <-- 我们这时已经把 keyboard 删了
 *          res = lv_event_send(keyboard->ta, LV_EVENT_READY, NULL); // <-- 读已释放内存 -> 卡死/重启
 *
 * 所以这里把"切页"推迟到本次事件处理完全结束之后(下一个 lv_timer_handler 周期)再执行。
 * 参数必须是"活得更久"的字符串 —— 这里传字符串常量，安全。
 */
static void kb_jump_async(void *arg)
{
    int32_t idx = ui_page_find((const char *)arg);
    if (idx >= 0) {
        ui_page_switch_to((uint32_t)idx);
    }
}

/** 返回 WiFi 页（延迟执行，原因见 kb_jump_async） */
static void kb_back_to_wifi(void)
{
    lv_async_call(kb_jump_async, (void *)"WIFI");
}

/** 确认：把 ssid + 输入框里的密码交给业务回调 */
static void kb_confirm(void)
{
    if (s_ta == NULL) {
        return;
    }

    const char *pwd = lv_textarea_get_text(s_ta);
    if (pwd == NULL || pwd[0] == '\0') {
        ui_terminal_log(UI_LOG_WARN, TAG, "password is empty");
        return;
    }

    ui_terminal_printf(TAG, "pwd for [%s] len=%u", s_ssid, (unsigned)strlen(pwd));

    if (s_ok_cb) {
        s_ok_cb(s_ssid, pwd);           /* 交给业务去连接 */
    } else {
        ui_terminal_log(UI_LOG_WARN, TAG, "no ok callback bound");
    }

    kb_back_to_wifi();
}

/* ============================== 2. 键盘/按键事件 =============================== */

/**
 * @brief 屏幕键盘的事件：✓键 = 确认(READY)，⌨键 = 取消(CANCEL)
 */
static void kb_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_READY) {
        ui_terminal_printf(TAG, "keyboard READY");
        kb_confirm();
    } else if (code == LV_EVENT_CANCEL) {
        ui_terminal_printf(TAG, "keyboard CANCEL");
        kb_back_to_wifi();
    }
}

/**
 * @brief 页面按键处理（接管方向键）
 * @return true = 已处理(框架不切页/不移焦点)
 */
static bool kb_on_key(uint32_t key)
{
    if (s_kb == NULL) {
        return false;                       /* 页面不在，交回框架 */
    }

    lv_group_t *g = ui_input_group();
    lv_obj_t   *focused = g ? lv_group_get_focused(g) : NULL;

    if (focused == s_kb) {
        /* 焦点在键盘上：方向键全部给 btnmatrix 自己用(它在类回调里已处理)，
         * 我们只是返回 true 阻止框架"切页 / 移动焦点" */
        return true;
    }

    /* 焦点在别处(理论上只有页面根)：↑↓ 交给框架移动焦点，←→ 吃掉避免误切页 */
    if (key == LV_KEY_UP || key == LV_KEY_DOWN) {
        return false;
    }
    return true;
}

/* ============================== 3. 页面回调 ==================================== */

/** 切到本页：刷新标题 + 让键盘直接拿到焦点(进来就能打字) */
static void kb_on_show(void)
{
    if (s_title) {
        lv_label_set_text_fmt(s_title, "PASS: %s", (s_ssid[0] != '\0') ? s_ssid : "--");
    }
    if (s_kb) {
        lv_group_t *g = ui_input_group();
        if (g) {
            lv_group_focus_obj(s_kb);       /* 焦点直接落在键盘上 */
        }
        lv_keyboard_set_textarea(s_kb, s_ta);   /* 键盘输出到输入框 */
    }
    ui_terminal_printf(TAG, "input password (keyboard: bottom-right OK, bottom-left cancel)");
}

/** ★本页即将被销毁★：静态控件指针全部置 NULL（否则就是野指针） */
static void kb_on_hide(void)
{
    s_title = NULL;
    s_ta    = NULL;
    s_kb    = NULL;
}

/* ============================== 4. 页面内容 ==================================== */

/**
 * @brief 创建页面内容
 * @param parent 框架给的页面内容区(320x168)
 */
static lv_obj_t *wifi_keyboard_create(lv_obj_t *parent)
{
    /* ---- 页面根 ---- */
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_size(root, UI_PAGE_W, UI_PAGE_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_radius(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);

    /* ---- 标题行：左"目标 AP"，右"操作提示"(只是文字提示，不是按钮) ---- */
    s_title = ui_label(root, "PASS: --", UI_COL_ACCENT);
    lv_obj_set_pos(s_title, 4, 5);

    lv_obj_t *hint = ui_label(root, LV_SYMBOL_OK " OK    " LV_SYMBOL_CLOSE " ESC", UI_COL_DIM);
    lv_obj_align(hint, LV_ALIGN_TOP_RIGHT, -4, 5);

    /* ---- 输入框(掩码)：LVGL 自带 password 模式，显示成 **** ---- */
    s_ta = lv_textarea_create(root);
    lv_obj_set_size(s_ta, UI_PAGE_W - 8, KB_TA_H);
    lv_obj_set_pos(s_ta, 4, KB_TA_Y);
    lv_textarea_set_one_line(s_ta, true);
    lv_textarea_set_max_length(s_ta, 63);           /* WPA2 密码最长 63 字符 */
    lv_textarea_set_password_mode(s_ta, true);      /* ★掩码显示★ */
    lv_textarea_set_password_bullet(s_ta, "*");     /* 用 ASCII 星号，字体一定有 */
    lv_obj_set_style_text_color(s_ta, UI_COL_TEXT, 0);
    /* 输入框不需要按键焦点(输入由键盘负责)，所以不加进焦点组 */

    /* ---- 屏幕键盘 ---- */
    s_kb = lv_keyboard_create(root);
    lv_obj_set_size(s_kb, UI_PAGE_W - 8, 100);
    lv_obj_set_pos(s_kb, 4, 0);
    lv_keyboard_set_mode(s_kb, LV_KEYBOARD_MODE_TEXT_LOWER);   /* 默认小写字母表 */
    lv_keyboard_set_popovers(s_kb, false);                     /* 没触摸，不需要气泡 */
    lv_keyboard_set_textarea(s_kb, s_ta);                      /* ★键盘 -> 输入框★ */
    lv_obj_add_event_cb(s_kb, kb_event_cb, LV_EVENT_READY,  NULL);   /* ✓ 键 */
    lv_obj_add_event_cb(s_kb, kb_event_cb, LV_EVENT_CANCEL, NULL);   /* ⌨ 键 */

    ui_focus_add(s_kb);            /* ★必须★ 加入按键焦点组，5 个键才能操作它 */

    return root;
}

/* ============================== 5. 页面描述 + 对外接口 ======================== */
static const ui_page_t s_wifi_pwd_page = {
    .name    = "PASSWD",            /* 标签栏显示名(别太长，标签栏是均分的) */
    .create  = wifi_keyboard_create,
    .on_show = kb_on_show,
    .on_hide = kb_on_hide,          /* ★必须★ 清理静态指针 */
    .on_key  = kb_on_key,           /* 接管方向键，避免一边打字一边切页 */
};

void ui_wifi_keyboard_init(void)
{
    ui_page_register(&s_wifi_pwd_page);
}

void ui_wifi_keyboard_open(const char *ssid, ui_wifi_keyboard_ok_cb_t on_ok)
{
    /* 记录目标 AP 与回调 */
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid ? ssid : "");
    s_ok_cb = on_ok;

    /* 跳到密码页(create -> on_show 会刷新标题、聚焦键盘)
     * ★注意★ 一样要延迟：本函数可能是从 WIFI 页按钮的 CLICKED 回调里被调用的，
     *   直接切页会把那个按钮(以及它所属页面)删掉，而 lv_btn 的事件处理还没结束。 */
    lv_async_call(kb_jump_async, (void *)"PASSWD");
}