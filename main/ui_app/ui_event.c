#include "ui_event.h"
#include "ui_home.h"
#include "ui_wifi.h"
#include "esp_log.h"

#include <stdio.h>
#include <string.h>

#define TAG "UI_EVT"
#define UI_EVENT_QUEUE_LEN 4

typedef enum {
    UI_EVT_WIFI_SCAN_DONE = 0,
    UI_EVT_WIFI_CONNECTED,
    UI_EVT_WIFI_FAILED,
    UI_EVT_WEATHER,
} ui_event_type_t;

typedef struct {
    ui_event_type_t type;
    union {
        struct {
            wifi_ap_record_t records[WIFI_SCAN_MAX_AP_NUM];
            uint16_t count;
        } scan;
        struct {
            char ip[16];
            char ssid[33];
        } conn;
        struct {
            char city[32];
            char weather[32];
            char date[32];
            char time_text[16];
            int temp_c;
            int humidity;
        } weather;
    } data;
} ui_event_t;

static QueueHandle_t s_ui_queue = NULL;

static bool ui_event_post(const ui_event_t *event)
{
    if (s_ui_queue == NULL) {
        ESP_LOGW(TAG, "UI queue not initialized, event dropped");
        return false;
    }
    if (xQueueSend(s_ui_queue, event, 0) != pdTRUE) {
        ESP_LOGW(TAG, "UI queue full, event dropped");
        return false;
    }
    return true;
}

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    if (dst_size == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = 0;
        return;
    }
    snprintf(dst, dst_size, "%s", src);
}

void ui_event_init(void)
{
    if (s_ui_queue == NULL) {
        s_ui_queue = xQueueCreate(UI_EVENT_QUEUE_LEN, sizeof(ui_event_t));
        if (s_ui_queue == NULL) {
            ESP_LOGE(TAG, "failed to create UI event queue");
        }
    }
}

bool ui_event_post_wifi_scan_done(const wifi_ap_record_t *records, uint16_t count)
{
    ui_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = UI_EVT_WIFI_SCAN_DONE;
    if (records != NULL) {
        if (count > WIFI_SCAN_MAX_AP_NUM) {
            count = WIFI_SCAN_MAX_AP_NUM;
        }
        event.data.scan.count = count;
        memcpy(event.data.scan.records, records, count * sizeof(wifi_ap_record_t));
    }
    return ui_event_post(&event);
}

bool ui_event_post_wifi_connected(const char *ip, const char *ssid)
{
    ui_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = UI_EVT_WIFI_CONNECTED;
    copy_text(event.data.conn.ip, sizeof(event.data.conn.ip), ip);
    copy_text(event.data.conn.ssid, sizeof(event.data.conn.ssid), ssid);
    return ui_event_post(&event);
}

bool ui_event_post_wifi_failed(void)
{
    ui_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = UI_EVT_WIFI_FAILED;
    return ui_event_post(&event);
}

bool ui_event_post_weather(const char *city, const char *weather,
                           int temp_c, int humidity,
                           const char *date, const char *time_text)
{
    ui_event_t event;
    memset(&event, 0, sizeof(event));
    event.type = UI_EVT_WEATHER;
    copy_text(event.data.weather.city, sizeof(event.data.weather.city), city);
    copy_text(event.data.weather.weather, sizeof(event.data.weather.weather), weather);
    copy_text(event.data.weather.date, sizeof(event.data.weather.date), date);
    copy_text(event.data.weather.time_text, sizeof(event.data.weather.time_text), time_text);
    event.data.weather.temp_c = temp_c;
    event.data.weather.humidity = humidity;
    return ui_event_post(&event);
}

void ui_event_process(void)
{
    if (s_ui_queue == NULL) {
        return;
    }

    ui_event_t event;
    while (xQueueReceive(s_ui_queue, &event, 0) == pdTRUE) {
        switch (event.type) {
            case UI_EVT_WIFI_SCAN_DONE:
                ui_wifi_ap_clear();
                for (uint16_t i = 0; i < event.data.scan.count; i++) {
                    const wifi_ap_record_t *ap = &event.data.scan.records[i];
                    ui_wifi_ap_add((const char *)ap->ssid, ap->rssi,
                                   ap->authmode != WIFI_AUTH_OPEN);
                }
                break;

            case UI_EVT_WIFI_CONNECTED:
                ui_wifi_set_ip(event.data.conn.ip);
                ui_wifi_set_ssid(event.data.conn.ssid);
                ui_wifi_set_state(UI_WIFI_ST_CONNECTED);
                break;

            case UI_EVT_WIFI_FAILED:
                ui_wifi_set_state(UI_WIFI_ST_FAILED);
                break;

            case UI_EVT_WEATHER:
                ui_home_set_weather(event.data.weather.city,
                                    event.data.weather.weather,
                                    event.data.weather.temp_c,
                                    event.data.weather.humidity);
                ui_home_set_clock(event.data.weather.time_text,
                                  event.data.weather.date);
                break;

            default:
                break;
        }
    }
}