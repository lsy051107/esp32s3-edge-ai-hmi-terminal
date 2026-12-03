/**
 ****************************************************************************************************
 * @file        ui_home.c
 * @brief       Minimal home page: LOCAL TIME + 本地 + 天气
 *
 * Only the city/weather area uses Chinese.  Other visible text is English, so the page stays
 * simple and does not depend on a large Chinese UI vocabulary.
 ****************************************************************************************************
 */

#include "ui_home.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "esp_log.h"
#include "xl9555.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define HOME_CARD_TIME_X     4
#define HOME_CARD_TIME_Y     4
#define HOME_CARD_TIME_W     150
#define HOME_CARD_TIME_H     120

#define HOME_CARD_CITY_X     158
#define HOME_CARD_CITY_Y     4
#define HOME_CARD_CITY_W     158
#define HOME_CARD_CITY_H     120

static char s_time_text[16]      = "--:--";
static char s_date_text[32]      = "WAIT TIME SYNC";
static char s_city[32]           = "--";
static char s_condition[32]      = "WAIT WEATHER";
static int  s_temp_c             = 0;
static bool s_weather_valid      = false;
static time_t s_clock_epoch      = 0;
static bool   s_clock_valid      = false;
static lv_timer_t *s_clock_timer = NULL;

static lv_obj_t *s_root;
static lv_obj_t *s_time_lb;
static lv_obj_t *s_date_lb;
static lv_obj_t *s_city_lb;
static lv_obj_t *s_cond_lb;
static lv_obj_t *s_temp_lb;

static lv_obj_t *s_popup_mask =NULL;/* 弹窗：点击它就消失 */
static lv_timer_t *s_popup_timer =NULL;/*计时器，计算超时*/
static lv_timer_t *s_popup_enable_timer = NULL; /* 防连击使能定时器 */
static uint32_t s_popup_show_tick = 0;   /* ★ 记录弹窗弹出的时间戳，用于防连击 ★ */
static uint32_t s_last_key_tick = 0;     /* ★ 记录上次按键时间，用于底层防连击 ★ */

static bool s_popup_clickable = false;   /* ★ 标记弹窗是否允许被点击 ★ */


static ui_home_doorbell_cb_t s_doorbell_cb = NULL;

static lv_obj_t *home_make_card(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                                lv_coord_t w, lv_coord_t h)
{
    lv_obj_t *card = ui_panel(parent);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_pad_all(card, 0, 0);
    return card;
}

static void home_normalize_clock(const char *time_text, const char *date_text,
                                 char *time_out, size_t time_size,
                                 char *date_out, size_t date_size)
{
    const char *src_time = time_text ? time_text : "";
    const char *src_date = date_text ? date_text : "";
    char date_part[32] = {0};
    char time_part[32] = {0};
    const char *sep = strrchr(src_time, ' ');
    const char *tsep = strrchr(src_time, 'T');

    if (tsep != NULL && (sep == NULL || tsep > sep)) {
        sep = tsep;
    }

    if (sep != NULL && strchr(sep + 1, ':') != NULL) {
        size_t n = (size_t)(sep - src_time);
        if (n >= sizeof(date_part)) {
            n = sizeof(date_part) - 1;
        }
        memcpy(date_part, src_time, n);
        date_part[n] = 0;
        snprintf(time_part, sizeof(time_part), "%s", sep + 1);
    } else {
        snprintf(time_part, sizeof(time_part), "%s", src_time);
    }

    const char *date_src = src_date[0] ? src_date : date_part;
    int y = 0, m = 0, d = 0;
    if (strlen(date_src) == 8 && sscanf(date_src, "%4d%2d%2d", &y, &m, &d) == 3) {
        snprintf(date_out, date_size, "%04d-%02d-%02d", y, m, d);
    } else {
        snprintf(date_out, date_size, "%s", date_src);
    }
    snprintf(time_out, time_size, "%s", time_part);
}

static void home_refresh_clock(void);

static void home_clock_tick_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!s_clock_valid) {
        return;
    }

    s_clock_epoch++;
    struct tm tm_now = {0};
    if (localtime_r(&s_clock_epoch, &tm_now) == NULL) {
        return;
    }

    snprintf(s_time_text, sizeof(s_time_text), "%02d:%02d:%02d",
             tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
    strftime(s_date_text, sizeof(s_date_text), "%Y-%m-%d", &tm_now);
    home_refresh_clock();
}

