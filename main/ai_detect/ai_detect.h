#ifndef __AI_DETECT_H
#define __AI_DETECT_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_camera.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AI_MAX_BOXES 6

typedef struct {
    uint16_t x1;
    uint16_t y1;
    uint16_t x2;
    uint16_t y2;
    uint8_t  score; /* 0 ~ 100 */
} ai_box_t;

typedef struct {
    uint16_t img_w;
    uint16_t img_h;
    uint8_t  person_count;
    ai_box_t persons[AI_MAX_BOXES];
    uint8_t  face_count;
    ai_box_t faces[AI_MAX_BOXES];
    int64_t  timestamp_ms;
} ai_detect_result_t;

/* 初始化异步双模型检测任务（人形 + 人脸） */
void ai_detect_init(void);

/* 非阻塞投喂一帧图像（后台正忙或未到抽帧周期时直接返回，不阻塞推流/显示） */
void ai_detect_feed_frame(const camera_fb_t *fb);

/* 获取最近一次检测结果（线程安全） */
bool ai_detect_get_latest(ai_detect_result_t *out);

/* 运行时开关 AI 检测 */
void ai_detect_set_enable(bool enable);
bool ai_detect_is_enabled(void);

#ifdef __cplusplus
}
#endif

#endif
