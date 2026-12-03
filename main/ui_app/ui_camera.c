#include "ui_camera.h"



#include "ui_page.h"
#include "ui_theme.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_camera.h"
#include "camera.h"
#include "wifi_camera_websocket.h"
#include "ai_detect.h"
//-----------静态变量声明-----------------------------------
static char *TAG  = "CAM_PAGE";

static lv_obj_t *root =NULL;
static lv_obj_t *canva =NULL;

static volatile bool s_cam_task_running =false;
static TaskHandle_t s_cam_task_handle =NULL;
static SemaphoreHandle_t s_camera_semap =NULL;

static lv_timer_t *s_cam_timer = NULL;/*这个是刷屏定时器*/

static lv_timer_t *s_timeout_timer =NULL;/*这个是超时定时器*/

static uint8_t *s_canvas_buf =NULL;

/* 在本地 LVGL RGB565BE 画布上画 2px 空心矩形框（黄框=人形，红框=人脸） */
static void draw_rgb565_rect(uint16_t *buf, int w, int h,
                             int x1, int y1, int x2, int y2, uint16_t color_be)
{
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 >= w) x2 = w - 1;
    if (y2 >= h) y2 = h - 1;
    if (x1 >= x2 || y1 >= y2) return;

    for (int t = 0; t < 2; t++) {
        int yt = y1 + t, yb = y2 - t;
        int xl = x1 + t, xr = x2 - t;
        if (yt < h) {
            for (int x = x1; x <= x2; x++) buf[yt * w + x] = color_be;
        }
        if (yb >= 0) {
            for (int x = x1; x <= x2; x++) buf[yb * w + x] = color_be;
        }
        if (xl < w) {
            for (int y = y1; y <= y2; y++) buf[y * w + xl] = color_be;
        }
        if (xr >= 0) {
            for (int y = y1; y <= y2; y++) buf[y * w + xr] = color_be;
        }
    }
}
//----------------------------------------------------------
static void camera_refresh_task(void *pvparam)
{
    
    while (1)
    {
        if(!s_cam_task_running && !s_web_stream_enable)
        {/*假设本地也不看，还有网页也不看的话，就直接休眠省电*/
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        /* 自动模式切换：
         * - 本地打开摄像头页面 -> RGB565（供 LVGL canvas 直接显示）
         * - 本地未在摄像头页面且仅网页观看 -> 硬件 JPEG（0 CPU 编码，高帧率） */
        bool want_jpeg = (!s_cam_task_running && s_web_stream_enable);
        if (want_jpeg != camera_is_jpeg_mode())
        {
            ESP_LOGI(TAG, "Switch camera mode -> %s", want_jpeg ? "HW JPEG" : "RGB565");
            if (camera_set_jpeg_mode(want_jpeg) != 0)
            {
                ESP_LOGE(TAG, "Switch camera mode failed");
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }
        }

        camera_fb_t *fb =esp_camera_fb_get();
        uint8_t *canvas_buf =  s_canvas_buf;

        if(fb)
        {
            /* 非阻塞投喂给后台 AI 检测任务（人形 + 人脸），不影响推流帧率 */
            ai_detect_feed_frame(fb);

            if(s_cam_task_running && canvas_buf !=NULL && fb->format == PIXFORMAT_RGB565)
            {                           /*源图与画布宽度均为320，直接一次连续拷贝*/
                uint16_t *scr =(uint16_t *)fb->buf +(26 *320);
                memcpy(canvas_buf, scr, 320 * 168 * 2);

                /* 如果最近 1.5s 内有检测框，直接叠加画到本地画布上 */
                ai_detect_result_t det;
                if (ai_detect_get_latest(&det) &&
                    (esp_timer_get_time() / 1000 - det.timestamp_ms) < 1500)
                {
                    uint16_t *dst = (uint16_t *)canvas_buf;
                    for (int i = 0; i < det.person_count; i++) {
                        draw_rgb565_rect(dst, 320, 168,
                                         det.persons[i].x1, (int)det.persons[i].y1 - 26,
                                         det.persons[i].x2, (int)det.persons[i].y2 - 26,
                                         0xE0FF); /* 黄色 (RGB565BE) */
                    }
                    for (int i = 0; i < det.face_count; i++) {
                        draw_rgb565_rect(dst, 320, 168,
                                         det.faces[i].x1, (int)det.faces[i].y1 - 26,
                                         det.faces[i].x2, (int)det.faces[i].y2 - 26,
                                         0x00F8); /* 红色 (RGB565BE) */
                    }
                }
                xSemaphoreGive(s_camera_semap);
            }
            if(s_web_stream_enable)
            {
                camera_websocket_push_frame(fb);

            }else
            {
                esp_camera_fb_return(fb);
            }
        }else
        {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        /* 硬件 JPEG 模式下 esp_camera_fb_get() 自带硬件节拍，不额外延时以跑满帧率；
         * RGB565 软编码模式下保留 10ms 间隙给 WiFi/httpd 与 PSRAM 总线 */
        if (!want_jpeg)
        {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    

}

TaskHandle_t camera_get_task_handle(void)
{
    return s_cam_task_handle;
}

static void cam_timer_cb(lv_timer_t *t)
{
    if(canva == NULL)return;

    if(xSemaphoreTake(s_camera_semap ,0) ==pdTRUE)
    {
        lv_obj_invalidate(canva);//通知LVGL重绘
    }
    
}

static void ui_camera_timeout_cb(lv_timer_t *t)
{
    (void)t;
    ESP_LOGI(TAG,"超时未处理,自动返回首页");
    ui_page_switch_to(0);
}

//-------------页面生命周期回调----------------------------------

static lv_obj_t *cam_create(lv_obj_t *parent)
{
    root =lv_obj_create(parent);
    lv_obj_set_size(root,LV_PCT(100),LV_PCT(100));
    lv_obj_set_pos(root,0,0);
    lv_obj_set_style_radius(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);

    //-------创建一个画布------------------------------------------
    if (s_canvas_buf ==NULL)
    {
       s_canvas_buf =heap_caps_malloc(320 *168 *2,MALLOC_CAP_SPIRAM);
       if(s_canvas_buf ==NULL)
       {
        ESP_LOGE(TAG,"PSARM malloc failed");
        return root;
       }
    }
    
    canva =lv_canvas_create(root);
    lv_obj_center(canva);
    lv_canvas_set_buffer(canva,s_canvas_buf ,320,168,LV_IMG_CF_TRUE_COLOR);
    return root;

}
static void cam_on_show(void)
{
    ESP_LOGI(TAG,"Camera Page Show"); 
    if(s_camera_semap ==NULL)
    {
        s_camera_semap = xSemaphoreCreateBinary();
    }

    if(s_cam_timer ==NULL)
        {
            s_cam_timer =lv_timer_create(cam_timer_cb,33,NULL);
        }else
        {
            lv_timer_resume(s_cam_timer);
        }

    s_cam_task_running = true;
    if (s_cam_task_handle == NULL) {
        xTaskCreatePinnedToCore(camera_refresh_task, "camera_refresh_task",
                                8192, NULL, 4, &s_cam_task_handle, 1);
    }
    if(s_timeout_timer ==NULL)
    {
        s_timeout_timer =lv_timer_create(ui_camera_timeout_cb,30000,NULL);
    

    }else
    {
        lv_timer_reset(s_timeout_timer);/*重新进入这个页面就重新计算时间*/
        lv_timer_resume(s_timeout_timer);
    }
    
}
static void cam_on_hide(void)
{
    ESP_LOGI(TAG,"Camera Page Hide");
    s_cam_task_running = false;
    /* Keep s_canvas_buf allocated: the persistent camera task may still be
     * serving a web client while the local camera page is hidden. */
    if(s_cam_timer)
    {
        lv_timer_pause(s_cam_timer); /*暂停就好了，不需要del*/
      

    }
    if(s_timeout_timer)
    {
        lv_timer_pause(s_timeout_timer);/*暂停超时时钟*/
    }
    {

    }
    root =NULL;
    canva =NULL;

}
static const ui_page_t s_camera_page = {
    .name    = "camera",
    .title   = NULL,          /* 标签栏显示名 */
    .create  = cam_create,
    .on_show = cam_on_show,
    .on_hide = cam_on_hide,     /* ★必须★ 清理静态指针 */
    .on_key  = NULL,            /* ↑/↓ 用默认的"在焦点控件之间移动" */
};


void ui_camera_init(void)
{
    ui_page_register(&s_camera_page);
    if (camera_init()) {
        ESP_LOGI(TAG, "CAMERA INIT FAILURE");
    }

    /* Persistent camera task: sleeps when nobody is watching and starts
     * capturing when the local page or a web client needs frames. */
    if (s_camera_semap == NULL) {
        s_camera_semap = xSemaphoreCreateBinary();
    }
    if (s_cam_timer == NULL) {
        s_cam_timer = lv_timer_create(cam_timer_cb, 33, NULL);
    }
    if (s_cam_task_handle == NULL) {
        xTaskCreatePinnedToCore(camera_refresh_task, "camera_refresh_task",
                                8192, NULL, 4, &s_cam_task_handle, 1);
    }
    ai_detect_init();
}
