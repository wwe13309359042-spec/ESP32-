#pragma once

#include "esp_err.h"
#include "event_bus.h"

typedef enum {
    PAGE_BOOT = 0,
    PAGE_WATCHFACE,
    PAGE_APP_DRAWER,
    PAGE_QUICK_PANEL,
    PAGE_SETTINGS,
    PAGE_COUNT
} launcher_page_t;

esp_err_t launcher_core_init(void);

void launcher_navigate(launcher_page_t page);

void launcher_go_back(void);

launcher_page_t launcher_get_current_page(void);

void launcher_handle_event(watch_event_type_t event);
