#ifndef __ESPTIM_H
#define __ESPTIM_H
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led.h"
#include "driver/gpio.h"
#include "esp_timer.h"

void esptim_init(uint64_t tps);
void esptim_callback(void* arg);
#endif
