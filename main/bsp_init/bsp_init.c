/**
 ****************************************************************************************************
 * @file        bsp_init.c
 * @brief       板级 / 系统初始化实现
 ****************************************************************************************************
 */

#include "bsp_init.h"

#include "esp_err.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "iic.h"
#include "spi.h"
#include "xl9555.h"
#include "lcd.h"
#include "wifi_scan.h"
#include "temp_sensor.h"
#include "led.h"
#include "wifi_camera_websocket.h"

#include "lvgl/lvgl.h"
#include "porting/lv_port_disp.h"
#include "porting/lv_port_indev.h"      /* 按键设备：已填在 porting 层的 keypad 段里 */

#define TAG "BSP_INIT"
i2c_obj_t master_i2c0;     /* IIC0 句柄，供 XL9555 等 I2C 设备共用 */

/**
 * @brief 板级驱动初始化
 */
void bsp_init(void)
{
    /* ① SPI2 总线（LCD 走 SPI） */
    led_init();
    spi2_init();

    /* ② I2C0：必须先把驱动装好 —— 板上的 XL9555 / EEPROM 都挂在 I2C0 上 */
    master_i2c0 = iic_init(I2C_NUM_0);

    /* ③ XL9555 IO 扩展芯片：
     *    KEY0~KEY3 按键、以及 LCD 的背光/复位/电源脚(LCD_PWR/LCD_RST)都挂在这颗芯片上，
     *    所以它必须在 lcd_init() 之前初始化，
     *    否则 lcd_init() 里访问 XL9555 时 I2C 还没装好 ->
     *    报 "i2c_master_cmd_begin: i2c driver not installed" */
    xl9555_init(master_i2c0);

    /* ④ WiFi 初始化(esp_wifi_init + esp_wifi_start，含 PHY 校准，约几百 ms)
     *    想进一步缩短开机黑屏，可以把这行挪到 app_main 的 ui_app_init() 之后 */
    wifi_scan_init();
    temp_sensor_init();
    esp_err_t err =camera_websocket_start();
    if(err !=ESP_OK)ESP_LOGE(TAG,"websocket init failed");
   
    /* ★注意★ 这里【不要】调用 lcd_init()！
     *   lcd_init() 在 bsp_lvgl_init() -> lv_port_disp_init() -> disp_init() 里已经会调用一次；
     *   在这里再调一次会：① 重复向 SPI 总线添加同一个 CS 的设备
     *                    ② 重复 200ms 硬复位 + 3×120ms 命令延时 + 整屏清屏
     *   结果就是"开机黑屏时间翻倍"。(lcd.h 的 include 保留，方便以后直接调 lcd_xxx 接口) */
}

/**
 * @brief LVGL 时钟回调：每 1ms 给 LVGL 累加一个 tick
 */
static void lv_tick_cb(void *arg)
{
    (void)arg;
    lv_tick_inc(1);
}

/**
 * @brief LVGL 系统初始化
 */
void bsp_lvgl_init(void)
{
    lv_init();

    lv_port_disp_init();        /* 显示：LCD + 双缓冲 + SPI DMA */
    lv_port_indev_init();       /* 输入：touchpad/mouse/keypad/encoder/button
                                 *       其中 keypad 段已实现为 XL9555 KEY0~KEY3 + BOOT */

    /* 用 1ms 周期的 esp_timer 驱动 LVGL 时钟 */
    const esp_timer_create_args_t tick_timer_args = {
        .callback = lv_tick_cb,
        .name     = "lv_tick",
    };
    esp_timer_handle_t lv_tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&tick_timer_args, &lv_tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(lv_tick_timer, 1000)); /* 1000us = 1ms */
}