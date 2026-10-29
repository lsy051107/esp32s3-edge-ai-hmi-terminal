#ifndef __KEY_H
#define __KEY_H

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define BOOT_GPIO_PIN GPIO_NUM_0
#define BOOT   gpio_get_level(BOOT_GPIO_PIN)
#define BOOT_PRES   1   

void key_init(void);
uint8_t key_scanf(uint8_t mode);
#endif
