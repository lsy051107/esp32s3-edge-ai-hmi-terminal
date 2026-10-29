#include "temp_sensor.h"
#include "driver/temperature_sensor.h"
#include "esp_log.h"


static temperature_sensor_handle_t s_temp_handle =NULL;

void temp_sensor_init(void)
{
    temperature_sensor_config_t cfg =TEMPERATURE_SENSOR_CONFIG_DEFAULT(20,80);
    ESP_ERROR_CHECK(temperature_sensor_install(&cfg,&s_temp_handle));
    ESP_ERROR_CHECK(temperature_sensor_enable(s_temp_handle));
}




float internal_temp_read(void)
{
    float temp =0;
    esp_err_t ret =temperature_sensor_get_celsius(s_temp_handle,&temp);
    if(ret != ESP_OK)
    {
        ESP_LOGE("inter_temp","inter_temp catch failure\r\n");
        return -999;

    }
    return temp;
}