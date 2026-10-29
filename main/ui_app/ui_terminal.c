/**
 ****************************************************************************************************
 * @file        ui_terminal.c
 * @brief       终端页实现：环形行缓冲 + LVGL recolor 着色 + 可滚动日志区
 *
 * ------------------------------------------------------------------------------------------------
 * 【数据流】
 *      ui_terminal_log()
 *           │ ① 把 "%s" 参数格式化成一句纯文本
 *           │ ② 按等级选颜色，拼成 LVGL recolor 语法的一行
 *           │ ③ term_push()   压进环形缓冲
 *           │ ④ term_render() 把环形缓冲拼成整段文本 → 喂给 label → 自动滚到底
 *           ▼
 *      屏幕上的日志区
 *
 * 【为什么要用"环形缓冲"】
 *      LVGL 的 label 文字是整段复制的，日志无限增长会吃光内存，所以只保留最近 N 行：
 *      s_lines[] 是个环，s_head 指向下一个写入位置，s_cnt 记录有效行数。
 *          写入：  s_lines[s_head] = 新行; s_head = (s_head+1) % N; s_cnt 最多 N
 *          读取：  从 start = (s_head - s_cnt + N) % N 开始，按顺序取 s_cnt 行
 *
 * 【为什么 recolor 那一行的字段都限了长度】
 *      snprintf 的目标是固定大小数组，如果 tag/正文长度不定，编译器会报
 *      -Werror=format-truncation。用 "%.7s"/"%.30s" 明确告诉它最大长度即可。
 *
 * 【页面生命周期约定】
 *      框架切页时会把本页控件全部删掉(省内存)，所以：
 *        · on_hide() 里必须把 s_view/s_text/s_caret 置 NULL；
 *        · 定时器(光标闪烁)和 term_render() 里都要先判 NULL，否则就是野指针。
 * ------------------------------------------------------------------------------------------------
 ****************************************************************************************************
 */

#include "ui_terminal.h"
#include "ui_page.h"
#include "ui_theme.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ============================== 1. 可调配置 ==================================== */
#define TERM_MAX_LINES      24                  /* 最多保留多少行(内存吃紧可继续调小) */
#define TERM_LINE_LEN       80                  /* 单行最大字符数(含颜色标记) */
#define TERM_LOG_H          (UI_PAGE_H - 42)    /* 日志区高度：168-42 = 126 */
#define TERM_CMD_H          30                  /* 命令行区高度 */
#define TERM_SCROLL_STEP    18                  /* ↑/↓ 每次滚动多少像素 */
#define TERM_CARET_MS       500                 /* 光标闪烁周期(毫秒) */

/* ============================== 2. 静态数据 ==================================== */

/* ---- 环形行缓冲 ---- */
static char s_lines[TERM_MAX_LINES][TERM_LINE_LEN];             /* 每行(含颜色标记) */
static int  s_head;                                             /* 下一个写入位置 */
static int  s_cnt;                                              /* 当前有效行数 */
static char s_render[TERM_MAX_LINES * TERM_LINE_LEN];           /* 拼给 label 的整段文本 */

/* ---- 控件(页面被销毁后会被置 NULL，用前必须判空) ---- */
static lv_obj_t *s_view;                                        /* 日志滚动区 */
static lv_obj_t *s_text;                                        /* 日志文本(label) */
static lv_obj_t *s_caret;                                       /* 命令行光标 */

/* ============================================================================
 *  [3] 内部：行缓冲操作
 * ========================================================================== */

/**
 * @brief 把一行压入环形缓冲
 * @param line 已拼好颜色标记的整行文本
 */
static void term_push(const char *line)
{
    snprintf(s_lines[s_head], TERM_LINE_LEN, "%s", line);

    s_head = (s_head + 1) % TERM_MAX_LINES;                     /* 环前进一格 */
    if (s_cnt < TERM_MAX_LINES) {
        s_cnt++;                                                /* 未写满前行数递增 */
    }
}

/**
 * @brief 把环形缓冲里的内容拼成一段文本显示出来
 * @note  页面还没创建(s_text == NULL)时只"攒着"不渲染 ——
 *        这样上电早期的日志也不会丢，切到终端页立刻能看到
 */
