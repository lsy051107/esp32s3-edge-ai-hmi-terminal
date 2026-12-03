/**
 ****************************************************************************************************
 * @file        ui_home.h
 * @brief       Home dashboard page: clock, weather, link status and doorbell shortcut.
 *
 * The page only draws and exposes small data setters.  Network/HTTP/MQTT/WebSocket logic stays
 * outside this module so it can be added step by step later.
 *
 * Thread rule:
 *   All ui_home_set_xxx() functions and ui_home_doorbell_event() must be called from the LVGL task.
 *   If an HTTP/MQTT/GPIO task needs to update this page, send a message to the LVGL task first.
 ****************************************************************************************************
 */

#ifndef __UI_HOME_H
#define __UI_HOME_H

#include <stdbool.h>
#include "lvgl/lvgl.h"

typedef enum {
    UI_HOME_LEVEL_OK = 0,
    UI_HOME_LEVEL_INFO,
    UI_HOME_LEVEL_WARN,
    UI_HOME_LEVEL_ERR
} ui_home_level_t;

/** Called when the user presses the on-screen DOORBELL button with BOOT. */
typedef void (*ui_home_doorbell_cb_t)(void);

/** Register this page.  Called by ui_app_init(). */
void ui_home_init(void);

/** Update the clock/date strings.  Example: "14:32", "2026-11-02 SUN". */
void ui_home_set_clock(const char *time_text, const char *date_text);

/** Update weather values obtained from the web API. */
void ui_home_set_weather(const char *city, const char *condition, int temp_c, int humidity);

/** Update the three link indicators. */
void ui_home_set_link(bool wifi_ok, bool mqtt_ok, bool ws_ok);

/** Update the status line (OK / INFO / WARN / ERR). */
void ui_home_set_alert(const char *text, ui_home_level_t level);

/**
 * Register the doorbell callback.  It runs in the LVGL task and must stay short:
 * enqueue an MQTT publish or set a flag here; do not switch pages inside it.
 */
void ui_home_set_doorbell_cb(ui_home_doorbell_cb_t cb);

/**
 * @brief Trigger the doorbell event: update the status line, call the callback and open camera.
 * @note  Call this from the LVGL task.  A later GPIO/MQTT implementation should enqueue an event
 *        to the LVGL task instead of calling it directly from another FreeRTOS task.
 */
void ui_home_doorbell_event(void);

#endif /* __UI_HOME_H */