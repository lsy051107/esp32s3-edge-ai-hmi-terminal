#include "camera.h"
#include "xl9555.h"
#include "esp_camera.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define CAM_W       320
#define CAM_H       240
#define UI_CAM_H    320
#define UI_CAM_W    168


#define CROP_Y_OFFEST ((CAM_H -UI_CAM_H)/2)     /*(240-168)/2 =36*/

static camera_config_t camera_config =
{
    .pin_pwdn =CAM_PIN_PWDN,
    .pin_reset =CAM_PIN_RESET,
    .pin_xclk =CAM_PIN_XCLK,
    .pin_sccb_sda =CAM_PIN_SIOD,
    .pin_sccb_scl =CAM_PIN_SIOC,
    .pin_d0 =CAM_PIN_D0,
    .pin_d1 =CAM_PIN_D1,
    .pin_d2 =CAM_PIN_D2,
    .pin_d3 =CAM_PIN_D3,
    .pin_d4 =CAM_PIN_D4,
    .pin_d5 =CAM_PIN_D5,
    .pin_d6 =CAM_PIN_D6,
    .pin_d7 =CAM_PIN_D7,
    .pin_vsync =CAM_PIN_VSYNC,
    .pin_href =CAM_PIN_HREF,
    .pin_pclk =CAM_PIN_PCLK,



    .xclk_freq_hz =24000000,
    .ledc_timer =LEDC_TIMER_0,
    .ledc_channel =LEDC_CHANNEL_0,
    .fb_location =CAMERA_FB_IN_PSRAM,

    .pixel_format =PIXFORMAT_RGB565,
    .frame_size = FRAMESIZE_QVGA,

    .jpeg_quality =12,
    .fb_count =2,
    .grab_mode =CAMERA_GRAB_WHEN_EMPTY,

};


static bool s_is_jpeg_mode = false;

static void camera_apply_sensor_cfg(void)
{
    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL) return;

    if (s->id.PID == OV3660_PID)
    {
        s->set_vflip(s, 1);          /*向后翻转*/
        s->set_brightness(s, 1);     /*亮度提高 */
        s->set_saturation(s, -2);    /*降低饱和度*/
    }
    else if (s->id.PID == OV5640_PID)
    {
        s->set_vflip(s, 1);
    }
}

uint8_t camera_init(void)
{
    esp_err_t err = ESP_OK;
    if (CAM_PIN_PWDN == GPIO_NUM_NC)
    {
        CAM_POWDN(0);
    }
    if (CAM_PIN_RESET == GPIO_NUM_NC)
    {
        CAM_RST(0);
        vTaskDelay(20);
        CAM_RST(1);
        vTaskDelay(20);
    }
    err = esp_camera_init(&camera_config);
    if (err != ESP_OK)
    {
       return 1;
    }

    s_is_jpeg_mode = (camera_config.pixel_format == PIXFORMAT_JPEG);
    camera_apply_sensor_cfg();
    return 0;
}

bool camera_is_jpeg_mode(void)
{
    return s_is_jpeg_mode;
}

uint8_t camera_set_jpeg_mode(bool enable_jpeg)
{
    if (enable_jpeg == s_is_jpeg_mode)
    {
        return 0;
    }

    esp_camera_deinit();

    if (enable_jpeg)
    {
        /* 仅网页推流模式：使用摄像头硬件 JPEG 引擎，0 CPU 软编码
         * 想追求更高清可把下面的 FRAMESIZE_QVGA 改成 FRAMESIZE_VGA (640x480) */
        camera_config.pixel_format = PIXFORMAT_JPEG;
        camera_config.frame_size   = FRAMESIZE_QVGA;
        camera_config.jpeg_quality = 12; /* 硬件JPEG寄存器(0~63)，越小画质越高 */
        camera_config.fb_count     = 3;
        camera_config.grab_mode    = CAMERA_GRAB_LATEST;
    }
    else
    {
        /* 本地 LVGL 画布模式：恢复原本稳定的 RGB565 配置 */
        camera_config.pixel_format = PIXFORMAT_RGB565;
        camera_config.frame_size   = FRAMESIZE_QVGA;
        camera_config.fb_count     = 2;
        camera_config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
    }

    /* 切换 RGB565 <-> HW JPEG 前必须硬复位传感器，清除内部 JPEG 引擎残留寄存器 */
    if (CAM_PIN_RESET == GPIO_NUM_NC)
    {
        CAM_RST(0);
        vTaskDelay(pdMS_TO_TICKS(20));
        CAM_RST(1);
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    esp_err_t err = esp_camera_init(&camera_config);
    if (err != ESP_OK)
    {
        return 1;
    }

    s_is_jpeg_mode = enable_jpeg;
    camera_apply_sensor_cfg();
    return 0;
}

