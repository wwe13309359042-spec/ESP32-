#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef enum {
    EVENT_NONE = 0,

    EVENT_TOUCH_CLICK,
    EVENT_TOUCH_LONG_PRESS,

    EVENT_SWIPE_LEFT,
    EVENT_SWIPE_RIGHT,
    EVENT_SWIPE_UP,
    EVENT_SWIPE_DOWN,

    EVENT_PAGE_BACK,
    EVENT_SETTINGS_CHANGED

} watch_event_type_t;

typedef struct {
    watch_event_type_t type;
    int32_t x;
    int32_t y;
    int32_t value;
} watch_event_t;

esp_err_t event_bus_init(void);
esp_err_t event_bus_post(const watch_event_t *event);
esp_err_t event_bus_receive(watch_event_t *event);