static bool home_parse_clock(const char *time_text, const char *date_text,
                             struct tm *tm_out)
{
    int year = 0, month = 0, day = 0;
    int hour = 0, minute = 0, second = 0;

    if (time_text == NULL || date_text == NULL) {
        return false;
    }
    if (sscanf(date_text, "%d-%d-%d", &year, &month, &day) != 3) {
        return false;
    }
    if (sscanf(time_text, "%d:%d:%d", &hour, &minute, &second) < 2) {
        return false;
    }
    if (year < 2000 || month < 1 || month > 12 || day < 1 || day > 31) {
        return false;
    }

    *tm_out = (struct tm){0};
    tm_out->tm_year  = year - 1900;
    tm_out->tm_mon   = month - 1;
    tm_out->tm_mday  = day;
    tm_out->tm_hour  = hour;
    tm_out->tm_min   = minute;
    tm_out->tm_sec   = second;
    tm_out->tm_isdst = -1;
    return true;
}


static void home_refresh_clock(void)
{
    if (s_time_lb == NULL) {
        return;
    }

    lv_label_set_text(s_time_lb, s_time_text[0] ? s_time_text : "--:--");
    lv_label_set_text(s_date_lb, s_date_text[0] ? s_date_text : "WAIT TIME SYNC");
}

static void home_refresh_weather(void)
{
    if (s_city_lb == NULL) {
        return;
    }

    lv_label_set_text(s_city_lb, s_city[0] ? s_city : "--");
    lv_label_set_text(s_cond_lb, s_condition[0] ? s_condition : "WAIT WEATHER");

    if (s_weather_valid) {
        lv_label_set_text_fmt(s_temp_lb, "%d C", s_temp_c);
    } else {
        lv_label_set_text(s_temp_lb, "-- C");
    }
}

/* Switch after the key event is fully processed. */
static void home_open_camera_async(void *arg)
{
    (void)arg;

    int32_t idx = ui_page_find("camera");
    if (idx >= 0 && (uint32_t)idx != ui_page_current()) {
        ui_page_switch_to((uint32_t)idx);
    }
}

static lv_obj_t *home_create(lv_obj_t *parent)
{
    s_root = lv_obj_create(parent);
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_root, 0, 0);
    lv_obj_set_style_radius(s_root, 0, 0);
    lv_obj_set_style_pad_all(s_root, 0, 0);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(s_root, LV_SCROLLBAR_MODE_OFF);

    /* ---------------- LEFT: time ---------------- */
    lv_obj_t *time_card = home_make_card(s_root,
                                         HOME_CARD_TIME_X, HOME_CARD_TIME_Y,
                                         HOME_CARD_TIME_W, HOME_CARD_TIME_H);

    lv_obj_t *time_title = ui_label(time_card, "LOCAL TIME", UI_COL_DIM);
    lv_obj_set_pos(time_title, 8, 8);

    s_time_lb = ui_label(time_card, s_time_text, UI_COL_ACCENT);
    lv_obj_set_pos(s_time_lb, 8, 36);
    lv_obj_set_style_text_letter_space(s_time_lb, 2, 0);

    s_date_lb = ui_label(time_card, s_date_text, UI_COL_DIM);
    lv_obj_set_pos(s_date_lb, 8, 68);

    /* ---------------- RIGHT: Chinese city + weather ---------------- */
    lv_obj_t *city_card = home_make_card(s_root,
                                          HOME_CARD_CITY_X, HOME_CARD_CITY_Y,
                                          HOME_CARD_CITY_W, HOME_CARD_CITY_H);

    lv_obj_t *city_title = ui_label_cn(city_card, "本地", UI_COL_DIM);
    lv_obj_set_pos(city_title, 8, 8);

    s_city_lb = ui_label_cn(city_card, s_city, UI_COL_ACCENT2);
    lv_obj_set_pos(s_city_lb, 8, 32);
    lv_obj_set_width(s_city_lb, 140);
    lv_label_set_long_mode(s_city_lb, LV_LABEL_LONG_DOT);

    lv_obj_t *weather_title = ui_label_cn(city_card, "天气", UI_COL_DIM);
    lv_obj_set_pos(weather_title, 8, 64);

    s_cond_lb = ui_label_cn(city_card, s_condition, UI_COL_TEXT);
    lv_obj_set_pos(s_cond_lb, 8, 86);
    lv_obj_set_width(s_cond_lb, 90);
    lv_label_set_long_mode(s_cond_lb, LV_LABEL_LONG_DOT);

    s_temp_lb = ui_label_cn(city_card, "-- C", UI_COL_ACCENT);
    lv_obj_set_pos(s_temp_lb, 104, 86);

    home_refresh_clock();
    home_refresh_weather();
    return s_root;
}

