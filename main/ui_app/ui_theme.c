/**
 ****************************************************************************************************
 * @file        ui_theme.c
 * @brief       界面主题实现（样式初始化 + 控件封装）
 *
 *  阅读顺序建议：
 *      1) ui_theme_init()  —— 所有样式在这里一次性建好，每个样式都写了"用在哪、什么状态生效"
 *      2) 下面的 ui_style_xxx()  —— 只是取静态样式的地址，供页面 add_style 用
 *      3) ui_panel/ui_label/ui_btn —— 控件封装，页面里直接调用，少写样板代码
 *
 *  【为什么有些 label 要 lv_obj_remove_style_all()】
 *      LVGL 的默认主题会给 label 单独设文字颜色，这样父对象(按钮)状态变化时
 *      文字颜色不会跟着变。我们去掉 label 自己的样式后，文字颜色就从按钮样式【继承】，
 *      于是按钮进入 PRESSED/FOCUSED 时文字颜色自动跟着变，不用写任何事件回调。
 ****************************************************************************************************
 */

#include "ui_theme.h"

/* ============================== 1. 静态样式对象 ================================
 * LVGL 的样式对象需要"活得比控件久"，所以放 static(全局)，由 ui_theme_init() 初始化一次。
 * ============================================================================== */
static lv_style_t st_panel;         /* 面板 */
static lv_style_t st_btn;           /* 按钮：默认 */
static lv_style_t st_btn_pr;        /* 按钮：按下 */
static lv_style_t st_btn_focus;     /* 按钮：焦点(按键选中) */
static lv_style_t st_tab_active;    /* 标签按钮：选中 */
static lv_style_t st_bar;           /* 进度/信号条 */

static bool s_ready = false;        /* 防止重复初始化 */

/* ============================== 2. 样式初始化 ================================== */
/**
 * @brief 初始化全部样式；ui_app_init() 的第一步就是它
 * @note  可重复调用(内部有 s_ready 保护)
 */
void ui_theme_init(void)
{
    if (s_ready) {
        return;
    }
    s_ready = true;

    /* ---------- 面板：给 ui_panel() 用 ---------- */
    lv_style_init(&st_panel);
    lv_style_set_bg_color(&st_panel, UI_COL_PANEL);
    lv_style_set_bg_opa(&st_panel, LV_OPA_COVER);
    lv_style_set_border_color(&st_panel, UI_COL_LINE);
    lv_style_set_border_width(&st_panel, 1);
    lv_style_set_radius(&st_panel, 3);
    lv_style_set_pad_all(&st_panel, 4);         /* 子控件默认离边框 4px */
    lv_style_set_pad_row(&st_panel, 2);

    /* ---------- 按钮：默认态 ---------- */
    lv_style_init(&st_btn);
    lv_style_set_bg_color(&st_btn, UI_COL_PANEL_HI);
    lv_style_set_bg_opa(&st_btn, LV_OPA_COVER);
    lv_style_set_border_color(&st_btn, UI_COL_LINE);
    lv_style_set_border_width(&st_btn, 1);
    lv_style_set_radius(&st_btn, 3);
    lv_style_set_shadow_width(&st_btn, 0);      /* 不要 LVGL 默认的按钮阴影 */
    lv_style_set_text_color(&st_btn, UI_COL_TEXT);
    lv_style_set_text_font(&st_btn, LV_FONT_DEFAULT);
    lv_style_set_pad_all(&st_btn, 2);

    /* ---------- 按钮：按下态(LV_STATE_PRESSED) ---------- */
    lv_style_init(&st_btn_pr);
    lv_style_set_bg_color(&st_btn_pr, UI_COL_ACCENT);   /* 琥珀底 */
    lv_style_set_text_color(&st_btn_pr, UI_COL_BG);     /* 反色文字 */

    /* ---------- 按钮：焦点态(LV_STATE_FOCUSED) ----------
     * 这是"按键导航选中了谁"的唯一视觉反馈，所以特意用 2px 琥珀描边做得明显一些 */
    lv_style_init(&st_btn_focus);
    lv_style_set_border_color(&st_btn_focus, UI_COL_ACCENT);
    lv_style_set_border_width(&st_btn_focus, 2);
    lv_style_set_text_color(&st_btn_focus, UI_COL_ACCENT);

    /* ---------- 标签按钮：选中态(LV_STATE_USER_1) ----------
     * 我们用 LV_STATE_USER_1 当作"这个标签是当前页"的自定义标记，
     * 由 ui_page_refresh_tabbar() 负责加/清这个状态。 */
    lv_style_init(&st_tab_active);
    lv_style_set_bg_color(&st_tab_active, UI_COL_PANEL_HI);
    lv_style_set_text_color(&st_tab_active, UI_COL_ACCENT);

    /* ---------- 进度/信号条 ---------- */
    lv_style_init(&st_bar);
    lv_style_set_bg_color(&st_bar, UI_COL_PANEL_HI);
    lv_style_set_bg_opa(&st_bar, LV_OPA_COVER);
    lv_style_set_border_width(&st_bar, 1);
    lv_style_set_border_color(&st_bar, UI_COL_LINE);
    lv_style_set_radius(&st_bar, 2);
}

