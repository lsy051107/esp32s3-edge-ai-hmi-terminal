#ifndef __UI_EVENT_H
#define __UI_EVENT_H

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_wifi_types.h"
#include "wifi_scan.h"

/** Create the UI event queue. Call once before creating the LVGL task. */
void ui_event_init(void);

/** Drain pending UI events. MUST be called from the LVGL task only. */
void ui_event_process(void);

/** Thread-safe producers: safe to call from WiFi/HTTP/event tasks. */
bool ui_event_post_wifi_scan_done(const wifi_ap_record_t *records, uint16_t count);
bool ui_event_post_wifi_connected(const char *ip, const char *ssid);
bool ui_event_post_wifi_failed(void);
bool ui_event_post_weather(const char *city, const char *weather,
                           int temp_c, int humidity,
                           const char *date, const char *time_text);

#endif /* __UI_EVENT_H */