static void term_render(void)
{
    if (s_text == NULL) {
        return;
    }

    /* 最老的一行在环里的位置 */
    int start = (s_head - s_cnt + TERM_MAX_LINES) % TERM_MAX_LINES;
    size_t off = 0;
    s_render[0] = '\0';

    for (int i = 0; i < s_cnt; i++) {
        const char *l = s_lines[(start + i) % TERM_MAX_LINES];
        size_t left = sizeof(s_render) - off;
        int n = snprintf(s_render + off, left, "%s\n", l);

        if (n <= 0 || (size_t)n >= left) {                       /* 放不下了就停 */
            break;
        }
        off += (size_t)n;
    }

    lv_label_set_text(s_text, s_render);
    lv_obj_scroll_to_y(s_view, LV_COORD_MAX, LV_ANIM_OFF);       /* 自动滚到最新一行 */
}

/* ============================================================================
 *  [4] 对外接口：打日志
 * ========================================================================== */

/**
 * @brief 打一行带等级的日志(带 毫秒时间戳 + 彩色 [TAG])
 * @param level 等级：决定 [TAG] 的颜色
 * @param tag   分类名(最多显示 8 个字符)
 * @param fmt   printf 风格格式串(正文最多 30 个字符，防止撑爆一行)
 */
void ui_terminal_log(ui_log_level_t level, const char *tag, const char *fmt, ...)
{
    char    msg[32];
    char    line[TERM_LINE_LEN];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    /* 等级 → 颜色(就是 LVGL recolor 里用的 "#RRGGBB") */
    const char *col;
    switch (level) {
        case UI_LOG_WARN: col = "#FFB020"; break;               /* 琥珀 */
        case UI_LOG_ERR:  col = "#E0525F"; break;               /* 红 */
        default:          col = "#27B6C9"; break;               /* 青(INFO) */
    }

    /* 拼成 LVGL recolor 语法："#RRGGBB 内容#" —— 时间戳灰、TAG 彩色、正文用默认色 */
    uint32_t ms = (uint32_t)lv_tick_get();
    snprintf(line, sizeof(line), "#7B8794[%u.%03u]# %.7s[%.8s]# %.30s",
             (unsigned)(ms / 1000), (unsigned)(ms % 1000),
             col, tag ? tag : "APP", msg);

    term_push(line);
    term_render();
}

/**
 * @brief 打一行 INFO 日志(最常用的接口)
 */
void ui_terminal_printf(const char *tag, const char *fmt, ...)
{
    char msg[32];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    ui_terminal_log(UI_LOG_INFO, tag, "%s", msg);
}

/**
 * @brief 清空终端(环形缓冲 + 显示)
 */
void ui_terminal_clear(void)
{
    s_head = 0;
    s_cnt  = 0;

    if (s_text) {
        lv_label_set_text(s_text, "");
    }
}

/* ============================================================================
 *  [5] 页面实现(由框架调用)
 * ========================================================================== */

/** 光标闪烁定时器回调：页面没显示时 s_caret 为 NULL，直接返回 */
static void term_caret_cb(lv_timer_t *t)
{
    static bool on = true;
    (void)t;

    if (s_caret == NULL) {
        return;
    }
    on = !on;
    lv_label_set_text(s_caret, on ? "_" : " ");
}

/**
 * @brief ↑/↓ 键处理：本页用来滚动日志
 * @note  ↑ 看更早的日志(内容往下走)，↓ 回来看最新的
 */
static bool term_on_key(uint32_t key)
{
    if (s_view == NULL) {
        return false;                       /* 页面不在：交回框架 */
    }

    if (key == LV_KEY_UP) {
        lv_obj_scroll_by_bounded(s_view, 0, -TERM_SCROLL_STEP, LV_ANIM_OFF);
        return true;                        /* 已处理：别再让框架移动焦点 */
    }
    if (key == LV_KEY_DOWN) {
        lv_obj_scroll_by_bounded(s_view, 0, TERM_SCROLL_STEP, LV_ANIM_OFF);
        return true;
    }
    return false;                           /* ←/→ 交回框架(切换页面) */
}

/** 切到本页时：重新渲染一次日志(并滚到最新) */
static void term_on_show(void)
{
    term_render();
}

