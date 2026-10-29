#include "wifi_tcp.h"
//-----------c库文件---------------------
#include "esp_wifi.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
//----------FREERTOS------------------------
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
//-----------lwip-------------------------- 
#include "lwip/sockets.h"
#include "lwip/err.h"
#include "lwip/sys.h"
#include <lwip/netdb.h>
#include "esp_log.h" 

#include <errno.h>

#define ADDR_IP "172.20.10.2"
static char *TAG ="WIFI_TCP";

static TaskHandle_t tcp_recv_task_handle;
static TaskHandle_t tcp_send_task_handle;

static EventGroupHandle_t s_tcp_event_group_handle;
#define TCP_CONNECTED_BIT BIT0

static QueueHandle_t s_tcp_queue_handle;
#define TCP_SEND_BUF_SIZE 128

static int s_tcp_sock = -1;

void tcp_recv_task(void *pvparam)
{
    struct sockaddr_in dest_addr;
    dest_addr.sin_family =AF_INET;
    dest_addr.sin_port =htons(8082);
    inet_pton(AF_INET,ADDR_IP,&dest_addr.sin_addr);

    while (1)
    {
    s_tcp_sock = socket(AF_INET,SOCK_STREAM,0);
    if (s_tcp_sock < 0)
    {
      ESP_LOGE(TAG,"socket create failure");
    }
    if (connect(s_tcp_sock,(struct sockaddr *)&dest_addr,sizeof(dest_addr))!=0)
    {
       ESP_LOGE(TAG,"connect failed ,retry....");
       close(s_tcp_sock);
       s_tcp_sock =-1;
       vTaskDelay(pdMS_TO_TICKS(3000));
       continue;
    }
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    setsockopt(s_tcp_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    //----------连接成功，发送已连接标志位----------------
    ESP_LOGI(TAG,"connect to server !");
    xEventGroupSetBits(s_tcp_event_group_handle,TCP_CONNECTED_BIT);

    char rx_buf[128];

        while (1)
        {
            int len =recv(s_tcp_sock,rx_buf,sizeof(rx_buf)-1,0);
            if(len<=0)
            {
                if( errno == EAGAIN || errno ==EWOULDBLOCK)
                {
                    continue;
                }else
                {
                   ESP_LOGW(TAG,"DISconnected or error!");
                    break; 
                }
                
            }
            rx_buf[len] ='\0';
            ESP_LOGI(TAG,"Recv :%s",rx_buf);
        }
        xEventGroupClearBits(s_tcp_event_group_handle,TCP_CONNECTED_BIT);
        if(s_tcp_sock >=0)
        {
            close(s_tcp_sock);
            s_tcp_sock=-1;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));//延时1s再进行重新连接

    }
    

}


void tcp_send_task(void *pvparam)
{
    char send_buf[TCP_SEND_BUF_SIZE];

    while (1)
    {   
        if(xQueueReceive(s_tcp_queue_handle,send_buf,portMAX_DELAY)==pdTRUE)
        {
            EventBits_t bits =xEventGroupGetBits(s_tcp_event_group_handle);
            if((bits & TCP_CONNECTED_BIT) ==0)
            {
                ESP_LOGW(TAG,"not connected ,drop data :%s",send_buf);
                continue;//没连接上，直接丢弃
            }

             int err =send(s_tcp_sock,send_buf,strlen(send_buf),0);
            if (err <0)
            {
            ESP_LOGE(TAG,"TCP send failed!");
            }else
            {
                ESP_LOGI(TAG,"Sent :%s",send_buf);
            }
        }
       
        
    }
    
}


void wifi_tcp_init(void)
{
    s_tcp_event_group_handle = xEventGroupCreate();
    s_tcp_queue_handle =xQueueCreate(5,TCP_SEND_BUF_SIZE);


    xTaskCreatePinnedToCore(tcp_recv_task,"tcp_recv_task",4096,NULL,4,&tcp_recv_task_handle,0);
    xTaskCreatePinnedToCore(tcp_send_task,"tcp_send_task",4096,NULL,4,&tcp_send_task_handle,0);
}


void tcp_send_data(const char *data)//对外的发送数据接口，给发送任务发送队列数据
{
    if(s_tcp_queue_handle)
    {
        xQueueSend(s_tcp_queue_handle,data,0);
    }

}
