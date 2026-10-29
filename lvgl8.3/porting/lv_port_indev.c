/**
 * @file lv_port_indev_templ.c
 *
 */

/*Copy this file as "lv_port_indev.c" and set this value to "1" to enable content*/
#if 1

/*********************
 *      INCLUDES
 *********************/
#include "lv_port_indev.h"
#include "lvgl/lvgl.h"

/* ---- 新增：按键(kepad)实现需要的头文件 ---- */
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "key.h"        /* BOOT_GPIO_PIN / key_init() */
#include "xl9555.h"     /* KEY0_IO ~ KEY3_IO / xl9555_read_byte() */

/*********************
 *      DEFINES
 *********************/

/**********************
 *      TYPEDEFS
 **********************/

/**********************
 *  STATIC PROTOTYPES
 **********************/

static void touchpad_init(void);
static void touchpad_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data);
static bool touchpad_is_pressed(void);
static void touchpad_get_xy(lv_coord_t * x, lv_coord_t * y);

static void mouse_init(void);
static void mouse_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data);
static bool mouse_is_pressed(void);
static void mouse_get_xy(lv_coord_t * x, lv_coord_t * y);

static void keypad_init(void);
static void keypad_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data);
static uint32_t keypad_get_key(void);
/* ---- 新增：按键读取/消抖辅助 ---- */
static uint32_t keypad_get_key_raw(void);
static uint32_t keypad_get_key_stable(void);

static void encoder_init(void);
static void encoder_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data);
static void encoder_handler(void);

static void button_init(void);
static void button_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data);
static int8_t button_get_pressed_id(void);
static bool button_is_pressed(uint8_t id);

/**********************
 *  STATIC VARIABLES
 **********************/
lv_indev_t * indev_touchpad;
lv_indev_t * indev_mouse;
lv_indev_t * indev_keypad;
lv_indev_t * indev_encoder;
lv_indev_t * indev_button;

static int32_t encoder_diff;
static lv_indev_state_t encoder_state;

/**********************
 *      MACROS
 **********************/

/* ---- 新增：按键相关配置 ---- */
#define KEYPAD_STABLE_TIMES     2       /* 连续采样一致次数(配合 LVGL 30ms 读取周期消抖) */

/* XL9555 KEY0~KEY3 + BOOT 的原始键值(与下面 keypad_read() 的 switch 对应) */
#define KEYPAD_VAL_NONE         0
#define KEYPAD_VAL_KEY0         1       /* KEY0 -> 右 */
#define KEYPAD_VAL_KEY1         2       /* KEY1 -> 下 */
#define KEYPAD_VAL_KEY2         3       /* KEY2 -> 左 */
#define KEYPAD_VAL_KEY3         4       /* KEY3 -> 上 */
#define KEYPAD_VAL_BOOT         5       /* BOOT -> 确定 */

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void lv_port_indev_init(void)
{
    /**
     * Here you will find example implementation of input devices supported by LittelvGL:
     *  - Touchpad
     *  - Mouse (with cursor support)
     *  - Keypad (supports GUI usage only with key)
     *  - Encoder (supports GUI usage only with: left, right, push)
     *  - Button (external buttons to press points on the screen)
     *
     *  The `..._read()` function are only examples.
     *  You should shape them according to your hardware
     */

    static lv_indev_drv_t indev_drv;

    /*------------------
     * Touchpad
     * -----------------*/

    /*Initialize your touchpad if you have*/
    touchpad_init();

    /*Register a touchpad input device*/
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = touchpad_read;
    indev_touchpad = lv_indev_drv_register(&indev_drv);

    /*------------------
     * Mouse
     * -----------------*/

    /*Initialize your mouse if you have*/
    mouse_init();

    /*Register a mouse input device*/
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = mouse_read;
    indev_mouse = lv_indev_drv_register(&indev_drv);

    /*Set cursor. For simplicity set a HOME symbol now.*/
    lv_obj_t * mouse_cursor = lv_img_create(lv_scr_act());
    lv_img_set_src(mouse_cursor, LV_SYMBOL_HOME);
    lv_indev_set_cursor(indev_mouse, mouse_cursor);
    /* ---- 新增：本板没有鼠标/触摸，光标会被画在 sys 层左下角常驻，
     *      所以这里加一行把它隐藏；以后真接了鼠标把这行删掉即可 ---- */
    lv_obj_add_flag(mouse_cursor, LV_OBJ_FLAG_HIDDEN);

    /*------------------
     * Keypad
     * -----------------*/

    /*Initialize your keypad or keyboard if you have*/
    keypad_init();

    /*Register a keypad input device*/
    /* ★注意★ LVGL 8.3 的 lv_indev_drv_register() 只保存 driver 的【指针】(不拷贝)，
     *   源码注释："Only pointer is saved, so the driver should be static or dynamically allocated."
     *   如果和上面 touchpad/mouse 共用同一个 indev_drv，后面 encoder/button 的注册会把
     *   type/read_cb 覆盖成 BUTTON/button_read，keypad 的 read_cb 就永远不会被调用
     *   (现象：按键完全没反应、连周期读日志都没有)。
     *   所以 keypad 必须用自己独立的一份驱动结构。 */
    static lv_indev_drv_t keypad_drv;
    lv_indev_drv_init(&keypad_drv);
    keypad_drv.type = LV_INDEV_TYPE_KEYPAD;
    keypad_drv.read_cb = keypad_read;
    indev_keypad = lv_indev_drv_register(&keypad_drv);

    /*Later you should create group(s) with `lv_group_t * group = lv_group_create()`,
     *add objects to the group with `lv_group_add_obj(group, obj)`
     *and assign this input device to group to navigate in it:
     *`lv_indev_set_group(indev_keypad, group);`*/

    /*------------------
     * Encoder
     * -----------------*/

    /*Initialize your encoder if you have*/
    encoder_init();

    /*Register a encoder input device*/
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_ENCODER;
    indev_drv.read_cb = encoder_read;
    indev_encoder = lv_indev_drv_register(&indev_drv);

    /*Later you should create group(s) with `lv_group_t * group = lv_group_create()`,
     *add objects to the group with `lv_group_add_obj(group, obj)`
     *and assign this input device to group to navigate in it:
     *`lv_indev_set_group(indev_encoder, group);`*/

    /*------------------
     * Button
     * -----------------*/

    /*Initialize your button if you have*/
    button_init();

    /*Register a button input device*/
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_BUTTON;
    indev_drv.read_cb = button_read;
    indev_button = lv_indev_drv_register(&indev_drv);

    /*Assign buttons to points on the screen*/
    static const lv_point_t btn_points[2] = {
            {10, 10},   /*Button 0 -> x:10; y:10*/
            {40, 100},  /*Button 1 -> x:40; y:100*/
    };
    lv_indev_set_button_points(indev_button, btn_points);
}

