#include "wifi_scan.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi_default.h"
#include "lvgl/lvgl.h"
#include "ui_wifi.h"
#include "ui_event.h"

#include "task_app.h"
#include "wifi_mqtt.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "wifi_scan";

static wifi_ap_record_t s_scan_recs[WIFI_SCAN_MAX_AP_NUM];
static uint16_t         s_scan_num;




/* ============================ 连接状态 -> 刷界面 ============================
 * 事件回调跑在【事件循环任务】里，不能直接碰 LVGL，改用 ui_event 队列交给 LVGL 任务处理 */
static char s_ip_str[16];
static char s_connected_ssid[33];

/* ============================ WiFi 事件（连接/断开/拿IP） ============================ */
static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;

    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "got ip: %s", s_ip_str);
        ESP_LOGI(TAG, "Web UI: http://%s/", s_ip_str);
        wifi_mqtt_init();
        TaskHandle_t h = wifi_task_handle_get();
        if (h)
        { 
           xTaskNotifyGive(h);
        }
        
       
        ui_event_post_wifi_connected(s_ip_str, s_connected_ssid);

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "sta connected, waiting for ip ...");

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)data;
        ESP_LOGW(TAG, "sta disconnected, reason=%d", ev ? ev->reason : -1);
        TaskHandle_t h = wifi_task_handle_get();
        if (h)
        { 
           xTaskNotify(h,WIFI_NOTIFY_DISCON,eSetBits);
        }
        ui_event_post_wifi_failed();
    }
}

/**
 * @brief 连接指定 AP（开放 AP 传空密码）
 */
esp_err_t wifi_sta_connect(const char *ssid, const char *pwd)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t cfg = { 0 };
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid) - 1);
     
    if (pwd != NULL && pwd[0] != '\0') {
        strncpy((char *)cfg.sta.password, pwd, sizeof(cfg.sta.password) - 1);
        cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;    /* 有密码：至少 WPA2 */
    } else {
        cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;        /* 开放 AP */
    }

    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_config failed: %s", esp_err_to_name(err));
        return err;
    }

   
    snprintf(s_connected_ssid, sizeof(s_connected_ssid), "%s", ssid);
    esp_wifi_disconnect();              /* 先断开旧的(没连上时这个调用不产生事件) */
    err = esp_wifi_connect();
    ESP_LOGI(TAG, "connect [%s] -> %s", ssid, esp_err_to_name(err));
    return err;
}

static void on_scan_done(void *arg,esp_event_base_t base,int32_t id,void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
    uint16_t n =WIFI_SCAN_MAX_AP_NUM;
    esp_err_t err =esp_wifi_scan_get_ap_records(&n,s_scan_recs);
    if(err != ESP_OK)
    {
        ESP_LOGE("SCAM WIFI","get_ap_records failed :%s",esp_err_to_name(err));
        return;
    }
    s_scan_num =n;
    ui_event_post_wifi_scan_done(s_scan_recs, s_scan_num);
}


esp_err_t wifi_scan_init(void)
{
    esp_err_t err =nvs_flash_init();//用它保存校准数据
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t * netif = esp_netif_create_default_wifi_sta();
    if(netif ==NULL)
    {
    ESP_LOGE("WIFI SCAN","netif init fail\r\n");
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
     
    err =esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_NONE);
    if(err != ESP_OK)
    {
        ESP_LOGI(TAG, "Failed to start WiFi scan: %s", esp_err_to_name(err));
    }
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,WIFI_EVENT_SCAN_DONE,&on_scan_done,NULL,NULL));

    /* 连接 / 断开 / 拿到 IP 的事件(用来把界面刷成 已连接+IP / 失败) */
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED,    &on_wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &on_wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,   IP_EVENT_STA_GOT_IP,         &on_wifi_event, NULL, NULL));
    

    return err;  // 成功启动扫描
}

esp_err_t wifi_scan_once(wifi_scan_item_t *ap_records, uint16_t *ap_count,uint16_t max_ap_count)
{
    static wifi_ap_record_t ap_info[WIFI_SCAN_MAX_AP_NUM];
    if(ap_records == NULL || ap_count ==NULL || *ap_count == 0)
    {
        return ESP_ERR_INVALID_ARG;

    }
    wifi_scan_config_t scan ={0};
    esp_err_t err = esp_wifi_scan_start(&scan,true);
    if(err != ESP_OK)
    {
        return err;
    }
    uint16_t n = max_ap_count  < WIFI_SCAN_MAX_AP_NUM ? max_ap_count : WIFI_SCAN_MAX_AP_NUM;
    err = esp_wifi_scan_get_ap_records(&n, ap_info);
    if(err != ESP_OK)
    {
        return err;
    }

    for(uint16_t i = 0; i < n; i++)
    {
        memset(&ap_records[i], 0, sizeof(wifi_scan_item_t));
        strncpy(ap_records[i].ssid, (const char *)ap_info[i].ssid, sizeof(ap_records[i].ssid) - 1);
        ap_records[i].rssi = ap_info[i].rssi;
        ap_records[i].secure = (ap_info[i].authmode != WIFI_AUTH_OPEN);
    }
    *ap_count = n;
    return ESP_OK;
}



esp_err_t wifi_start_scan(void)
{
    esp_err_t err;

    wifi_scan_config_t cfg ={0};
    cfg.show_hidden =false;
    err = esp_wifi_scan_start(&cfg,false);
    return err;

}