static void home_on_show(void)
{
    home_refresh_clock();
    home_refresh_weather();

    /* BOOT is handled as the doorbell key while the home page has focus. */
    lv_group_t *group = ui_input_group();
    if (group != NULL && s_root != NULL) {
        lv_group_focus_obj(s_root);
    }
}

static bool home_on_key(uint32_t key)
{

   uint32_t now_tick = lv_tick_get();

    if (s_popup_mask != NULL) {
        if (key == LV_KEY_LEFT || key == LV_KEY_RIGHT || key == LV_KEY_UP || key == LV_KEY_DOWN) {
            return true; // 吃掉按键，框架就不会去切页了
        }
        
    if (key == LV_KEY_ENTER) {
        if(now_tick -s_last_key_tick < 500) {
            return true; /* 防止连续按两次 */
        }

       
        }
         return false; // 放行 ENTER，让按键去触发按钮的“点击”事件
    }

    if (key == LV_KEY_ENTER) {
        if(now_tick -s_last_key_tick < 500) {
            return true; /* 防止连续按两次 */
        }
        


        lv_group_t *group = ui_input_group();
        if (group != NULL && lv_group_get_focused(group) == s_root) {
            s_last_key_tick = now_tick;
            ui_home_doorbell_event();
            return true;
        }
    }
    return false;
}
/* ★ 统一清理弹窗资源，防止野指针 ★ */
static void cleanup_popup(void)
{
    if (s_popup_enable_timer) {
        lv_timer_del(s_popup_enable_timer);
        s_popup_enable_timer = NULL;
    }
    if (s_popup_timer) {
        lv_timer_del(s_popup_timer);
        s_popup_timer = NULL;
    }
    if (s_popup_mask) {
        lv_obj_del(s_popup_mask);
        s_popup_mask = NULL;
    }
    s_popup_clickable = false;
}
static void home_on_hide(void)
{
    s_root = NULL;
    s_time_lb = NULL;
    s_date_lb = NULL;
    s_city_lb = NULL;
    s_cond_lb = NULL;
    s_temp_lb = NULL;
    cleanup_popup();
}

static const ui_page_t s_home_page = {
    .name    = "HOME",
    .title   = NULL,
    .create  = home_create,
    .on_show = home_on_show,
    .on_hide = home_on_hide,
    .on_key  = home_on_key,
};

void ui_home_init(void)
{
    ui_page_register(&s_home_page);

    /* API time is China local time; keep the local tick in the same zone. */
    setenv("TZ", "CST-8", 1);
    tzset();

    if (s_clock_timer == NULL) {
        s_clock_timer = lv_timer_create(home_clock_tick_cb, 1000, NULL);
    }
}

void ui_home_set_clock(const char *time_text, const char *date_text)
{
    char time_buf[24] = {0};
    char date_buf[32] = {0};

    home_normalize_clock(time_text, date_text,
                         time_buf, sizeof(time_buf),
                         date_buf, sizeof(date_buf));

    snprintf(s_time_text, sizeof(s_time_text), "%.15s", time_buf);
    snprintf(s_date_text, sizeof(s_date_text), "%s", date_buf);

    struct tm tm_base = {0};
    if (home_parse_clock(time_buf, date_buf, &tm_base)) {
        time_t epoch = mktime(&tm_base);
        if (epoch != (time_t)-1) {
            s_clock_epoch = epoch;
            s_clock_valid = true;
        }
    }

    home_refresh_clock();
}