/* ---- 新增：给界面层取按键设备句柄(用于 lv_indev_set_group 绑定按键组) ---- */
lv_indev_t * lv_port_indev_get_keypad(void)
{
    return indev_keypad;
}

/*------------------
 * Touchpad
 * -----------------*/

/*Initialize your touchpad*/
static void touchpad_init(void)
{
    /*Your code comes here*/
}

/*Will be called by the library to read the touchpad*/
static void touchpad_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data)
{
    static lv_coord_t last_x = 0;
    static lv_coord_t last_y = 0;

    /*Save the pressed coordinates and the state*/
    if(touchpad_is_pressed()) {
        touchpad_get_xy(&last_x, &last_y);
        data->state = LV_INDEV_STATE_PR;
    }
    else {
        data->state = LV_INDEV_STATE_REL;
    }

    /*Set the last pressed coordinates*/
    data->point.x = last_x;
    data->point.y = last_y;
}

/*Return true is the touchpad is pressed*/
static bool touchpad_is_pressed(void)
{
    /*Your code comes here*/

    return false;
}

/*Get the x and y coordinates if the touchpad is pressed*/
static void touchpad_get_xy(lv_coord_t * x, lv_coord_t * y)
{
    /*Your code comes here*/

    (*x) = 0;
    (*y) = 0;
}

/*------------------
 * Mouse
 * -----------------*/

/*Initialize your mouse*/
static void mouse_init(void)
{
    /*Your code comes here*/
}

/*Will be called by the library to read the mouse*/
static void mouse_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data)
{
    /*Get the current x and y coordinates*/
    mouse_get_xy(&data->point.x, &data->point.y);

    /*Get whether the mouse button is pressed or released*/
    if(mouse_is_pressed()) {
        data->state = LV_INDEV_STATE_PR;
    }
    else {
        data->state = LV_INDEV_STATE_REL;
    }
}

/*Return true is the mouse button is pressed*/
static bool mouse_is_pressed(void)
{
    /*Your code comes here*/

    return false;
}

/*Get the x and y coordinates if the mouse is pressed*/
static void mouse_get_xy(lv_coord_t * x, lv_coord_t * y)
{
    /*Your code comes here*/

    (*x) = 0;
    (*y) = 0;
}

/*------------------
 * Keypad
 * -----------------*/

/*Initialize your keypad*/
static void keypad_init(void)
{
    /* BOOT 键在 GPIO0 上：配置成上拉输入 */
    key_init();

}

/*Will be called by the library to read the mouse*/
static void keypad_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data)
{
    static uint32_t last_key = 0;

    /*Get the current x and y coordinates*/
    mouse_get_xy(&data->point.x, &data->point.y);

    /*Get whether the a key is pressed and save the pressed key*/
    uint32_t act_key = keypad_get_key();
    if(act_key != 0) {
        data->state = LV_INDEV_STATE_PR;

        /*Translate the keys to LVGL control characters according to your key definitions*/
        switch(act_key) {
            case KEYPAD_VAL_KEY0:                   /* KEY0(key0) -> 右 */
                act_key = LV_KEY_RIGHT;
                break;
            case KEYPAD_VAL_KEY1:                   /* KEY1(key1) -> 下 */
                act_key = LV_KEY_DOWN;
                break;
            case KEYPAD_VAL_KEY2:                   /* KEY2(key2) -> 左 */
                act_key = LV_KEY_LEFT;
                break;
            case KEYPAD_VAL_KEY3:                   /* KEY3(key3) -> 上 */
                act_key = LV_KEY_UP;
                break;
            case KEYPAD_VAL_BOOT:                   /* BOOT -> 确定 */
                act_key = LV_KEY_ENTER;
                break;
        }

        last_key = act_key;
    }
    else {
        data->state = LV_INDEV_STATE_REL;
    }

    data->key = last_key;
}

