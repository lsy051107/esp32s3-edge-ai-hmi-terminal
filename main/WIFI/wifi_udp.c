#include "wifi_udp.h"
//---------b标准c库------------------------
#include "esp_wifi.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
//----------FREERTOS------------------------
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
//------------lwip socket(UDP 核心)-----------
#include "lwip/sockets.h"
#include "lwip/err.h"
#include "lwip/sys.h"
#include <lwip/netdb.h>
//----------ESP-IDF 系统日志/网络，
#include "esp_log.h"
#include <errno.h>


static const char *TAG = "WIFI_UDP";

#define  IP_ADDR   "172.20.10.2"
#define LWIP_RX_BUFSIZE   200        //最大接收数据长度
#define LWIP_PORT          8080      //连接的本地端口号
#define LWIP_SEND_TASK_PRIO   4      //发送线程的优先级
//-------------内部标志位--------------------------
#define LWIP_SEND_DATA      0x01

/* ============================ [DBG] 调试开关 ============================
 * WIFI_UDP_DBG_AUTO_SEND = 1：让发送任务每秒自动置一次 LWIP_SEND_DATA，
 *                             用来验证"UDP 通路是否能发出去"。
 *                             等你自己触发发送的逻辑写好，把它改成 0 即可。
 * ===================================================================== */
#define WIFI_UDP_DBG_AUTO_SEND   1

/* 【纠错①】两个任务函数的声明放在"使用之前"（原来 lwip_data_send/recv 先用了它们，
 *          函数定义在后面 -> 'undeclared'） */
void lwip_send_task(void * pvParameters);
void lwip_recv_task(void * pvParameters);

static TaskHandle_t lwip_send_handle;
static TaskHandle_t lwip_recv_handle;
static udp_recv_cb_t s_recv_cb =NULL;       //
static volatile uint8_t s_send_flag =0;

static int s_sock =-1;
static struct sockaddr_in s_dest_addr;  //目标地址的结构体声明
static bool s_ready =false;             //初始化状态
static char s_send_buf[64] = "WIFI UDP DATA\r\n";//发送的数据数组
static uint8_t s_recv_buf[LWIP_RX_BUFSIZE];      //接收的数据数组


void lwip_data_send(void)
{
    xTaskCreatePinnedToCore(lwip_send_task ,"lwip_send_task",4096,NULL,LWIP_SEND_TASK_PRIO,&lwip_send_handle,0);
    ESP_LOGI(TAG,"[DBG] send task created, handle=%p (NULL=创建失败)",(void *)lwip_send_handle);   /* [DBG] */
}
void lwip_data_recv(void)
{
    xTaskCreatePinnedToCore(lwip_recv_task ,"lwip_recv_task",4096,NULL,LWIP_SEND_TASK_PRIO,&lwip_recv_handle,0);
    ESP_LOGI(TAG,"[DBG] recv task created, handle=%p (NULL=创建失败)",(void *)lwip_recv_handle);   /* [DBG] */
}

/**
 * @brief 发送数据发送函数
 * @param pvParameters :传入参数（未使用）
 * @retval 无
 */
void lwip_send_task(void * pvParameters)
{
    (void)pvParameters;             /* 【纠错②】原来 pvParameters = pvParameters; 无意义 */

    uint32_t dbg_tick = 0;
    ESP_LOGI(TAG,"[DBG] send task running: s_sock=%d flag=0x%02X",s_sock,s_send_flag);   /* [DBG] */

    while (1)
    {
       dbg_tick++;

       /* [DBG] 每约 2 秒报告一次：任务活着、socket 状态、发送标志 */
       if((dbg_tick % 20) == 0)
       {
           ESP_LOGI(TAG,"[DBG] send alive: s_sock=%d flag=0x%02X",s_sock,s_send_flag);
       }
#if WIFI_UDP_DBG_AUTO_SEND
       /* [DBG] 每秒自动置位一次，验证 UDP 能不能发出去 */
       if((dbg_tick % 10) == 0)
       {
           s_send_flag |= LWIP_SEND_DATA;
       }
#endif

       if(s_send_flag & LWIP_SEND_DATA)
       {
        if(s_sock >=0)
        {
            ESP_LOGI(TAG,"[DBG] try sendto: %s -> %s:%d",
                     s_send_buf,
                     inet_ntoa(s_dest_addr.sin_addr),
                     ntohs(s_dest_addr.sin_port));   /* [DBG] */
            int sent =sendto(s_sock,
                            s_send_buf,
                            strlen(s_send_buf),
                            0,
                            (struct sockaddr *)&s_dest_addr,
                            sizeof(s_dest_addr));
            if(sent < 0)
            {
                ESP_LOGI(TAG,"sendto failed:errno=%d",errno);
            }else{
                ESP_LOGI(TAG,"sent %d bytes to %s:%d",
                                        sent,
                                    inet_ntoa(s_dest_addr.sin_addr),
                                ntohs(s_dest_addr.sin_port));
            }
        }else
        {
            ESP_LOGW(TAG,"socket not ready ,drop send");
        }
        s_send_flag &= ~LWIP_SEND_DATA;
       }
       vTaskDelay(100);
    }
    
}

