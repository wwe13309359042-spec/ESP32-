#pragma once

#include <stdint.h>
#include "esp_err.h"

/* 电池电压检测：ADC 采样 + 分压换算 + 电量百分比估算 */
esp_err_t battery_init(void);

/* 当前电池电压，单位 mV */
uint32_t battery_get_voltage_mv(void);

/* 电量百分比 0~100 */
uint8_t battery_get_percent(void);