/*Get the currently being pressed key.  0 if no key is pressed*/
static uint32_t keypad_get_key(void)
{
    /* 新增实现：XL9555 KEY0~KEY3 + BOOT(GPIO0)，非阻塞软件消抖后返回键值。
     * 注意本函数跑在 LVGL 任务里，不能用 vTaskDelay()。 */
    return keypad_get_key_stable();
}

/* ---- 新增：读一次 XL9555(P0/P1) + BOOT，返回原始键值 ---- */
static uint32_t keypad_get_key_raw(void)
{
    uint8_t  r_data[2] = {0};
    uint16_t io = 0;
    esp_err_t err;

    /* 一次 I2C 读回 XL9555 的 P0/P1 两个输入端口 */
    err = xl9555_read_byte(r_data, 2);
    if(err == ESP_OK) {
        io = ((uint16_t)r_data[1] << 8) | r_data[0];
    }


    if(err != ESP_OK) {
        return KEYPAD_VAL_NONE;
    }

    /* KEY0~KEY3 按下时对应 IO 为低电平 */
    if((io & KEY0_IO) == 0) return KEYPAD_VAL_KEY0;
    if((io & KEY1_IO) == 0) return KEYPAD_VAL_KEY1;
    if((io & KEY2_IO) == 0) return KEYPAD_VAL_KEY2;
    if((io & KEY3_IO) == 0) return KEYPAD_VAL_KEY3;

    /* BOOT 键走 GPIO0 */
    if(gpio_get_level(BOOT_GPIO_PIN) == 0) return KEYPAD_VAL_BOOT;

    return KEYPAD_VAL_NONE;
}

/* ---- 新增：非阻塞消抖：连续 KEYPAD_STABLE_TIMES 次采样一致才认定 ---- */
static uint32_t keypad_get_key_stable(void)
{
    static uint32_t last_raw = KEYPAD_VAL_NONE;
    static uint32_t stable   = KEYPAD_VAL_NONE;
    static uint8_t  same_cnt = 0;

    uint32_t raw = keypad_get_key_raw();

    if(raw == last_raw) {
        if(same_cnt < KEYPAD_STABLE_TIMES) same_cnt++;
    }
    else {
        last_raw = raw;
        same_cnt = 0;
    }

    if(same_cnt >= (KEYPAD_STABLE_TIMES - 1)) {
        stable = last_raw;
    }
    return stable;
}

/*------------------
 * Encoder
 * -----------------*/

/*Initialize your keypad*/
static void encoder_init(void)
{
    /*Your code comes here*/
}

/*Will be called by the library to read the encoder*/
static void encoder_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data)
{

    data->enc_diff = encoder_diff;
    data->state = encoder_state;
}

/*Call this function in an interrupt to process encoder events (turn, press)*/
static void encoder_handler(void)
{
    /*Your code comes here*/

    encoder_diff += 0;
    encoder_state = LV_INDEV_STATE_REL;
}

/*------------------
 * Button
 * -----------------*/

/*Initialize your buttons*/
static void button_init(void)
{
    /*Your code comes here*/
}

/*Will be called by the library to read the button*/
static void button_read(lv_indev_drv_t * indev_drv, lv_indev_data_t * data)
{

    static uint8_t last_btn = 0;

    /*Get the pressed button's ID*/
    int8_t btn_act = button_get_pressed_id();

    if(btn_act >= 0) {
        data->state = LV_INDEV_STATE_PR;
        last_btn = btn_act;
    }
    else {
        data->state = LV_INDEV_STATE_REL;
    }

    /*Save the last pressed button's ID*/
    data->btn_id = last_btn;
}

/*Get ID  (0, 1, 2 ..) of the pressed button*/
static int8_t button_get_pressed_id(void)
{
    uint8_t i;

    /*Check to buttons see which is being pressed (assume there are 2 buttons)*/
    for(i = 0; i < 2; i++) {
        /*Return the pressed button's ID*/
        if(button_is_pressed(i)) {
            return i;
        }
    }

    /*No button pressed*/
    return -1;
}

/*Test if `id` button is pressed or not*/
static bool button_is_pressed(uint8_t id)
{

    /*Your code comes here*/

    return false;
}

#else /*Enable this file at the top*/

/*This dummy typedef exists purely to silence -Wpedantic.*/
typedef int keep_pedantic_happy;
#endif