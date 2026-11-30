#pragma once

#include <stdint.h>
#include "esp_err.h"

esp_err_t settings_init(void);

uint8_t settings_get_brightness(void);

esp_err_t settings_set_brightness(uint8_t value);
