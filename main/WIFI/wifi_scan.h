#ifndef  __WIFI_SCAN_H
#define  __WIFI_SCAN_H
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi_types.h"

#define WIFI_SCAN_MAX_AP_NUM    20
typedef struct
{
    char ssid[32];          /* AP 名称 */
    int8_t rssi;            /* 信号强度 */
    bool secure;      /* 是否已连接 */
}wifi_scan_item_t;

#define WIFI_NOTIFY_GOT_IP (1<<0)
#define WIFI_NOTIFY_DISCON (1<<1)

esp_err_t wifi_scan_init(void);
esp_err_t wifi_scan_once(wifi_scan_item_t *ap_records, uint16_t *ap_count, uint16_t max_ap_count);

esp_err_t wifi_start_scan(void);

/**
 * @brief 连接指定 AP（开放 AP 传空密码）
 * @param ssid AP 名称
 * @param pwd  密码(开放 AP 传 "" 或 NULL)
 * @note  连接结果由本模块内部处理：拿到 IP 会把界面刷成"已连接+IP"，
 *        断开/失败会刷成 "FAILED"，不需要上层关心。
 */
esp_err_t wifi_sta_connect(const char *ssid, const char *pwd);

#endif