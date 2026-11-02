/**
 ****************************************************************************************************
 * @file        lvgl_app_ui.c
 * @brief       界面框架：状态栏 + 标签栏 + 页面内容区 + 按键提示栏 + 页面管理 + 按键分发
 *
 * ------------------------------------------------------------------------------------------------
 * 【屏幕布局】320x240 横屏，四条横带
 *
 *   y=0    ┌──────────────────────────────────────────┐
 *          │ ESP32-S3 HMI      [wifi]LINK  00:01:12 32K│ 状态栏 24px   ← 这里每秒刷新时间/内存
 *   y=24   ├──────────────────────────────────────────┤
 *          │ [ TERMINAL ][  WIFI  ][   EXT   ]         │ 标签栏 26px   ← 琥珀色 = 当前页
 *   y=50   ├──────────────────────────────────────────┤
 *          │                                          │
 *          │            页面内容区 320x168              │ ← 各功能页画在这里(ui_page_content())
 *   y=218  ├──────────────────────────────────────────┤
 *          │   ^/v  SEL    </>  PAGE    OK  BOOT       │ 提示栏 22px
 *   y=240  └──────────────────────────────────────────┘
 *
 * 【按键如何工作】
 *      按键 --> LVGL 键盘设备 --> 焦点组(ui_input_group) --> 当前焦点控件
 *            --> ui_on_key()  -->  ←/→ 切换页面；↑/↓ 交给当前页的 on_key(或默认移动焦点)
 *      ENTER(BOOT) 交给 LVGL 默认处理 = 点击当前焦点控件。
 *      ★ 页面里想被按到的控件，创建后必须 ui_focus_add() ★
 *
 * 【页面切换模型(重要)】
 *      切换 = 把旧页面控件全部删除 + 新页面重新 create() 一遍(省内存)。
 *      因此每个页面模块必须在 on_hide() 里把指向控件的静态指针置 NULL，否则成野指针。
 *      业务数据(如日志缓冲/AP 列表)放在页面模块的静态数组里，不随控件销毁而丢。
 *
 * 【本文件分区索引】
 *      [1] 可调开关          —— UI_DEBUG_LOG
 *      [2] 静态变量          —— 状态栏 / 标签栏 / 页面区 / 按键组
 *      [3] 内部辅助          —— 内存诊断、横条创建、状态栏定时器、标签点击、按键分发
 *      [4] 页面管理(对外)    —— 注册 / 查询 / 切换 / 焦点
 *      [5] 框架构建          —— 状态栏 / 标签栏 / 内容区 / 提示栏
 *      [6] 界面入口(对外)    —— ui_app_init()
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

/* ============================== 依赖的头文件 =================================== */
#include "lvgl_app_ui.h"
#include "ui_page.h"
#include "ui_theme.h"

#include "ui_terminal.h"        /* 内置的三个功能页 */
#include "ui_wifi.h"
#include "ui_ext.h"
#include "ui_wifi_keyboard.h"  /* 密码输入页(lv_keyboard 版) */
#include "ui_camera.h"

#include "porting/lv_port_indev.h"  /* lv_port_indev_get_keypad(): 取按键设备绑焦点组 */

#include <string.h>          /* strcmp(): ui_page_find() 用 */
#include "esp_system.h"         /* esp_get_free_heap_size() */
#include "esp_log.h"

/* ============================== [1] 可调开关 ===================================
 * 1 = 打印调试日志(界面就绪、内存占用、页面切换、每次按键)；正式发布可以改成 0
 * ============================================================================== */
#define UI_DEBUG_LOG        0

#define TAG "UI"

/* ============================== [2] 静态变量 =================================== */

/* ---- 状态栏 ---- */
static lv_obj_t *s_statusbar;           /* 状态栏容器 */
static lv_obj_t *s_sb_wifi;             /* 右侧：WiFi 状态指示 */
static lv_obj_t *s_sb_info;             /* 右侧：运行时间 + 剩余内存(每秒刷新) */

/* ---- 标签栏 ---- */
static lv_obj_t *s_tabbar;                                  /* 标签栏容器 */
static lv_obj_t *s_tab[UI_MAX_PAGES];                       /* 每个标签按钮 */

/* ---- 页面区 ---- */
static lv_obj_t *s_page_cont;                               /* 页面内容区(各页 create 的 parent) */
static const ui_page_t *s_pages[UI_MAX_PAGES];              /* 页面注册表 */
static uint32_t  s_page_cnt;                                /* 已注册页面数 */
static uint32_t  s_page_idx;                                /* 当前页下标 */

/* ---- 按键 ---- */
static lv_group_t *s_group;                                 /* 按键焦点组 */