/* ============================== 3. 样式访问 ====================================
 * 只是把静态样式的地址暴露出去，页面用 lv_obj_add_style() 复用。
 * ============================================================================== */
lv_style_t *ui_style_panel(void)        { return &st_panel; }
lv_style_t *ui_style_btn(void)          { return &st_btn; }
lv_style_t *ui_style_btn_pressed(void)  { return &st_btn_pr; }
lv_style_t *ui_style_btn_focused(void)  { return &st_btn_focus; }
lv_style_t *ui_style_tab_active(void)   { return &st_tab_active; }
lv_style_t *ui_style_bar(void)          { return &st_bar; }

/* ============================== 4. 控件封装 ==================================== */

/**
 * @brief 建一个面板容器
 * @param parent 父对象
 * @return 面板对象
 * @note  已关闭"可滚动"和滚动条 —— 面板只当背景/边框用，滚动交给专门的列表
 */
lv_obj_t *ui_panel(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_add_style(o, &st_panel, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    return o;
}

/**
 * @brief 建一个文字标签
 * @param parent 父对象
 * @param text   文字内容(可为 NULL，内部会当空串处理)
 * @param color  文字颜色，例如 UI_COL_TEXT / UI_COL_DIM / UI_COL_ACCENT
 * @note  字号统一用 LV_FONT_DEFAULT(本工程只编译了 montserrat_14，无中文字形，
 *        所以界面文字请用 ASCII 或 LV_SYMBOL_*)
 */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, lv_color_t color)
{
    lv_obj_t *o = lv_label_create(parent);
    lv_obj_set_style_text_font(o, LV_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(o, color, 0);
    lv_label_set_text(o, text ? text : "");
    return o;
}

/**
 * @brief 建一个"空按钮"：只有按钮样式(默认/按下/焦点三态)，没有文字
 * @return 按钮对象；调用者自己往里加 label(例如 AP 列表一行要放左右两段文字)
 * @note  三种状态样式一次挂好，所以任何用到它的地方都自动具备
 *        "按下变琥珀底 / 焦点变琥珀描边" 的反馈
 */
lv_obj_t *ui_btn_raw(lv_obj_t *parent)
{
    lv_obj_t *o = lv_btn_create(parent);
    lv_obj_add_style(o, &st_btn, 0);
    lv_obj_add_style(o, &st_btn_pr, LV_STATE_PRESSED);
    lv_obj_add_style(o, &st_btn_focus, LV_STATE_FOCUSED);
    lv_obj_set_style_pad_all(o, 2, 0);
    return o;
}

/**
 * @brief 取按钮里的文字控件(第 0 个子对象)
 * @note  lvgl_app_ui.c 刷新标签栏配色、ui_wifi.c 刷新选中行配色时用它
 */
lv_obj_t *ui_btn_label(lv_obj_t *btn)
{
    return lv_obj_get_child(btn, 0);
}

/**
 * @brief 建一个"带居中文字的按钮" —— 最常用的那种
 * @param parent 父对象
 * @param text   按钮文字(可用 LV_SYMBOL_xxx 打头，如 LV_SYMBOL_OK " CONN")
 * @return 按钮对象
 * @note  里面的 label 调了 lv_obj_remove_style_all()，让它没有自己的文字颜色，
 *        从而继承按钮样式 —— 见文件头注释里的说明。
 */
lv_obj_t *ui_btn(lv_obj_t *parent, const char *text)
{
    lv_obj_t *o  = ui_btn_raw(parent);
    lv_obj_t *lb = lv_label_create(o);

    lv_obj_remove_style_all(lb);                        /* 让文字颜色从按钮继承 */
    lv_obj_set_style_text_font(lb, LV_FONT_DEFAULT, 0); /* 字体还是要显式给 */
    lv_label_set_text(lb, text ? text : "");
    lv_obj_center(lb);
    return o;
}
/* ============================== 5. 中文字体 ====================================
 * 默认字体只用于普通 English/符号；中文控件使用 SimSun 16 CJK。
 * 该字体已经由 CONFIG_LV_FONT_SIMSUN_16_CJK=y 编进固件。
 * ============================================================================== */
const lv_font_t *ui_font_cn(void)
{
#if LV_FONT_SIMSUN_16_CJK
    return &lv_font_simsun_16_cjk;
#else
    return LV_FONT_DEFAULT;
#endif
}

void ui_obj_use_cn_font(lv_obj_t *obj)
{
    if (obj != NULL) {
        lv_obj_set_style_text_font(obj, ui_font_cn(), 0);
    }
}

lv_obj_t *ui_label_cn(lv_obj_t *parent, const char *text, lv_color_t color)
{
    lv_obj_t *o = ui_label(parent, text, color);
    ui_obj_use_cn_font(o);
    return o;
}

lv_obj_t *ui_btn_cn(lv_obj_t *parent, const char *text)
{
    lv_obj_t *o = ui_btn(parent, text);
    ui_obj_use_cn_font(ui_btn_label(o));
    return o;
}
