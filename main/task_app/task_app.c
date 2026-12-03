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
#include "http_get_temp.h"
#include "ui_event.h"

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


    ESP_LOGI(TAG, "wifi http geting-----");   /* [DBG] */
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    while (1)
    {
      ESP_LOGI("WIFI TASK ","开始获取天气.....");
        fetch_weather_http();
        vTaskDelay(3600000);
    }
    
    
}



/**
 * @brief LVGL 任务：周期性调用 lv_task_handler 刷新界面
 */
static void lvgl_task(void *pvParameters)
{
    (void)pvParameters;


    while (1) {
        /* All UI updates are drained here, in the LVGL task context. */
        ui_event_process();

        uint32_t time_till_next = lv_task_handler();
        if (time_till_next == 0xFFFFFFFFu) {
            time_till_next = 100;
        }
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
    ui_event_init();

    s_result_ready = xSemaphoreCreateBinary();
    configASSERT(s_result_ready != NULL);

    app_task_create(wifi_scan_task,   "wifi_scan_task",   &wifi_scan_handle,   APP_TASK_CORE_0);
    xTaskCreatePinnedToCore(lvgl_task,    "lvgl_task",6144, NULL,5, &s_lvgl_task,    APP_TASK_CORE_1);
    app_task_create(task_on_gonging_task, "task_on_gonging_task", &s_task_on_gonging_handle, APP_TASK_CORE_1);
}
