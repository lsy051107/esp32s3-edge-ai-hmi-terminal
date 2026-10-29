#include "led.h"

void led_init(void){

    gpio_config_t gpio_int_struct = {0};
    gpio_int_struct.intr_type = GPIO_INTR_DISABLE;
    gpio_int_struct.mode = GPIO_MODE_INPUT_OUTPUT;
    gpio_int_struct.pull_down_en = GPIO_PULLDOWN_DISABLE;
    gpio_int_struct.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_int_struct.pin_bit_mask = 1ull << LED_GPIO_Pin;

    gpio_config(&gpio_int_struct);
    LED(0);
}



