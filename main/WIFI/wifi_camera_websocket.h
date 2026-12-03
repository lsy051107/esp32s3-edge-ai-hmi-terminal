#ifndef __WIFI_CAMERA_WEBSOCKET_H
#define __WIFI_CAMERA_WEBSOCKET_H

#include "esp_err.h"
#include "esp_camera.h"

extern volatile bool s_web_stream_enable;


esp_err_t camera_websocket_start(void);
void camera_websocket_push_frame(camera_fb_t *fb);
void camera_websocket_push_detect_json(const char *json);
#endif