#include "http_get_temp.h"

#include "esp_log.h"
#include "esp_err.h"
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "ui_home.h"
#include "ui_event.h"

#define TAG "HTTP"
#define MAX_HTTP_OUTPUT_BUFFER 4096//接收天气数据缓冲数组

typedef struct
{
    char city[32];
    char weather[32];
    int temp;
    int humd;
    char time[32];
    char date[32];
}weather_data_t;
static weather_data_t g_weather_data;


esp_err_t http_event_hander(esp_http_client_event_t *evt)
{
    static char *output_buffer  =NULL;
    static  int output_len =0;

    switch(evt->event_id )
    {
        case HTTP_EVENT_ON_CONNECTED:
            ESP_LOGI(TAG,"HTTP 连接成功");
        break;

        case HTTP_EVENT_ON_DATA:
            //缓冲区假设还没有 创建，申请一块内存空间
            if(output_buffer ==NULL)
            {
                output_buffer =(char *)heap_caps_malloc(MAX_HTTP_OUTPUT_BUFFER,MALLOC_CAP_SPIRAM);
                output_len =0;
            }
            /*接收数据，防止溢出*/
            if(output_len +evt->data_len < MAX_HTTP_OUTPUT_BUFFER)
            {
                memcpy(output_buffer +output_len,evt->data,evt->data_len);
                output_len +=evt->data_len;
            }else
            {
                ESP_LOGI(TAG,"缓冲区溢出");
            }

        break;

        case HTTP_EVENT_ON_FINISH:
            ESP_LOGI(TAG,"HTTP接收完成");
            if(output_buffer !=NULL)
            {
                output_buffer[output_len] ='\0';
                ESP_LOGI(TAG,"收到的JSON 数据 : %s",output_buffer);
                /*开始解析json的数据*/

                cJSON *root =cJSON_Parse(output_buffer);/*json 去读这个数据*/
                if(root !=NULL)
                {
                    /*提取城市名*/
                    cJSON *j_date = cJSON_GetObjectItem(root, "date");
                    cJSON *j_time = cJSON_GetObjectItem(root, "time");
                    if (cJSON_IsString(j_date)) {
                        strncpy(g_weather_data.date, j_date->valuestring, sizeof(g_weather_data.date) - 1);
                        g_weather_data.date[sizeof(g_weather_data.date) - 1] = 0;
                    }
                    if (cJSON_IsString(j_time)) {
                        strncpy(g_weather_data.time, j_time->valuestring, sizeof(g_weather_data.time) - 1);
                        g_weather_data.time[sizeof(g_weather_data.time) - 1] = 0;
                    }
                    cJSON *cityInfo = cJSON_GetObjectItem(root,"cityInfo");
                    if(cityInfo)
                    {
                        cJSON *city =cJSON_GetObjectItem(cityInfo,"city");
                        if(cJSON_IsString(city))
                        {
                            strncpy(g_weather_data.city,city->valuestring,sizeof(g_weather_data.city)-1);
                            ESP_LOGI(TAG,"城市 :%s",city->valuestring);
                        }
                    }
                    /*提取data，温当前的温度值里面*/
                    cJSON *data =cJSON_GetObjectItem(root ,"data");
                    if(data)
                    {
                        cJSON *wendu =cJSON_GetObjectItem(data,"wendu");
                        if(cJSON_IsString(wendu))
                        {
                            g_weather_data.temp =(int)atof(wendu->valuestring);
                            ESP_LOGI(TAG,"当前温度: %d 度",g_weather_data.temp);
                        }
                        /*提取当前的这个湿度值*/
                        cJSON *shidu =cJSON_GetObjectItem(data,"shidu");
                        if(cJSON_IsString(shidu))
                        {
                             g_weather_data.humd =atoi(shidu->valuestring);
                            ESP_LOGI(TAG,"当前的湿度:%d",shidu->valueint);
                        }
                        /*提取当前的空气质量*/
                        cJSON *quality =cJSON_GetObjectItem(data,"quality");
                        if(cJSON_IsString(quality))
                        {
                            ESP_LOGI(TAG,"空气质量 :%s",quality->valuestring);
                        }

                        cJSON *forecast =cJSON_GetObjectItem(data,"forecast");
                        if(cJSON_IsArray(forecast))
                        {
                            cJSON *today  =cJSON_GetArrayItem(forecast,0);
                            if(today)
                            {
                                cJSON *type =cJSON_GetObjectItem(today,"type");
                                if(cJSON_IsString(type))
                                {
                                    strncpy(g_weather_data.weather,type->valuestring,sizeof(g_weather_data.weather)-1);
                                    ESP_LOGI(TAG,"今日天气 : %s",type->valuestring);
                                }
                            }
                        }
                    }
                    ESP_LOGI(TAG, "date=%s time=%s", g_weather_data.date, g_weather_data.time);
                    cJSON_Delete(root);
                    ui_event_post_weather(g_weather_data.city, g_weather_data.weather, g_weather_data.temp, g_weather_data.humd, g_weather_data.date, g_weather_data.time);
                
                }else
                {
                    ESP_LOGE(TAG,"JSON 解析失败 ");
                }
                free(output_buffer);
                output_buffer =NULL;
                output_len =0;
                
            }
        break;
        case HTTP_EVENT_ERROR :
            ESP_LOGI(TAG,"HTTP 请求发生错误");
            if(output_buffer != NULL)
            {
                free(output_buffer);
                output_buffer =NULL;
                output_len =0;
            }
            break;
        default:
        break;
    }
    return ESP_OK;
}





void fetch_weather_http(void)
{
    esp_http_client_config_t config =
    {
        .url = "http://t.weather.itboy.net/api/weather/city/101280101",
        .event_handler =http_event_hander,
        .timeout_ms =5000,
        /*函数指针，使用的时候会自动使用内置证书包验证服务器*/
        .crt_bundle_attach =esp_crt_bundle_attach,

    };
    esp_http_client_handle_t client =esp_http_client_init(&config);

    esp_err_t err =esp_http_client_perform(client);
    if(err == ESP_OK )
    {
        int status_code =esp_http_client_get_status_code(client);
        ESP_LOGI(TAG,"HTTP 状态码 : %d",status_code);
    }else
    {
        ESP_LOGI(TAG,"HTTP 请求失败: %s",esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);

}