void ui_home_set_weather(const char *city, const char *condition, int temp_c, int humidity)
{

    
    if (city != NULL) {
        snprintf(s_city, sizeof(s_city), "%s", city);
    }
    if (condition != NULL) {
        snprintf(s_condition, sizeof(s_condition), "%s", condition);
    }

    (void)humidity;
    s_temp_c = temp_c;
    s_weather_valid = true;
    home_refresh_weather();
}

void ui_home_set_link(bool wifi_ok, bool mqtt_ok, bool ws_ok)
{
    /* Reserved for later dashboard extensions. */
    (void)wifi_ok;
    (void)mqtt_ok;
    (void)ws_ok;
}

void ui_home_set_alert(const char *text, ui_home_level_t level)
{
    /* Reserved for later dashboard extensions. */
    (void)text;
    (void)level;
}

void ui_home_set_doorbell_cb(ui_home_doorbell_cb_t cb)
{
    s_doorbell_cb = cb;
}
/*弹窗点击查看，按钮的回调*/
static void popup_view_cb(lv_event_t *e)
{
    (void)e;

    if(!s_popup_clickable)
    {
        ESP_LOGI("home ti","门铃点击过快，忽略");
        return;
    }
   if (s_root != NULL) {
        lv_group_focus_obj(s_root);
    }

    cleanup_popup();

    home_open_camera_async(NULL);
}
static void s_popup_mask_timeout_cb(lv_timer_t *timer)
{
    (void)timer;
    ESP_LOGI("home ti","门铃超时，自动关闭");

    if (s_root != NULL) {/*先把焦点还给根对象*/
        lv_group_focus_obj(s_root);
    }

    
    cleanup_popup();

}

static void enable_btn_cb(lv_timer_t *t) {
    (void)t;
    s_popup_clickable = true;
    s_popup_enable_timer = NULL; // 这是个一次性定时器，执行完自动销毁
}



static void show_doorbell_event(void)
{
    if(s_popup_mask !=NULL)return;

    s_popup_clickable = false; // 初始为不可点击

    s_popup_mask =lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_popup_mask,LV_PCT(100),LV_PCT(100));
    lv_obj_set_style_bg_color(s_popup_mask,lv_color_black(),0);
    lv_obj_set_style_bg_opa(s_popup_mask,LV_OPA_50,0);
    lv_obj_clear_flag(s_popup_mask,LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *panel =lv_obj_create(s_popup_mask);
    lv_obj_set_size(panel ,240,120);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel,UI_COL_PANEL,0);
    lv_obj_set_style_border_color(panel,UI_COL_ACCENT,0);
   

    lv_obj_t *icon = lv_label_create(panel);
    lv_label_set_text(icon,LV_SYMBOL_EYE_OPEN);
    lv_obj_set_style_text_color(icon,UI_COL_ACCENT,0);
    lv_obj_set_style_text_opa(icon,LV_OPA_100,0);

    lv_obj_t *label =ui_label_cn(panel,"门铃按下了",UI_COL_ACCENT);
    lv_obj_align(label ,LV_ALIGN_CENTER,0,20);

    lv_obj_t *btn =ui_btn_cn(panel ,"查看画面");
    lv_obj_set_size(btn,100,32);
    lv_obj_align(btn ,LV_ALIGN_BOTTOM_MID,0,-8);
    lv_obj_add_event_cb(btn,popup_view_cb,LV_EVENT_CLICKED,NULL);


    ui_focus_add(btn);
   // ★ 核心改进：立刻禁用按钮，并让焦点落在它身上 ★

    lv_group_focus_obj(btn); 

    // ★ 创建一个 400ms 的单次定时器，到点后启用按钮 ★
  // 7. 500ms 后允许点击（防连击）
    s_popup_enable_timer = lv_timer_create(enable_btn_cb, 500, NULL);
    lv_timer_set_repeat_count(s_popup_enable_timer, 1);

    // 8. 15秒超时关闭
    s_popup_timer = lv_timer_create(s_popup_mask_timeout_cb, 15000, NULL);
    lv_timer_set_repeat_count(s_popup_timer, 1);

    

}



void ui_home_doorbell_event(void)
{
    if (s_doorbell_cb != NULL) {
        s_doorbell_cb();
    }

   show_doorbell_event();
}
