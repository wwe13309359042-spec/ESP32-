#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"

typedef struct {
    uint16_t x;
    uint16_t y;
    uint8_t  id;
    bool     pressed;
} touch_point_t;

typedef struct {
    uint8_t count;
    touch_point_t points[2];
} touch_data_t;

typedef struct {
    esp_err_t (*init)(void);
    esp_err_t (*read)(touch_data_t *data);
} touch_driver_t;

/* 底层初始化 / 读取（原始坐标，未做方向映射） */
esp_err_t touch_manager_init(void);
esp_err_t touch_manager_read(touch_data_t *data);

/* 注册 LVGL 触摸输入设备（在 lv_init 之后调用一次） */
esp_err_t touch_indev_init(void);

/* 取最近一帧已映射到屏幕坐标系的触点（供手势引擎使用） */
void touch_manager_latest(touch_data_t *data);

/* 坐标方向映射：把触摸原生坐标换算到 320x240 横屏坐标 */
void touch_map_coords(uint16_t *x, uint16_t *y);

void touch_manager_register_driver(const touch_driver_t *driver);
