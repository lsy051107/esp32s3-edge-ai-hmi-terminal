/**
 ****************************************************************************************************
 * @file        ui_page.h
 * @brief       功能页扩展接口(ui_page_t) + 页面管理 API + 按键焦点管理 API
 *
 * ------------------------------------------------------------------------------------------------
 * 一句话说明各文件的角色
 *      lvgl_app_ui.c  = 框架(状态栏/标签栏/内容区/提示栏) + 页面注册表 + 按键分发
 *      ui_page.h/c    = 本文件：页面"是什么"和"怎么被切换"的约定
 *      ui_xxx.c       = 具体功能页(终端 / WiFi / 扩展槽)，只关心"页面里画什么"
 *
 * 按键是怎么到页面里的(重要)
 *      按键 --> LVGL 键盘设备 --> 焦点组(ui_input_group) --> 当前焦点控件
 *            --> ui_on_key()(挂在每个可聚焦控件上) --> ←/→ 切页；↑/↓ 交给 page->on_key
 *      所以：**页面里任何想被按键操作/选中的控件，都必须调用 ui_focus_add()**，
 *            它一次性帮你做两件事：① 挂按键回调；② 加入焦点组。
 *
 * ============================== 新增一个功能页：3 步 ==============================
 *  第 1 步：复制 ui_ext.c 为 ui_xxx.c，实现 4 个回调，并注册：
 *
 *      static lv_obj_t *xxx_create(lv_obj_t *parent) { ...; return root; }
 *      static void      xxx_on_show(void)            { ... }   // 可 NULL
 *      static void      xxx_on_hide(void)            { ... }   // 可 NULL
 *      static void      xxx_on_key(uint32_t key)     { ... }   // 可 NULL
 *
 *      static const ui_page_t s_xxx_page = {
 *          .name    = "XXX",           // 内部 ID(ASCII，供 ui_page_find 使用)
          .title   = "中文名",         // 标签栏显示名(可中文；NULL 时用 name)
 *          .create  = xxx_create,      // 必填：返回页面根对象
 *          .on_show = xxx_on_show,     // 切到本页时调用(刷新数据/滚动到最新)
 *          .on_hide = xxx_on_hide,     // 本页对象即将被删除时调用(把静态控件指针置 NULL!)
 *          .on_key  = xxx_on_key,      // 上下键处理；NULL = 默认在焦点控件间移动
 *      };
 *      void ui_xxx_page_init(void) { ui_page_register(&s_xxx_page); }
 *
 *  第 2 步：页面里要能按选中的控件，创建后调一次 ui_focus_add(控件);
 *  第 3 步：在 lvgl_app_ui.c 的 ui_app_init() 里加一行 ui_xxx_page_init();
 *
 *  标签栏会自动多一个标签，按键导航/焦点/切换全部复用现成框架。
 * ================================================================================
 ****************************************************************************************************
 */

#ifndef __UI_PAGE_H
#define __UI_PAGE_H

#include <stdbool.h>
#include <stdint.h>
#include "lvgl/lvgl.h"

#define UI_MAX_PAGES    8       /* 最多支持几个功能页(标签栏最多 8 个标签) */

/* ============================== 1. 页面接口 ====================================
 * 每个功能页实现这一组回调，框架在合适的时机调用它们。
 * ============================================================================== */
typedef struct {
    const char *name;                           /* 内部页面 ID(ASCII，供 ui_page_find 使用) */
    const char *title;                          /* 标签栏显示名(可为中文；NULL 时用 name) */

    /* 创建页面内容并返回"页面根对象"。
     * 约定：parent 就是页面内容区(320x168)，root 请设成 UI_PAGE_W x UI_PAGE_H 并放在 (0,0)。 */
    lv_obj_t   *(*create)(lv_obj_t *parent);

    /* 每次切到本页时调用(可 NULL)。用途：刷新数据、把列表滚到最新、重画曲线… */
    void        (*on_show)(void);

    /* 本页对象即将被删除前调用(可 NULL)。
     * ★必须用它把页面模块里那些静态控件指针置 NULL★，否则切换后就是野指针
     *  (框架是"切换即销毁重建"模型，见 ui_page_switch_to())。 */
    void        (*on_hide)(void);

    /* 处理按键(可 NULL)。返回值 = "这个键我处理了没"：
     *    返回 true  -> 框架不再做默认动作(←/→ 也不会切页)   ← 密码页用它接管全部方向键
     *    返回 false -> 框架走默认行为：←/→ 切换页面，↑/↓ 在焦点控件之间移动
     * 终端页返回 true 来滚动日志；WiFi 页配合焦点做上下移动；
     * 不需要特殊按键处理的页面直接写 NULL 即可。 */
    bool        (*on_key)(uint32_t key);
} ui_page_t;

/* ============================== 2. 页面管理 ==================================== */
/** 注册一个功能页(在 ui_app_init() 里调用；也可运行时注册) */
void        ui_page_register(const ui_page_t *page);

uint32_t    ui_page_count(void);                    /* 已注册页面数 */
uint32_t    ui_page_current(void);                  /* 当前页下标 */
const ui_page_t *ui_page_get(uint32_t idx);         /* 取第 idx 个页面(越界返回 NULL) */

/** 按名字查页面下标(找不到返回 -1)。用途：从别的页面跳到指定页，
 *  例如 ui_page_switch_to((uint32_t)ui_page_find("PASSWD")); */
int32_t     ui_page_find(const char *name);

/** 取"页面内容区"容器(就是 create(parent) 收到的那个 parent) */
lv_obj_t   *ui_page_content(void);

void        ui_page_switch(int32_t dir);            /* 相对切换：+1 下一页，-1 上一页(会绕圈) */
void        ui_page_switch_to(uint32_t idx);        /* 绝对切换 */
void        ui_page_refresh_tabbar(void);           /* 按当前页刷新标签栏高亮 */

/* ============================== 3. 按键焦点 ====================================
 * 页面里"能被按键选中/点击"的控件都要过一遍 ui_focus_add()。
 * ============================================================================== */
/** 把控件接入按键系统：① 挂 ui_on_key 回调 ② 加入焦点组 */
void        ui_focus_add(lv_obj_t *obj);

/** 取焦点组(页面自己想把焦点挪到某个控件时用，例如 lv_group_focus_obj(ui_input_group(), obj)) */
lv_group_t *ui_input_group(void);

#endif /* __UI_PAGE_H */