/* 前向声明：统一的按键回调(定义在 [3] 内部辅助 里) */
static void ui_on_key(lv_event_t *e);

/* ============================================================================
 *  [3] 内部辅助函数
 * ========================================================================== */

#if UI_DEBUG_LOG
/**
 * @brief 打印 LVGL 内存池 + ESP 堆使用情况(调试用)
 * @note  为什么需要它：LVGL 内存池耗尽时 lv_obj_create() 会"静默"返回 NULL，
 *        页面就会变成空白，很难查。有了这行日志就能一眼看出是不是内存问题。
 */
static void ui_log_mem(const char *where)
{
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "[mem@%s] lvgl used=%u%% free=%u/%u frag=%u%%  esp_heap=%uK",
             where, (unsigned)mon.used_pct, (unsigned)mon.free_size,
             (unsigned)mon.total_size, (unsigned)mon.frag_pct,
             (unsigned)(esp_get_free_heap_size() / 1024));
}
#endif /* UI_DEBUG_LOG */

/**
 * @brief 建一条"横带"(状态栏/标签栏/提示栏都是这东西)：整屏宽 + 固定高 + 一条分隔线
 * @param y          顶部 y 坐标
 * @param h          高度
 * @param bg         底色
 * @param line_side  分隔线画在哪一侧(LV_BORDER_SIDE_BOTTOM / TOP)
 * @return 容器对象
 */
static lv_obj_t *ui_make_bar(lv_coord_t y, lv_coord_t h, lv_color_t bg, lv_border_side_t line_side)
{
    lv_obj_t *bar = lv_obj_create(lv_scr_act());
    lv_obj_set_size(bar, UI_SCR_W, h);
    lv_obj_set_pos(bar, 0, y);
    lv_obj_set_style_bg_color(bar, bg, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar, 0, 0);                     /* 横带不要圆角 */
    lv_obj_set_style_border_side(bar, line_side, 0);
    lv_obj_set_style_border_color(bar, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    return bar;
}

/**
 * @brief 状态栏 1 秒定时器：刷新"运行时间 + 剩余内存"
 * @note  回调里先判 s_sb_info == NULL —— 因为切页/销毁重建模型下控件可能已经不存在了
 */
static void ui_status_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (s_sb_info == NULL) {
        return;
    }

    uint32_t sec = (uint32_t)(lv_tick_get() / 1000);        /* 开机到现在多少秒 */
    lv_label_set_text_fmt(s_sb_info, "%02u:%02u:%02u  %uK",
                          (unsigned)(sec / 3600),
                          (unsigned)((sec / 60) % 60),
                          (unsigned)(sec % 60),
                          (unsigned)(esp_get_free_heap_size() / 1024));
}

/**
 * @brief 标签按钮被"点击/BOOT 确定"时切页
 * @note  下标是通过 lv_obj_add_event_cb(..., user_data) 传进来的
 */
static void ui_tab_click_cb(lv_event_t *e)
{
    uint32_t idx = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if (idx != s_page_idx) {
        ui_page_switch_to(idx);
    }
}

/**
 * @brief 统一的按键处理(挂在每个可聚焦控件上，见 ui_focus_add)
 *
 *   ←/→ : 切换功能页
 *   ↑/↓ : 优先交给当前页的 on_key()；页面没写就默认"在焦点控件之间移动"
 *   ENTER(BOOT) : 不在这里处理，交给 LVGL 默认行为 = 点击当前焦点控件
 *
 * @note  关于"为什么把回调挂在控件上而不是靠事件冒泡"：
 *        LVGL 的冒泡是逐级检查 LV_OBJ_FLAG_EVENT_BUBBLE 的(见 lv_event.c 的
 *        event_is_bubbled())，链路上任意一层容器没打开这个标志，事件就到不了屏幕，
 *        现象就是"按键完全没反应"。直接挂在控件上行为确定：每次按键恰好回调一次。
 */
static void ui_on_key(lv_event_t *e)
{
    uint32_t key = lv_event_get_key(e);
    const ui_page_t *page = ui_page_get(s_page_idx);

#if UI_DEBUG_LOG
    ESP_LOGI(TAG, "key event: %u  (page=%s)", (unsigned)key, page ? page->name : "?");
#endif

    /* ① 先问当前页面要不要自己处理这个键
     *    (密码页会返回 true 接管全部方向键；终端页返回 true 表示"我滚了日志"；
     *     WiFi 页/TEMP 页返回 false，交回框架走默认行为) */
    if (page && page->on_key && page->on_key(key)) {
        return;
    }

    /* ② 页面不管，走框架默认行为 */
    switch (key) {
        case LV_KEY_LEFT:                       /* 左：上一页 */
            ui_page_switch(-1);
            break;

        case LV_KEY_RIGHT:                      /* 右：下一页 */
            ui_page_switch(+1);
            break;

        case LV_KEY_UP:
        case LV_KEY_DOWN:
            if (s_group) {
                if (key == LV_KEY_DOWN) lv_group_focus_next(s_group);
                else                    lv_group_focus_prev(s_group);
            }
            break;

        default:                                /* ENTER 等：如果页面没处理，框架也不做事 */
            break;
    }
}

