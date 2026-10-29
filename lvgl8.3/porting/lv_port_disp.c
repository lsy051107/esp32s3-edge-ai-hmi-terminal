/**
 * @file lv_port_disp.c
 * @brief ESP32-S3 + ILI9341(SPI) 显示移植层
 *
 * 思路：LVGL 双缓冲 + SPI DMA 异步发送
 *   - 一块 buffer 正在被 DMA 发送时，LVGL 可以往另一块 buffer 里画 -> 渲染与发送重叠
 *   - 发送用 spi_device_queue_trans() 非阻塞入队，立刻返回
 *   - 传输真正完成后，由回收任务调用 lv_disp_flush_ready() 通知 LVGL 释放该 buffer
 *   - 注意：同一时刻只有一笔 flush 在飞（LVGL 自身保证），所以不存在"两个 DMA 并行"
 */

/* 1: 启用本文件内容 */
#if 1

/*********************
 *      INCLUDES
 *********************/
#include "lv_port_disp.h"
#include <stdbool.h>
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.h"        /* BSP：同步命令 + 异步数据 + MY_LCD_Handle */
#include "spi.h"

/*********************
 *      DEFINES
 *********************/
#ifndef MY_DISP_HOR_RES
    #define MY_DISP_HOR_RES         320
#endif

#ifndef MY_DISP_VER_RES
    #define MY_DISP_VER_RES         240
#endif

/* 每个绘制缓冲区的高度(行数)。越大：内存占用越大、拆分次数越少。
 * 两个缓冲区共 MY_DISP_HOR_RES * DISP_BUF_LINES * 2(像素) * 2(字节) = 320*16*2*2 = 20KB */
#define DISP_BUF_LINES              16

/* 本工程 LCD 走 SPI，ILI9341 的 RGB565 是"高字节在前"，而 LVGL 内存里是小端，
 * 必须打开字节交换，否则颜色全错。
 * (idf.py menuconfig -> LVGL configuration -> Color settings -> Swap the 2 bytes...) */
#if !LV_COLOR_16_SWAP
    #warning "LV_COLOR_16_SWAP 未开启：SPI RGB565 颜色会错乱。请设置 CONFIG_LV_COLOR_16_SWAP=y"
#endif

/**********************
 *  STATIC PROTOTYPES
 **********************/
static void disp_init(void);
static void disp_flush(lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_p);
static void disp_dma_done_task(void *arg);

/**********************
 *  STATIC VARIABLES
 **********************/
/* 双缓冲：必须是 DMA 可用内存 + 4 字节对齐，所以加 DMA_ATTR */
static DMA_ATTR lv_color_t disp_buf_1[MY_DISP_HOR_RES * DISP_BUF_LINES];
static DMA_ATTR lv_color_t disp_buf_2[MY_DISP_HOR_RES * DISP_BUF_LINES];
static lv_disp_draw_buf_t disp_draw_buf;

/* 是否允许刷新到屏幕 */
volatile bool disp_flush_enabled = true;

/**********************
 *   GLOBAL FUNCTIONS
 **********************/
void lv_port_disp_init(void)
{
    /* ① 初始化屏幕(LCD 初始化命令、SPI 设备等都在 BSP 里) */
    disp_init();

    /* ② 初始化双缓冲：buf1/buf2 交替，一个发、一个画 */
    lv_disp_draw_buf_init(&disp_draw_buf, disp_buf_1, disp_buf_2,
                          MY_DISP_HOR_RES * DISP_BUF_LINES);

    /* ③ 启动"回收"任务：取出已完成的 SPI 事务，通知 LVGL 缓冲区已释放。
     *    优先级要高于跑 lv_timer_handler 的任务，避免 flush 处空等太久。 */
    xTaskCreatePinnedToCore(disp_dma_done_task, "disp_dma_done", 4096, NULL, 6, NULL, 1);

    /* ④ 注册显示驱动 */
    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res  = MY_DISP_HOR_RES;
    disp_drv.ver_res  = MY_DISP_VER_RES;
    disp_drv.flush_cb = disp_flush;
    disp_drv.draw_buf = &disp_draw_buf;
    lv_disp_drv_register(&disp_drv);
}

void disp_enable_update(void)
{
    disp_flush_enabled = true;
}

void disp_disable_update(void)
{
    disp_flush_enabled = false;
}

/**********************
 *   STATIC FUNCTIONS
 **********************/
static void disp_init(void)
{
    lcd_init();                 /* BSP 的 LCD 初始化 */
}

/* 把一块区域刷到屏幕 */
static void disp_flush(lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_p)
{
    /* 不允许刷新时，直接告诉 LVGL 完事(否则它会一直等) */
    if (!disp_flush_enabled)
    {
        lv_disp_flush_ready(disp_drv);
        return;
    }

    /* ① 设置刷新窗口：沿用 BSP 原来的同步命令函数(只有几十微秒，可以忽略) */
    lcd_set_window(area->x1, area->y1, area->x2, area->y2);

    /* ② 异步发送这块 RGB565 像素数据，把 disp_drv 通过 user 传下去 */
    int len = (int)(lv_area_get_size(area) * 2);            /* 像素数 × 2 字节 */
    lcd_write_data_async((const uint8_t *)color_p, len, disp_drv);

    /* 注意：这里绝对不能调用 lv_disp_flush_ready()！
     * 必须等 DMA 真正发完，否则 LVGL 会立刻改写这块缓冲区 -> 花屏/撕裂 */
}

/* SPI 异步传输回收任务 */
static void disp_dma_done_task(void *arg)
{
    spi_transaction_t *trans = NULL;

    for (;;)
    {
        /* 阻塞等待任一笔异步事务完成(LVGL 这边最多只有一笔在飞) */
        if (spi_device_get_trans_result(MY_LCD_Handle, &trans, portMAX_DELAY) == ESP_OK)
        {
            if (trans->user != NULL)
            {
                lv_disp_flush_ready((lv_disp_drv_t *)trans->user);   /* 缓冲区已释放 */
            }
        }
    }
}

#else /*Enable this file at the top*/

/*This dummy typedef exists purely to silence -Wpedantic.*/
typedef int keep_pedantic_happy;
#endif