#include "gptim.h"

bool IRAM_ATTR gptimer_alarm_callback(gptimer_handle_t timer,
              const gptimer_alarm_event_data_t *edata,
              void *user_ctx);//回调函数声明



bool IRAM_ATTR timer_group_isr_callback(void *arg)
{
    timg_config_t * user_data =(timg_config_t *)arg;
    user_data->timer_count_value =0;
    user_data->timer_count_value =timer_group_get_counter_value_in_isr(user_data->timer_group,user_data->timer_idx);

    LED_TOGGLE();
    if(!user_data->auto_reload)
    {
        user_data->alarm_value +=user_data->timing_time;
        timer_group_set_alarm_value_in_isr(user_data->timer_group,user_data->timer_idx,user_data->alarm_value);
    }
    return 1;
}



void timg_init(timg_config_t * timg_config)
{
    uint32_t clk_src_hz;
    timer_config_t timer_config ={0};

    esp_clk_tree_src_get_freq_hz(timg_config->clk_src,ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED,&clk_src_hz);
    timer_config.alarm_en =TIMER_ALARM_EN;
    timer_config.auto_reload =timg_config->auto_reload;
    timer_config.clk_src =timg_config->clk_src;
    timer_config.counter_dir =GPTIMER_COUNT_UP;
    timer_config.counter_en =TIMER_PAUSE;
    timer_config.divider =clk_src_hz/1000000;
    
    timer_init(timg_config->timer_group,timg_config->timer_idx,&timer_config);

    timer_set_counter_value(timg_config->timer_group,timg_config->timer_idx,timg_config->timer_count_value);
  
    timer_set_alarm_value(timg_config->timer_group,timg_config->timer_idx,timg_config->alarm_value);

    timer_enable_intr(timg_config->timer_group,timg_config->timer_idx);

    timer_isr_callback_add(timg_config->timer_group,timg_config->timer_idx,timer_group_isr_callback,timg_config,0);
    
    timer_start(timg_config->timer_group,timg_config->timer_idx);
    
}



void GP_Tim_Init(gptimer_handle_t *gptimer_handle,uint32_t reload_us,uint8_t isr_enable)//us进行定时的单位
{
    gptimer_config_t gptimer_config = {
        .clk_src = GPTIMER_CLK_SRC_APB,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000, // 1 MHz resolution.------1us/tick
        
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&gptimer_config, gptimer_handle));

    gptimer_alarm_config_t alarm_config = {
        .alarm_count = reload_us, // Set the alarm to trigger after the specified number of microseconds
        .reload_count = 0, // No reload
        .flags.auto_reload_on_alarm = true, // Disable auto-reload
    };
    ESP_ERROR_CHECK(gptimer_set_alarm_action(*gptimer_handle, &alarm_config));
    if(isr_enable){
            gptimer_event_callbacks_t cbs = {
                .on_alarm = gptimer_alarm_callback,
            };
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(*gptimer_handle, &cbs, NULL));


    }
    ESP_ERROR_CHECK(gptimer_enable(*gptimer_handle));
    ESP_ERROR_CHECK(gptimer_start(*gptimer_handle));
        

}


static bool IRAM_ATTR gptimer_alarm_callback(gptimer_handle_t timer,
              const gptimer_alarm_event_data_t *edata,
              void *user_ctx)
{
    // Handle the alarm event here
    // For example, you can toggle an LED or send a notification
    LED_TOGGLE();
    return false; // Return true to yield to a higher priority task if needed
}
