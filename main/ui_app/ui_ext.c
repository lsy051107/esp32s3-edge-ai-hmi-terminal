/**
 ****************************************************************************************************
 * @file        ui_ext.c
 * @brief       芯片内部温度页：实时数值 + 折线趋势
 *
 * ------------------------------------------------------------------------------------------------
 * 【本页结构】页面内容区 320x168，面板 312x152(pad 8 -> 内区 296x136)
 *
 *      ┌──────────────────────────────────────┐
 *      │ CHIP TEMP:  45.3 C                   │ 标题+数值(20px)
 *      │ ┌──────────────────────────────────┐ │
 *      │ │        折线图 296 x 108          │ │
 *      │ └──────────────────────────────────┘ │
 *      └──────────────────────────────────────┘
 *
 * 【生命周期约定(★本页最容易踩的坑★)】
 *      框架切页时会把本页控件全部删除(省内存)，而本页用 static 变量存着控件指针，
 *      所以：
 *        · on_hide() 里必须把 s_label / s_chart / s_ser_temp 全部置 NULL —— 否则它们就是
 *          野指针，而 temp_timer_cb 还在每 2 秒往上面写字 -> 崩 -> 重启！
 *        · 所有用到这些指针的地方(定时器回调)都要先判 NULL。
 *      定时器只在 ui_ext_page_init() 里创建一次(属于全局，不属于页面)，一直跑着没关系。
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#include "ui_ext.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_terminal.h"
#include "temp_sensor.h"        /* BSP/TEMP_SENSOR：temp_sensor_init() / internal_temp_read() */

#define TAG "TEMP"

/* ------------------------------ 可调参数 ------------------------------ */
#define TEMP_POINT_NUM      30          /* 折线图显示多少个点 */
#define TEMP_UPDATE_MS      2000        /* 多少毫秒采一次温度 */
#define TEMP_RANGE_MAX      1000        /* Y 轴量程(值是 温度x10，所以这里是 0~100.0 ℃) */
#define TEMP_INVALID        (-999)      /* 采样失败时的返回值(temp_sensor.c 里约定) */

/* ------------------------------ 控件(切页会被删除，见 on_hide) ------------------------------ */
static lv_obj_t           *s_label;         /* "CHIP TEMP: 45.3 C" */
static lv_obj_t           *s_chart;         /* 折线图 */
static lv_chart_series_t  *s_ser_temp;      /* 折线图的温度序列(随图表一起被释放) */

/* ============================================================================
 *  1. 采一次温度并刷新界面
 * ========================================================================== */
/**
 * @brief 读一次内部温度并更新 数值 + 折线
 * @note  调用者必须先确认控件指针有效(页面没被销毁)
 */
static void temp_refresh_once(void)
{
    if (s_label == NULL || s_chart == NULL || s_ser_temp == NULL) {
        return;                                     /* 页面不在(已被销毁)：什么都不做 */
    }

    float temp = internal_temp_read();
    if (temp == TEMP_INVALID) {
        lv_label_set_text(s_label, "CHIP TEMP: --.- C");
        return;
    }

    /* ① 数字：一位小数 */
    lv_label_set_text_fmt(s_label, "CHIP TEMP: %.1f C", temp);

    /* ② 曲线：值 x10 存进去(整数)，配合 Y 轴量程 0~100.0℃ */
    lv_chart_set_next_value(s_chart, s_ser_temp, (lv_coord_t)(temp * 10));
}

/** 定时器回调：每 TEMP_UPDATE_MS 采一次；页面不在时直接返回(指针为 NULL) */
static void temp_timer_cb(lv_timer_t *t)
{
    (void)t;
    temp_refresh_once();
}

/* ============================================================================
 *  2. 页面内容
 * ========================================================================== */
/**
 * @brief 创建页面内容
 * @param parent 框架给的"页面内容区"(320x168)
 * @return 页面根对象
 */
static lv_obj_t *ext_create(lv_obj_t *parent)
{
    /* ---- 页面根：铺满内容区、透明、不滚动 ---- */
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_size(root, UI_PAGE_W, UI_PAGE_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_radius(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);

    /* ---- 面板：内区 296 x 136 ---- */
    lv_obj_t *panel = ui_panel(root);
    lv_obj_set_size(panel, UI_PAGE_W - 8, UI_PAGE_H - 8);
    lv_obj_set_pos(panel, 4, 4);
    lv_obj_set_style_pad_all(panel, 8, 0);

    /* ---- 第 1 行：标题 + 数值(整行宽 296、高 20) ---- */
    s_label = ui_label(panel, "CHIP TEMP: --.- C", UI_COL_ACCENT);
    lv_obj_set_size(s_label, LV_PCT(100), 20);
    lv_obj_set_pos(s_label, 0, 0);

    /* ---- 第 2 行：折线图(296 x 108，正好放得下面板内区) ---- */
    s_chart = lv_chart_create(panel);
    lv_obj_set_size(s_chart, LV_PCT(100), 108);
    lv_obj_set_pos(s_chart, 0, 24);                     /* 坐标相对 panel 内区 */

    /* 图表用工业深色底 + 细边框，和整体风格一致 */
    lv_obj_set_style_bg_color(s_chart, UI_COL_TERM_BG, 0);
    lv_obj_set_style_border_color(s_chart, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(s_chart, 1, 0);
    lv_obj_set_style_radius(s_chart, 3, 0);

    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_chart, TEMP_POINT_NUM);
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, TEMP_RANGE_MAX);   /* 0~100.0℃ */
    lv_chart_set_update_mode(s_chart, LV_CHART_UPDATE_MODE_SHIFT);             /* 新点从右边进，旧点左移 */

    /* 温度序列 */
    s_ser_temp = lv_chart_add_series(s_chart, lv_palette_main(LV_PALETTE_RED),
                                     LV_CHART_AXIS_PRIMARY_Y);

    /* 先用 0 把整条线铺满，避免刚进页面时曲线形状奇怪 */
    for (int i = 0; i < TEMP_POINT_NUM; i++) {
        lv_chart_set_next_value(s_chart, s_ser_temp, 0);
    }

    return root;
}

/* ============================================================================
 *  3. 页面回调
 * ========================================================================== */
/** 切到本页：立刻采一次，别让用户看到一个空页面 */
static void ext_on_show(void)
{
    temp_refresh_once();
}

/**
 * @brief ★本页即将被销毁★：静态控件指针全部置 NULL
 * @note  这是本页"切走就重启"的根因所在 —— 不清 NULL 的话，
 *        temp_timer_cb 会继续往已删除的 label/chart 上写字(野指针)。
 */
static void ext_on_hide(void)
{
    s_label    = NULL;
    s_chart    = NULL;
    s_ser_temp = NULL;
}

/* ============================================================================
 *  4. 页面描述 + 注册
 * ========================================================================== */
static const ui_page_t s_ext_page = {
    .name    = "TEMP",          /* 标签栏显示名 */
    .create  = ext_create,
    .on_show = ext_on_show,
    .on_hide = ext_on_hide,     /* ★必须★ 清理静态指针 */
    .on_key  = NULL,            /* ↑/↓ 用默认的"在焦点控件之间移动" */
};

void ui_ext_page_init(void)
{
    ui_page_register(&s_ext_page);

    /* 温度采样定时器：全局只创建一次(它不属于页面，切页不销毁) */
    lv_timer_create(temp_timer_cb, TEMP_UPDATE_MS, NULL);
}