void lwip_recv_task(void *pvParameters)
{
    (void)pvParameters;             /* 【纠错②】同上 */

    struct sockaddr_in from_addr;
    socklen_t from_len;

    ESP_LOGI(TAG,"[DBG] recv task running: s_sock=%d",s_sock);   /* [DBG] */

    while (1)
    {
        if(s_sock < 0)
        {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        memset(s_recv_buf,0,sizeof(s_recv_buf));
        memset(&from_addr,0,sizeof(from_addr));
        from_len =sizeof(from_addr);

        int len =recvfrom(s_sock,
                            s_recv_buf,
                            sizeof(s_recv_buf)-1,
                            0,
                        (struct sockaddr *)&from_addr,
                            &from_len);
                    
        if (len > 0)
        {
            s_recv_buf[len] ='\0';

            char from_ip[16] ={0};
            inet_ntoa_r(from_addr.sin_addr,from_ip,sizeof(from_ip));
            int from_port =ntohs(from_addr.sin_port);

            ESP_LOGI(TAG,"recv %d bytes from %s:%d:%s",
                            len,from_ip,from_port,(char *)s_recv_buf);

            if(s_recv_cb)
            {
                s_recv_cb((const char *)s_recv_buf,len,from_ip,from_port);
            }
        }else if(len <0 )
        {
            if(errno != EAGAIN &&errno !=EWOULDBLOCK)
            {
                ESP_LOGW(TAG,"recvfrom failed :errno =%d",errno);   /* 【纠错③】原来拼成 EPS_LOGW */
            }
        }
        
        
       vTaskDelay(pdMS_TO_TICKS(50));
    }
    
}

int wifi_udp_init(const char *local_ip,const char *dest_ip,udp_recv_cb_t recv_cb)
{
    ESP_LOGI(TAG,"[DBG] wifi_udp_init: local=%s dest=%s",local_ip?local_ip:"?",dest_ip?dest_ip:"(null)");   /* [DBG] */

    if(dest_ip ==NULL ||dest_ip[0] =='\0')
    {
        ESP_LOGE(TAG,"dest_ip is empty");
        return -1;
    }
    //1.创建UDP socket
    s_sock = socket(AF_INET,SOCK_DGRAM,0);//1.AP_INET 使用IPv4 2.SOCK_DGRAM  数据报 SOCK_STREAM 就是TCP  3.协议自动选择 0
    if(s_sock <0)
    {
        ESP_LOGE(TAG,"sock failed :erron =%d",errno);
        return -1;
    }
    ESP_LOGI(TAG,"[DBG] socket()=%d",s_sock);   /* [DBG] */
    //2.绑定本地端口
    struct sockaddr_in local_addr;
    memset(&local_addr,0,sizeof(local_addr));//先清空整段数据段
    local_addr.sin_family   =AF_INET;
    local_addr.sin_port     =htons(LWIP_PORT);
    local_addr.sin_addr.s_addr =htonl(INADDR_ANY);

    if(bind(s_sock,(struct sockaddr *)&local_addr,sizeof(local_addr))<0)
    {

         ESP_LOGE(TAG, "bind failed: errno=%d", errno);
         close(s_sock);
         return -1;
    }
    ESP_LOGI(TAG,"[DBG] bind ok, local port=%d",LWIP_PORT);   /* [DBG] */

    memset(&s_dest_addr,0,sizeof(s_dest_addr));
    s_dest_addr.sin_family =AF_INET;
    s_dest_addr.sin_port =htons(LWIP_PORT);
    if(inet_pton(AF_INET,dest_ip,&s_dest_addr.sin_addr)!=1)
    {
        ESP_LOGE(TAG,"invalid dest_ip :%s",dest_ip);
        close(s_sock);
        s_sock =-1;
        return -1;
    }
    //保存回调函数
    // s_recv_cb =recv_cb;
    s_ready =true;
    ESP_LOGI(TAG,"[DBG] dest ok %s:%d, creating tasks ...",dest_ip,LWIP_PORT);   /* [DBG] */
    lwip_data_send();
    lwip_data_recv();
    ESP_LOGI(TAG,"udp ready:local:%s:%d   dest =%s:%d",local_ip?local_ip:"?",LWIP_PORT,dest_ip,LWIP_PORT);
    s_send_flag |=LWIP_SEND_DATA;
    return 0;

}