/* ============================================================================
 *  [4] 页面管理（对外接口，实现在这里）
 * ========================================================================== */

/**
 * @brief 注册一个功能页
 * @param page 页面描述(通常是页面模块里的 static const ui_page_t)
 */
void ui_page_register(const ui_page_t *page)
{
    if (page == NULL || s_page_cnt >= UI_MAX_PAGES) {
        ESP_LOGW(TAG, "page register failed (cnt=%u)", (unsigned)s_page_cnt);
        return;
    }
    s_pages[s_page_cnt++] = page;
}

uint32_t ui_page_count(void)      { return s_page_cnt; }
uint32_t ui_page_current(void)    { return s_page_idx; }
lv_obj_t *ui_page_content(void)   { return s_page_cont; }
lv_group_t *ui_input_group(void)  { return s_group; }

const ui_page_t *ui_page_get(uint32_t idx)
{
    return (idx < s_page_cnt) ? s_pages[idx] : NULL;
}

/**
 * @brief 按名字查页面下标(找不到返回 -1)
 * @note  用途：从别的地方跳到指定页面，例如
 *            int32_t i = ui_page_find("KEYBD");
 *            if (i >= 0) ui_page_switch_to((uint32_t)i);
 */
int32_t ui_page_find(const char *name)
{
    if (name == NULL) {
        return -1;
    }
    for (uint32_t i = 0; i < s_page_cnt; i++) {
        if (s_pages[i]->name && strcmp(s_pages[i]->name, name) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}

/**
 * @brief 把一个控件接入按键系统
 * @param obj 要接入的控件
 *
 *  做两件事：
 *    ① 把 ui_on_key 直接挂到该控件上(LV_EVENT_KEY)；
 *    ② 加入焦点组，让它能被 ↑/↓ 选中、被 BOOT 点击。
 *
 * @note 用 lv_obj_remove_event_cb() 先去掉一次，避免同一个控件被重复调用导致回调重复
 */
void ui_focus_add(lv_obj_t *obj)
{
    if (obj == NULL) {
        return;
    }

    lv_obj_remove_event_cb(obj, ui_on_key);
    lv_obj_add_event_cb(obj, ui_on_key, LV_EVENT_KEY, NULL);

    if (s_group) {
        lv_group_add_obj(s_group, obj);
    }
}

/**
 * @brief 按当前页刷新标签栏：当前页 = 琥珀色 + USER_1 样式，其它 = 灰色
 */
void ui_page_refresh_tabbar(void)
{
    for (uint32_t i = 0; i < s_page_cnt; i++) {
        if (s_tab[i] == NULL) {
            continue;
        }

        bool active = (i == s_page_idx);

        /* USER_1 是我们自定义的"选中"状态，样式在 ui_style_tab_active() */
        if (active) lv_obj_add_state(s_tab[i], LV_STATE_USER_1);
        else        lv_obj_clear_state(s_tab[i], LV_STATE_USER_1);

        /* 文字颜色是直接设在按钮里的 label 上的，所以这里单独刷一次 */
        lv_obj_t *lb = ui_btn_label(s_tab[i]);
        if (lb) {
            lv_obj_set_style_text_color(lb, active ? UI_COL_ACCENT : UI_COL_DIM, 0);
        }
    }
}

/**
 * @brief 切换到第 idx 个页面（核心流程，顺序很重要，每一步都有原因）
 * @param idx 目标页下标(会自动取模，越界绕回)
 *
 *  ① on_hide()  —— 让旧页面把静态控件指针置 NULL(对象马上要被删)
 *  ② 清空焦点组 —— lv_group_remove_all_objs() 内部会把 obj_focus 置 NULL，
 *                  必须在删对象之前做，否则焦点指针悬空
 *  ③ 删除旧页面 —— lv_obj_clean(内容区)
 *  ④ 标签按钮重新入组(它们是常驻成员，刚才被 ② 清掉了)
 *  ⑤ 创建新页面 —— 页面根也 ui_focus_add()，保证任何页面下按键都有对象接收
 *  ⑥ 刷新标签高亮 + 调 on_show()
 */
void ui_page_switch_to(uint32_t idx)
{
    if (s_page_cnt == 0) {
        return;
    }
    idx %= s_page_cnt;

    const ui_page_t *old_page = ui_page_get(s_page_idx);
    const ui_page_t *new_page = ui_page_get(idx);

    /* ① 旧页面先"收尾" */
    if (old_page && old_page->on_hide && idx != s_page_idx) {
        old_page->on_hide();
    }

    /* ② 清空焦点组 */
    if (s_group) {
        lv_group_remove_all_objs(s_group);
    }

    /* ③ 删除旧页面所有控件 */
    lv_obj_clean(s_page_cont);
    s_page_idx = idx;

    /* ④ 标签按钮是常驻成员，重新加入焦点组 */
    if (s_group) {
        for (uint32_t i = 0; i < s_page_cnt; i++) {
            if (s_tab[i]) {
                lv_group_add_obj(s_group, s_tab[i]);
            }
        }
    }

    /* ⑤ 创建新页面 */
    lv_obj_t *root = NULL;
    if (new_page && new_page->create) {
        root = new_page->create(s_page_cont);

#if UI_DEBUG_LOG
        ESP_LOGI(TAG, "switch-> %s : root=%p  page_cont_children=%u",
                 new_page->name, (void *)root,
                 (unsigned)lv_obj_get_child_cnt(s_page_cont));
        ui_log_mem("switch");
#endif
    }

    if (root) {
        ui_focus_add(root);                     /* 页面根也可聚焦：任何页面下按键都有人接 */
        if (s_group) {
            lv_group_focus_obj(root);           /* 焦点落在新页面上 */
        }
    }

    /* ⑥ 刷新高亮 + 通知页面"你被显示了" */
    ui_page_refresh_tabbar();

    if (new_page && new_page->on_show) {
        new_page->on_show();
    }
}

/**
 * @brief 相对切换页面（←/→ 键用）：+1 下一页，-1 上一页，首尾会绕圈
 */
void ui_page_switch(int32_t dir)
{
    if (s_page_cnt == 0) {
        return;
    }

    int32_t idx = (int32_t)s_page_idx + dir;
    while (idx < 0) {                           /* 负数先绕回正区间 */
        idx += (int32_t)s_page_cnt;
    }
    ui_page_switch_to((uint32_t)(idx % (int32_t)s_page_cnt));
}

/* ============================================================================
 *  [5] 框架构建：状态栏 / 标签栏 / 内容区 / 提示栏
 * ========================================================================== */

/** 状态栏：左边标题，右边 WiFi 指示 + 运行时间/剩余内存 */
static void ui_build_statusbar(void)
{
    s_statusbar = ui_make_bar(0, UI_STATUS_H, UI_COL_PANEL, LV_BORDER_SIDE_BOTTOM);

    lv_obj_t *title = ui_label(s_statusbar, "ESP32-S3  HMI", UI_COL_ACCENT);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 6, 0);

    /* 右侧两个 label 都用"右对齐 + 偏移"来定位，正好错开互不重叠 */
    s_sb_info = ui_label(s_statusbar, "00:00:00  0K", UI_COL_DIM);
    lv_obj_align(s_sb_info, LV_ALIGN_RIGHT_MID, -6, 0);

    s_sb_wifi = ui_label(s_statusbar, LV_SYMBOL_WIFI "  --", UI_COL_DIM);
    lv_obj_align(s_sb_wifi, LV_ALIGN_RIGHT_MID, -118, 0);
}

/** 标签栏：按已注册页面数均分宽度，每个标签是一个可聚焦按钮 */
static void ui_build_tabbar(void)
{
    s_tabbar = ui_make_bar(UI_STATUS_H, UI_TAB_H, UI_COL_BG, LV_BORDER_SIDE_BOTTOM);

    uint32_t   n = s_page_cnt ? s_page_cnt : 1;
    lv_coord_t w = UI_SCR_W / (lv_coord_t)n;            /* 每个标签的宽度 */

    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *b = ui_btn(s_tabbar, s_pages[i]->name);
        lv_obj_set_size(b, w - 2, UI_TAB_H - 3);
        lv_obj_set_pos(b, (lv_coord_t)(i * w) + 1, 1);

        /* 给"选中态"挂样式，实际加/清 USER_1 由 ui_page_refresh_tabbar() 负责 */
        lv_obj_add_style(b, ui_style_tab_active(), LV_STATE_USER_1);

        ui_focus_add(b);                                /* 标签也能被 BOOT 点选 */
        lv_obj_add_event_cb(b, ui_tab_click_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        s_tab[i] = b;
    }
}

/** 页面内容区：透明容器，只做"页面 create() 的 parent"和定位用 */
static void ui_build_page_area(void)
{
    s_page_cont = lv_obj_create(lv_scr_act());
    lv_obj_set_size(s_page_cont, UI_PAGE_W, UI_PAGE_H);
    lv_obj_set_pos(s_page_cont, 0, UI_STATUS_H + UI_TAB_H);
    lv_obj_set_style_bg_opa(s_page_cont, LV_OPA_TRANSP, 0);     /* 透明：底色由屏幕给 */
    lv_obj_set_style_border_width(s_page_cont, 0, 0);
    lv_obj_set_style_radius(s_page_cont, 0, 0);
    lv_obj_set_style_pad_all(s_page_cont, 0, 0);                /* 页面自己从 (0,0) 开始画 */
    lv_obj_clear_flag(s_page_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(s_page_cont, LV_SCROLLBAR_MODE_OFF);
}

/** 底部按键提示栏：告诉用户五个键怎么用 */
static void ui_build_hintbar(void)
{
    lv_obj_t *bar = ui_make_bar(UI_SCR_H - UI_HINT_H, UI_HINT_H, UI_COL_PANEL, LV_BORDER_SIDE_TOP);

    lv_obj_t *hint = ui_label(bar,
                              LV_SYMBOL_UP "/" LV_SYMBOL_DOWN "  SEL     "
                              LV_SYMBOL_LEFT "/" LV_SYMBOL_RIGHT "  PAGE     "
                              LV_SYMBOL_OK "  BOOT",
                              UI_COL_DIM);
    lv_obj_center(hint);
}

/* ============================================================================
 *  [6] 界面入口（对外接口）
 * ========================================================================== */

/** 状态栏 WiFi 指示：由 ui_wifi.c 在刷新连接状态时调用 */
void ui_statusbar_set_wifi(const char *text, lv_color_t color)
{
    if (s_sb_wifi == NULL) {
        return;
    }
    lv_label_set_text(s_sb_wifi, text ? text : "");
    lv_obj_set_style_text_color(s_sb_wifi, color, 0);
}

/** 取状态栏容器(预留：想往状态栏加图标/告警灯时用它当父对象) */
lv_obj_t *ui_statusbar(void)
{
    return s_statusbar;
}

/**
 * @brief 界面总入口：把上面这些拼起来，顺序不能乱
 *
 *  ① 样式       —— 后面所有控件都要用
 *  ② 屏幕底色 + 按键回调
 *  ③ 焦点组 + 绑定按键设备
 *  ④ 注册功能页 —— 必须在建标签栏之前(标签栏按页面数均分宽度)
 *  ⑤ 搭框架     —— 状态栏 / 标签栏 / 内容区 / 提示栏
 *  ⑥ 显示首页
 *  ⑦ 状态栏定时器
 */
void ui_app_init(void)
{
    /* ① 样式 */
    ui_theme_init();

    /* ② 屏幕：底色 + 统一的按键回调 */
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, UI_COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, ui_on_key, LV_EVENT_KEY, NULL);

    /* ③ 焦点组：绑定到按键输入设备 */
    s_group = lv_group_create();
    lv_group_set_wrap(s_group, true);           /* 焦点到头会绕回，方便少量控件时操作 */

    lv_indev_t *keypad = lv_port_indev_get_keypad();
    if (keypad) {
        lv_indev_set_group(keypad, s_group);
    } else {
        ESP_LOGW(TAG, "keypad indev not found: 按键导航不可用");
    }

    /* ④ 注册功能页：新增页面在这里加一行即可(顺序 = 标签栏顺序) */
    ui_terminal_page_init();
    ui_wifi_page_init();
    ui_ext_page_init();
    ui_camera_init();
    ui_wifi_keyboard_init();     /* 密码输入页(标签栏会多一个 PASSWD) */

    /* ⑤ 搭框架 */
    ui_build_statusbar();
    ui_build_tabbar();
    ui_build_page_area();
    ui_build_hintbar();

    /* ⑥ 显示首页 */
    ui_page_switch_to(0);

    /* ⑦ 每秒刷新状态栏的时间/内存 */
    lv_timer_create(ui_status_timer_cb, 1000, NULL);

#if UI_DEBUG_LOG
    ESP_LOGI(TAG, "ui ready: pages=%u, current=%s, keypad_indev=%p, group=%p",
             (unsigned)ui_page_count(),
             ui_page_get(s_page_idx) ? ui_page_get(s_page_idx)->name : "?",
             (void *)keypad, (void *)s_group);
    ui_log_mem("init done");
#endif
}