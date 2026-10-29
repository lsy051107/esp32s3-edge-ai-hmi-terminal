/**
 ****************************************************************************************************
 * @file        task_app.c
 * @brief       应用任务实现：任务创建集中在 task_app_init()，main 只负责编排
 ****************************************************************************************************
 */

#include "task_app.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "led.h"

#include "esp_log.h"
#include "temp_sensor.h"
#include "wifi_tcp.h"
#include "lvgl/lvgl.h"

#include "wifi_udp.h"       /* wifi_udp_init()          */
#include "wifi_scan.h"      /* WIFI_NOTIFY_DISCON       */
#include "lwip/inet.h"      /* inet_ntoa_r()            */

#define TAG "TASK_APP"

/* 任务统一配置，方便后续调整 */
#define APP_TASK_PRIO     3
#define APP_TASK_STACK    4096
#define APP_TASK_CORE_0   0
#define APP_TASK_CORE_1   1

static TaskHandle_t      wifi_scan_handle   = NULL;
static TaskHandle_t      s_inter_temp_catch_handle   = NULL;
static TaskHandle_t      s_lvgl_task    = NULL;
static TaskHandle_t      s_task_on_gonging_handle = NULL;
static SemaphoreHandle_t s_result_ready = NULL;

/* 任务间共享数据（示例：send1 生产、send2 消费） */
static volatile int s_result = 0;

/**
 * @brief send1 任务：生产数据后释放信号量通知 send2
 */
/**
 * @brief send1 任务：生产数据后释放信号量通知 send2
 */
static void wifi_scan_task(void *pvParameters)
{
    (void)pvParameters;

    uint32_t notify_val = 0;

    ESP_LOGI(TAG, "[DBG] wifi_scan_task: waiting for notify ...");   /* [DBG] */

    while (1) {
        /* 一直等 wifi_scan.c 的事件回调发来的通知（portMAX_DELAY = 阻塞等待，本任务自己阻塞没关系） */
        if (xTaskNotifyWait(0, 0xFFFFFFFF, &notify_val, portMAX_DELAY) == pdTRUE) {
            ESP_LOGI(TAG, "[DBG] notify=0x%08X", (unsigned)notify_val);   /* [DBG] */

            if (notify_val & WIFI_NOTIFY_DISCON) {
                /* ---- 断开：清掉状态（UDP 任务会看到 s_sock 状态自己等待/丢掉发送） ---- */
                ESP_LOGW(TAG, "wifi disconnected");

            } else {
                /* ---- 收到 IP：初始化 UDP（内部会创建 发送 + 接收 两个任务） ---- */
                char ip[16] = {0};
                struct in_addr a;
                a.s_addr = notify_val;                  /* 已经是网络字节序，不要再 htonl */
                inet_ntoa_r(a, ip, sizeof(ip));

                ESP_LOGI(TAG, "got ip %s -> wifi_udp_init()", ip);
                // wifi_udp_init(ip, "172.20.10.2", NULL);  /* ← 目标 IP 按你的接收端改 */
                wifi_tcp_init();
            }
        }
    }
}

/**
 * @brief send2 任务：等待信号量后消费数据
 */
static void inter_temp_catch_task(void *pvParameters)
{
    (void)pvParameters;

   

    while (1) {


        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/**
 * @brief LVGL 任务：周期性调用 lv_task_handler 刷新界面
 */
static void lvgl_task(void *pvParameters)
{
    (void)pvParameters;


    while (1) {
        uint32_t time_till_next = lv_task_handler();
        vTaskDelay(pdMS_TO_TICKS(time_till_next));
    }
}

/**
 * @brief receive 任务：预留的数据接收任务
 */
static void task_on_gonging_task(void *pvParameters)
{
    (void)pvParameters;

    while (1) {
        LED_TOGGLE();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/**
 * @brief 统一的任务创建封装，避免重复的样板代码
 */
static void app_task_create(TaskFunction_t fn, const char *name,
                            TaskHandle_t *handle, BaseType_t core_id)
{
    if (xTaskCreatePinnedToCore(fn, name, APP_TASK_STACK, NULL,
                                APP_TASK_PRIO, handle, core_id) != pdPASS) {
        ESP_LOGE(TAG, "%s creation failed", name);
    }
}

/**
 * @brief 取 WiFi 任务句柄
 * @return 任务句柄；任务还没创建时返回 NULL
 * @note   wifi_scan.c 的事件回调里用它做 xTaskNotify（把 IP / 断开事件通知给 WiFi 任务）
 */
TaskHandle_t wifi_task_handle_get(void)
{
    return wifi_scan_handle;
}

/**
 * @brief 创建同步原语与所有应用任务
 */
void task_app_init(void)
{
    s_result_ready = xSemaphoreCreateBinary();
    configASSERT(s_result_ready != NULL);

    app_task_create(wifi_scan_task,   "wifi_scan_task",   &wifi_scan_handle,   APP_TASK_CORE_0);
    app_task_create(inter_temp_catch_task,   "inter_temp_catch_task",   &s_inter_temp_catch_handle,   APP_TASK_CORE_1);
    xTaskCreatePinnedToCore(lvgl_task,    "lvgl_task",4096, NULL,5, &s_lvgl_task,    APP_TASK_CORE_1);
    app_task_create(task_on_gonging_task, "task_on_gonging_task", &s_task_on_gonging_handle, APP_TASK_CORE_1);
}