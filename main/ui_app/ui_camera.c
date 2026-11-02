#include "ui_camera.h"


#include "ui_ext.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_terminal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_camera.h"
#include "camera.h"
//-----------静态变量声明-----------------------------------
static char *TAG  = "CAM_PAGE";

static lv_obj_t *root =NULL;
static lv_obj_t *canva =NULL;

static volatile bool s_cam_task_running =false;
static TaskHandle_t s_cam_task_handle =NULL;
static SemaphoreHandle_t s_camera_semap =NULL;

static lv_timer_t *s_cam_timer = NULL;

static uint8_t *s_canvas_buf =NULL;
//----------------------------------------------------------
static void camera_refresh_task(void *pvparam)
{
    
    while (s_cam_task_running)
    {
        camera_fb_t *fb =esp_camera_fb_get();
        uint8_t *canvas_buf =  s_canvas_buf;

        if(fb)
        {
            if(canvas_buf !=NULL)
            {                           /*剪切并拷贝数据*/
                uint16_t *scr =(uint16_t *)fb->buf +(26 *320);
                for(int i =0; i<168 ;i++)
                {
                    memcpy(&canvas_buf[i *320 *2],&scr[i *320],320 * 2);
                }
                xSemaphoreGive(s_camera_semap);
            }


            esp_camera_fb_return(fb);
        }   

        vTaskDelay(pdMS_TO_TICKS(33));
    }
    ESP_LOGI(TAG,"销毁这个camera task");
    s_cam_task_handle =NULL; 
    vTaskDelete(NULL);

}

static void cam_timer_cb(lv_timer_t *t)
{
    if(canva == NULL)return;

    if(xSemaphoreTake(s_camera_semap ,0) ==pdTRUE)
    {
        lv_obj_invalidate(canva);//通知LVGL重绘
    }
    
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

    if(!s_cam_task_running)
    {
        s_cam_task_running =true;
       xTaskCreatePinnedToCore(camera_refresh_task,"camera_refresh_task",4096,NULL,4,&s_cam_task_handle,1);

       
        
    }
    
}
static void cam_on_hide(void)
{
    ESP_LOGI(TAG,"Camera Page Hide");
    s_cam_task_running =false;
    
    int timeout  =50;
    while(s_cam_task_handle !=NULL && timeout >0)
    {
        vTaskDelay(pdMS_TO_TICKS(10));
        timeout--;
    }

    if(s_canvas_buf)
    {
        free(s_canvas_buf);
        s_canvas_buf =NULL;
    }
    if(s_cam_timer)
    {
        lv_timer_pause(s_cam_timer); /*暂停就好了，不需要del*/
      

    }
    root =NULL;
    canva =NULL;

}
static const ui_page_t s_camera_page = {
    .name    = "camera",          /* 标签栏显示名 */
    .create  = cam_create,
    .on_show = cam_on_show,
    .on_hide = cam_on_hide,     /* ★必须★ 清理静态指针 */
    .on_key  = NULL,            /* ↑/↓ 用默认的"在焦点控件之间移动" */
};


void ui_camera_init(void)
{
    ui_page_register(&s_camera_page);
     if(camera_init())
     {
        ESP_LOGI(TAG,"CAMERA INIT FAILURE");
     }
    
}