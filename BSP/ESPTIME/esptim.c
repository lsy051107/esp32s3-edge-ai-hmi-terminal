#include "esptim.h"
void esptim_callback(void* arg)
{
    LED_TOGGLE();
}

void esptim_init(uint64_t tps)
{
    esp_timer_handle_t esp_tim_handkle;
    esp_timer_create_args_t tim_periodic_arg ={
        .callback  =esptim_callback,
        .arg =NULL,

    };
    
    esp_timer_create(&tim_periodic_arg,&esp_tim_handkle);
    esp_timer_start_periodic(esp_tim_handkle,tps);
}


 