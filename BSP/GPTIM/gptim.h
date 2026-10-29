#ifndef __GPTIM_H
#define __GPTIM_H
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led.h"
#include "driver/timer.h"
#include "esp_clk_tree.h"
#include "driver/gptimer.h"

typedef struct
{
    timer_src_clk_t clk_src;
    int timer_group;
    int timer_idx;
    uint64_t timing_time;
    uint64_t alarm_value;
    timer_autoreload_t auto_reload;
    uint64_t timer_count_value;

}timg_config_t;

void timg_init(timg_config_t * timg_config);
bool IRAM_ATTR timer_group_isr_callback(void *arg);
void GP_Tim_Init(gptimer_handle_t *gptimer_handle,uint32_t reload_us,uint8_t isr_enable);//us进行定时的单位
static bool IRAM_ATTR gptimer_alarm_callback(gptimer_handle_t timer,
              const gptimer_alarm_event_data_t *edata,
              void *user_ctx);

#endif