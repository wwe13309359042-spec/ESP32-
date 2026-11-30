#pragma once

#include "esp_err.h"

/* 板级初始化：V0.1 仅做日志与 Profile 校验，不触碰未确认 GPIO */
esp_err_t board_init(void);
