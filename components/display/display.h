#pragma once

#include "esp_err.h"
#include "lvgl.h"

esp_err_t display_manager_init(void);

lv_display_t *display_get_handle(void);

void display_manager_lock(void);
void display_manager_unlock(void);
