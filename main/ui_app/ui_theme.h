/**
 ****************************************************************************************************
 * @file        ui_theme.h
 * @brief       界面主题：工业级(深色 HMI)配色 + 统一样式 + 常用控件封装
 *
 * ------------------------------------------------------------------------------------------------
 * 本文件解决什么问题
 *   1) 所有颜色/尺寸只在这里定义一次 —— 页面代码里【不要】写死颜色，换皮肤只改这里；
 *   2) 把"面板 / 按钮 / 标签按钮 / 进度条"的样式集中初始化一次，页面用 lv_obj_add_style() 复用；
 *   3) 提供 ui_panel() / ui_label() / ui_btn() 三个封装，少写重复代码。
 *
 * 与其它文件的关系
 *   ui_theme.c/h  <-- 被所有页面(ui_terminal / ui_wifi / ui_ext)和框架(lvgl_app_ui)使用
 *   依赖：只有 LVGL，不依赖任何业务模块(所以可以单独换皮肤)
 *
 * 使用约定
 *   - 必须先在 ui_app_init() 里调用 ui_theme_init()，之后才能创建界面；
 *   - 页面里要"选中高亮"的控件，用 ui_btn()/ui_btn_raw() 创建即可，
 *     焦点(琥珀描边)和按下(琥珀底)两种状态已经内置，不用自己写事件回调。
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#ifndef __UI_THEME_H
#define __UI_THEME_H

#include "lvgl/lvgl.h"

/* ============================== 1. 屏幕与布局尺寸 ==============================
 * 屏幕是 320x240 横屏；这里把"四条横带"的高度定死，页面代码只关心内容区(320x168)。
 *
 *   y=0    ┌────────────────────────────────────┐
 *          │ 状态栏 UI_STATUS_H = 24            │
 *   y=24   ├────────────────────────────────────┤
 *          │ 标签栏 UI_TAB_H = 26               │
 *   y=50   ├────────────────────────────────────┤
 *          │ 页面内容区 UI_PAGE_H = 168          │  ← 页面 create() 拿到的 parent 就是这个区域
 *   y=218  ├────────────────────────────────────┤
 *          │ 按键提示栏 UI_HINT_H = 22           │
 *   y=240  └────────────────────────────────────┘
 * ============================================================================== */
#define UI_SCR_W        320                 /* 屏幕宽(横屏) */
#define UI_SCR_H        240                 /* 屏幕高 */
#define UI_STATUS_H     24                  /* 顶部状态栏高度 */
#define UI_TAB_H        26                  /* 标签栏高度 */
#define UI_HINT_H       22                  /* 底部按键提示栏高度 */
#define UI_PAGE_W       UI_SCR_W                                              /* 页面内容区宽 */
#define UI_PAGE_H       (UI_SCR_H - UI_STATUS_H - UI_TAB_H - UI_HINT_H)       /* 页面内容区高 = 168 */

/* ============================== 2. 工业级配色 ==================================
 * 深蓝灰底 + 琥珀(Amber)主强调 + 青色副强调，接近组态软件 / 工控面板的观感。
 * 用法：lv_obj_set_style_bg_color(obj, UI_COL_PANEL, 0);
 * ============================================================================== */
#define UI_COL_BG         lv_color_hex(0x0F1216)    /* 页面底色(最深) */
#define UI_COL_PANEL      lv_color_hex(0x191E24)    /* 面板/状态栏/提示栏底色 */
#define UI_COL_PANEL_HI   lv_color_hex(0x232A32)    /* 面板/按钮的"高亮"底 */
#define UI_COL_TERM_BG    lv_color_hex(0x0A0D10)    /* 终端日志区底(比底色还深，像黑屏终端) */
#define UI_COL_LINE       lv_color_hex(0x2E3841)    /* 分割线/边框 */
#define UI_COL_TEXT       lv_color_hex(0xD7E0E8)    /* 主文字(浅灰白) */
#define UI_COL_DIM        lv_color_hex(0x7B8794)    /* 次要文字(暗灰) */
#define UI_COL_ACCENT     lv_color_hex(0xFFB020)    /* 主强调：琥珀 —— 标题/焦点描边/选中项 */
#define UI_COL_ACCENT2    lv_color_hex(0x27B6C9)    /* 副强调：青 —— INFO 日志标签 */
#define UI_COL_OK         lv_color_hex(0x36C46E)    /* 正常/已连接 */
#define UI_COL_WARN       lv_color_hex(0xFFB020)    /* 警告/进行中(同琥珀) */
#define UI_COL_ERR        lv_color_hex(0xE0525F)    /* 错误/断开 */

/* ============================== 3. 统一样式(按需 add_style) ====================
 * 返回的都是模块内的静态样式对象，直接这样用：
 *      lv_obj_add_style(obj, ui_style_btn(), 0);                      // 默认态
 *      lv_obj_add_style(obj, ui_style_btn_focused(), LV_STATE_FOCUSED); // 焦点态
 * ============================================================================== */
void ui_theme_init(void);                   /* 初始化全部样式，必须先调一次 */
lv_style_t *ui_style_panel(void);           /* 面板容器：灰底 + 1px 线 + 3px 圆角 + 4px 内边距 */
lv_style_t *ui_style_btn(void);             /* 按钮：默认态 */
lv_style_t *ui_style_btn_pressed(void);     /* 按钮：按下态(LV_STATE_PRESSED) */
lv_style_t *ui_style_btn_focused(void);     /* 按钮：焦点态(LV_STATE_FOCUSED)，琥珀描边 */
lv_style_t *ui_style_tab_active(void);      /* 标签按钮：选中态(LV_STATE_USER_1) */
lv_style_t *ui_style_bar(void);             /* 进度/信号强度条 */

/* ============================== 4. 常用控件封装 ================================ */
/** 建一个面板(容器)：自带面板样式、已关掉滚动条 */
lv_obj_t *ui_panel(lv_obj_t *parent);

/** 建一个文本：字号=默认字体，颜色由参数指定 */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, lv_color_t color);

/** 建一个"空按钮"(只有样式，没有文字)：适合自己往里塞多个 label，例如 AP 列表的一行 */
lv_obj_t *ui_btn_raw(lv_obj_t *parent);

/** 建一个带居中文字的按钮(内部就调 ui_btn_raw + 一个 label) */
lv_obj_t *ui_btn(lv_obj_t *parent, const char *text);

/** 取 ui_btn()/ui_btn_raw() 创建出来那个按钮里的第 0 个子对象(通常是文字 label) */
lv_obj_t *ui_btn_label(lv_obj_t *btn);

/* ============================== 5. 中文字体 ====================================
 * LVGL 的默认 Montserrat 字体不含中文；本工程已打开 CONFIG_LV_FONT_SIMSUN_16_CJK。
 * 只有需要显示中文的 label/button 才切到中文字体，避免把 LV_SYMBOL_* 图标也切掉。
 * ============================================================================== */
const lv_font_t *ui_font_cn(void);

/** 把已有 label 切换到中文字体(汉字和 ASCII 都支持) */
void ui_obj_use_cn_font(lv_obj_t *obj);

/** 创建使用中文字体的 label */
lv_obj_t *ui_label_cn(lv_obj_t *parent, const char *text, lv_color_t color);

/** 创建使用中文字体的按钮 */
lv_obj_t *ui_btn_cn(lv_obj_t *parent, const char *text);

#endif /* __UI_THEME_H */