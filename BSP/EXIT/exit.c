#include "exit.h"
void IRAM_ATTR exit_gpio_isr_handler(void *arg)
{
    uint32_t gpio_num =(uint32_t)arg;
    if(gpio_num == BOOT_INT_GPIO_PIN)
    {
        LED_TOGGLE();
    }
}

void exit_init(void){

    gpio_config_t gpio_int_struct = {0};
    gpio_int_struct.intr_type = GPIO_INTR_NEGEDGE;
    gpio_int_struct.mode = GPIO_MODE_INPUT;
    gpio_int_struct.pull_down_en = GPIO_PULLDOWN_DISABLE;
    gpio_int_struct.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_int_struct.pin_bit_mask = 1ull << BOOT_INT_GPIO_PIN;

    gpio_config(&gpio_int_struct);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(BOOT_INT_GPIO_PIN,exit_gpio_isr_handler,BOOT_INT_GPIO_PIN);
}


