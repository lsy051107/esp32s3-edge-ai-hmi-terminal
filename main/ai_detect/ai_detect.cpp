#include "ai_detect.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

#include "pedestrian_detect.hpp"
#include "human_face_detect.hpp"
#include "dl_image_jpeg.hpp"

extern "C" {
#include "wifi_camera_websocket.h"
#include "wifi_mqtt.h"
}

static const char *TAG = "AI_DETECT";

#define AI_IN_BUF_MAX_SIZE   (320 * 240 * 2) /* 150KB: 足够存放 QVGA RGB565 或任意 JPEG */
#define AI_FEED_INTERVAL_MS  350             /* 每 350ms 抽一帧检测，不抢占 20+ FPS 推流 */
#define AI_MQTT_COOLDOWN_MS  5000            /* MQTT 报警冷却时间 5 秒，避免刷屏 */

typedef struct {
    uint8_t      *buf;
    size_t        len;
    uint16_t      width;
    uint16_t      height;
    pixformat_t   format;
} ai_frame_slot_t;

static ai_frame_slot_t     s_slot = {};
static SemaphoreHandle_t   s_frame_sem = NULL;
static SemaphoreHandle_t   s_res_lock  = NULL;
static volatile bool       s_ai_busy   = false;
static volatile bool       s_ai_enable = true;
static int64_t             s_last_feed_ms = 0;
static int64_t             s_last_mqtt_ms = 0;
static ai_detect_result_t  s_latest_res = {};
static bool                s_has_res = false;

static void ai_publish_results(const ai_detect_result_t *res)
{
    /* 1. 通过 WebSocket 推送 JSON 坐标给网页端叠画检测框 */
    char json[768];
    int pos = snprintf(json, sizeof(json),
                       "{\"type\":\"det\",\"w\":%u,\"h\":%u,\"persons\":[",
                       res->img_w, res->img_h);

    for (int i = 0; i < res->person_count && pos < (int)sizeof(json) - 64; i++) {
        pos += snprintf(json + pos, sizeof(json) - pos,
                        "%s[%u,%u,%u,%u,%u]",
                        (i > 0 ? "," : ""),
                        res->persons[i].x1, res->persons[i].y1,
                        res->persons[i].x2, res->persons[i].y2,
                        res->persons[i].score);
    }

    pos += snprintf(json + pos, sizeof(json) - pos, "],\"faces\":[");
    for (int i = 0; i < res->face_count && pos < (int)sizeof(json) - 64; i++) {
        pos += snprintf(json + pos, sizeof(json) - pos,
                        "%s[%u,%u,%u,%u,%u]",
                        (i > 0 ? "," : ""),
                        res->faces[i].x1, res->faces[i].y1,
                        res->faces[i].x2, res->faces[i].y2,
                        res->faces[i].score);
    }
    snprintf(json + pos, sizeof(json) - pos, "]}");

    camera_websocket_push_detect_json(json);

    /* 2. 检测到人形或人脸时，按冷却周期通过 MQTT 上报安防告警 */
    if (res->person_count > 0 || res->face_count > 0) {
        int64_t now_ms = esp_timer_get_time() / 1000;
        if (now_ms - s_last_mqtt_ms >= AI_MQTT_COOLDOWN_MS) {
            s_last_mqtt_ms = now_ms;
            char alert[128];
            snprintf(alert, sizeof(alert),
                     "{\"alert\":\"intrusion\",\"persons\":%u,\"faces\":%u}",
                     res->person_count, res->face_count);
            ESP_LOGW(TAG, "Alert triggered: %s", alert);
            wifi_mqtt_publish_alert(alert);
        }
    }
}

