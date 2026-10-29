#ifndef __LED_H
#define __LED_H
#include "driver/gpio.h"

#define LED_GPIO_Pin   GPIO_NUM_1

enum GPIO_OUTPUT_STATE
{
    PIN_RESET,
    PIN_SET
};

#define LED(X)  do {\
    X ?\
            gpio_set_level(LED_GPIO_Pin,PIN_SET):\
            gpio_set_level(LED_GPIO_Pin,PIN_RESET);\
                    } while(0)

#define LED_TOGGLE()    do{\
   gpio_set_level(LED_GPIO_Pin,!gpio_get_level(LED_GPIO_Pin));\
} while(0);

void led_init(void);

#endif