/** ★本页即将被销毁★：把指向控件的静态指针全部置 NULL，防止野指针 */
static void term_on_hide(void)
{
    s_view  = NULL;
    s_text  = NULL;
    s_caret = NULL;
}

/**
 * @brief 建"日志区"(可滚动的深色框，里面放一个支持 recolor 的 label)
 * @param root 页面根
 */
static void term_make_log_view(lv_obj_t *root)
{
    s_view = lv_obj_create(root);
    lv_obj_add_style(s_view, ui_style_panel(), 0);              /* 借面板样式：边框+圆角 */
    lv_obj_set_style_bg_color(s_view, UI_COL_TERM_BG, 0);       /* 但底色换成本工程最深的终端底 */
    lv_obj_set_style_pad_all(s_view, 4, 0);
    lv_obj_set_size(s_view, UI_PAGE_W - 8, TERM_LOG_H);
    lv_obj_set_pos(s_view, 4, 4);

    lv_obj_add_flag(s_view, LV_OBJ_FLAG_SCROLLABLE);            /* 内容多了要能滚 */
    lv_obj_set_scroll_dir(s_view, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_view, LV_SCROLLBAR_MODE_AUTO);

    s_text = lv_label_create(s_view); 
    lv_obj_remove_style_all(s_text);                            /* 自己去设字体/颜色 */
    lv_obj_set_style_text_font(s_text, LV_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(s_text, UI_COL_TEXT, 0);
    lv_label_set_recolor(s_text, true);                         /* ★开启 "#RRGGBB ...#" 着色★ */
    lv_obj_set_width(s_text, LV_PCT(100));
    lv_label_set_long_mode(s_text, LV_LABEL_LONG_WRAP);         /* 一行太长就换行 */
}

/**
 * @brief 建"命令行区"(预留)
 * @param root 页面根
 * @note  现在是静态的 "> _  READY"。接命令解析时：把输入内容/执行结果
 *        用 ui_terminal_printf() 打到日志区，或在这里显示当前命令即可。
 */
static void term_make_cmd_row(lv_obj_t *root)
{
    lv_obj_t *cmd = lv_obj_create(root);
    lv_obj_add_style(cmd, ui_style_panel(), 0);
    lv_obj_set_size(cmd, UI_PAGE_W - 8, TERM_CMD_H);
    lv_obj_set_pos(cmd, 4, UI_PAGE_H - TERM_CMD_H - 4);

    lv_obj_t *prompt = ui_label(cmd, ">", UI_COL_ACCENT);
    lv_obj_align(prompt, LV_ALIGN_LEFT_MID, 0, 0);

    s_caret = ui_label(cmd, "_", UI_COL_ACCENT);               /* 光标(闪) */
    lv_obj_align(s_caret, LV_ALIGN_LEFT_MID, 12, 0);

    lv_obj_t *ready = ui_label(cmd, "READY", UI_COL_OK);
    lv_obj_align(ready, LV_ALIGN_RIGHT_MID, 0, 0);

    /* 命令行里的控件故意不加进焦点组：本页焦点保持在页面根上(方便 ↑/↓ 滚日志) */
}

/** 页面 create()：返回页面根对象 */
static lv_obj_t *term_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_size(root, UI_PAGE_W, UI_PAGE_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);            /* 页面根只当容器，不画底色 */
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_radius(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);

    term_make_log_view(root);       /* ① 日志区(上半) */
    term_make_cmd_row(root);        /* ② 命令行(底部) */

    return root;
}

/** 页面描述：框架靠它知道"叫什么、怎么建、切页时做什么" */
static const ui_page_t s_terminal_page = {
    .name    = "TERMINAL",
    .create  = term_create,
    .on_show = term_on_show,
    .on_hide = term_on_hide,
    .on_key  = term_on_key,     /* 上/下键滚动日志(不走默认的焦点移动) */
};

/**
 * @brief 注册终端页 + 起光标闪烁定时器 + 打一行开机日志
 * @note  这里打的日志在页面还没创建时只会被缓存，切到终端页才显示 —— 正常现象
 */
void ui_terminal_page_init(void)
{
    ui_page_register(&s_terminal_page);

    lv_timer_create(term_caret_cb, TERM_CARET_MS, NULL);

    ui_terminal_log(UI_LOG_INFO, "SYS", "terminal initialised");
}