static void ai_detect_task(void *pvParam)
{
    (void)pvParam;
    ESP_LOGI(TAG, "Loading PedestrianDetect + HumanFaceDetect models...");

    PedestrianDetect *ped_detector  = new PedestrianDetect();
    HumanFaceDetect  *face_detector = new HumanFaceDetect();

    ESP_LOGI(TAG, "AI models ready (running async on Core 1)");

    while (1) {
        if (xSemaphoreTake(s_frame_sem, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        dl::image::img_t img = {};
        bool need_free_img = false;

        if (s_slot.format == PIXFORMAT_JPEG) {
            dl::image::jpeg_img_t jimg = {
                .data     = s_slot.buf,
                .data_len = s_slot.len,
            };
            img = dl::image::sw_decode_jpeg(jimg, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
            if (img.data == NULL) {
                ESP_LOGW(TAG, "sw_decode_jpeg failed");
                s_ai_busy = false;
                continue;
            }
            need_free_img = true;
        } else if (s_slot.format == PIXFORMAT_RGB565) {
            img.data     = s_slot.buf;
            img.width    = s_slot.width;
            img.height   = s_slot.height;
            img.pix_type = dl::image::DL_IMAGE_PIX_TYPE_RGB565BE;
        } else {
            s_ai_busy = false;
            continue;
        }

        ai_detect_result_t res = {};
        res.img_w = img.width;
        res.img_h = img.height;

        /* 1. 人形/身影检测（背影、侧身、全身/半身均可识别） */
        auto &ped_results = ped_detector->run(img);
        for (const auto &r : ped_results) {
            if (res.person_count >= AI_MAX_BOXES) break;
            if (r.box.size() < 4) continue;
            ai_box_t *b = &res.persons[res.person_count++];
            b->x1 = (r.box[0] < 0) ? 0 : (uint16_t)r.box[0];
            b->y1 = (r.box[1] < 0) ? 0 : (uint16_t)r.box[1];
            b->x2 = (r.box[2] > img.width)  ? img.width  : (uint16_t)r.box[2];
            b->y2 = (r.box[3] > img.height) ? img.height : (uint16_t)r.box[3];
            b->score = (uint8_t)(r.score * 100.0f);
        }

        /* 2. 人脸检测（正脸/侧脸补充精准定位） */
        auto &face_results = face_detector->run(img);
        for (const auto &r : face_results) {
            if (res.face_count >= AI_MAX_BOXES) break;
            if (r.box.size() < 4) continue;
            ai_box_t *b = &res.faces[res.face_count++];
            b->x1 = (r.box[0] < 0) ? 0 : (uint16_t)r.box[0];
            b->y1 = (r.box[1] < 0) ? 0 : (uint16_t)r.box[1];
            b->x2 = (r.box[2] > img.width)  ? img.width  : (uint16_t)r.box[2];
            b->y2 = (r.box[3] > img.height) ? img.height : (uint16_t)r.box[3];
            b->score = (uint8_t)(r.score * 100.0f);
        }

        res.timestamp_ms = esp_timer_get_time() / 1000;

        if (need_free_img) {
            heap_caps_free(img.data);
        }

        xSemaphoreTake(s_res_lock, portMAX_DELAY);
        s_latest_res = res;
        s_has_res = true;
        xSemaphoreGive(s_res_lock);

        ai_publish_results(&res);

        s_ai_busy = false;
    }
}

extern "C" void ai_detect_init(void)
{
    if (s_frame_sem != NULL) return;

    s_slot.buf = (uint8_t *)heap_caps_aligned_alloc(16, AI_IN_BUF_MAX_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_slot.buf == NULL) {
        ESP_LOGE(TAG, "PSRAM alloc for AI input buffer failed");
        return;
    }

    s_frame_sem = xSemaphoreCreateBinary();
    s_res_lock  = xSemaphoreCreateMutex();

    /* 优先级 2（低于 LVGL(5)、camera(4)、httpd(4)），绝不卡死推流或界面 */
    xTaskCreatePinnedToCore(ai_detect_task, "ai_detect_task", 8192, NULL, 2, NULL, 1);
}
/*传入图像接口 ，存入图像存储区指针，给数据到ai检测任务*/
extern "C" void ai_detect_feed_frame(const camera_fb_t *fb)
{
    if (!s_ai_enable || fb == NULL || s_slot.buf == NULL || s_ai_busy) {
        return;
    }
    if (fb->len == 0 || fb->len > AI_IN_BUF_MAX_SIZE) {
        return;
    }

    int64_t now_ms = esp_timer_get_time() / 1000;
    if (now_ms - s_last_feed_ms < AI_FEED_INTERVAL_MS) {
        return;
    }
    s_last_feed_ms = now_ms;

    s_ai_busy = true;
    memcpy(s_slot.buf, fb->buf, fb->len);
    s_slot.len    = fb->len;
    s_slot.width  = fb->width;
    s_slot.height = fb->height;
    s_slot.format = fb->format;

    xSemaphoreGive(s_frame_sem);
}

extern "C" bool ai_detect_get_latest(ai_detect_result_t *out)
{
    if (out == NULL || s_res_lock == NULL) return false;
    xSemaphoreTake(s_res_lock, portMAX_DELAY);
    bool ok = s_has_res;
    if (ok) {
        *out = s_latest_res;
    }
    xSemaphoreGive(s_res_lock);
    return ok;
}

extern "C" void ai_detect_set_enable(bool enable)
{
    s_ai_enable = enable;
    if (!enable && s_res_lock != NULL) {
        xSemaphoreTake(s_res_lock, portMAX_DELAY);
        memset(&s_latest_res, 0, sizeof(s_latest_res));
        xSemaphoreGive(s_res_lock);
        camera_websocket_push_detect_json("{\"type\":\"det\",\"w\":320,\"h\":240,\"persons\":[],\"faces\":[]}");
    }
    ESP_LOGI(TAG, "AI detection %s", enable ? "ENABLED" : "DISABLED");
}

extern "C" bool ai_detect_is_enabled(void)
{
    return s_ai_enable;
}
