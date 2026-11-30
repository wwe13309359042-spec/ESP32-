#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"
#include "driver/spi_common.h"

typedef struct {
    const char *model_name;
    const char *source_os;
    const char *launcher_version;

    uint16_t screen_width;
    uint16_t screen_height;

    bool has_touch;
    bool has_rotary_encoder;
    bool has_button;
    bool has_gps;
    bool has_wifi;
    bool has_ble;
    bool has_audio;
} watch_profile_t;

extern const watch_profile_t profile_esp32s3_st7789;

/* =========================================================================
 * NiceMCU-S3-2.8IPS 板级引脚（来源：官方原理图 NICEMCU-S3-2.8IPS_V1.0.pdf
 * 与板级工程 main/boards/nicemcu-s3-2.8ips/config.h，已核对一致）
 * 主控 XH-S3E：ESP32-S3 N16R8，16MB Flash / 8MB Octal PSRAM
 * ========================================================================= */

/* 屏幕 ST7789P3，SPI2_HOST，物理 320x240 横屏 */
#define WATCH_SCREEN_WIDTH  320
#define WATCH_SCREEN_HEIGHT 240

#define WATCH_LCD_SPI_HOST SPI2_HOST

#define WATCH_PIN_LCD_MOSI  GPIO_NUM_11
#define WATCH_PIN_LCD_SCLK  GPIO_NUM_12
#define WATCH_PIN_LCD_CS    GPIO_NUM_10
#define WATCH_PIN_LCD_DC    GPIO_NUM_9
#define WATCH_PIN_LCD_RST   GPIO_NUM_NC   /* 无独立复位脚，跟随 ESP_RST */
#define WATCH_PIN_LCD_BL    GPIO_NUM_45

/* 面板方向 / 显示参数（与官方板级配置一致） */
#define WATCH_LCD_SWAP_XY      true
#define WATCH_LCD_MIRROR_X     true
#define WATCH_LCD_MIRROR_Y     false
#define WATCH_LCD_INVERT_COLOR true

/* 电容触摸 T6336G / FT6336 兼容类，I2C，地址 0x38 */
#define WATCH_PIN_TOUCH_SDA GPIO_NUM_17
#define WATCH_PIN_TOUCH_SCL GPIO_NUM_18
#define WATCH_PIN_TOUCH_INT GPIO_NUM_8
#define WATCH_PIN_TOUCH_RST GPIO_NUM_NC   /* 无独立复位脚，跟随 ESP_RST */
#define WATCH_TOUCH_I2C_ADDR 0x38
#define WATCH_TOUCH_I2C_PORT  I2C_NUM_0
#define WATCH_TOUCH_I2C_FREQ  (400000)

/* 电池电压检测：GPIO1 = ADC1_CH0 */
#define WATCH_PIN_BAT_ADC   GPIO_NUM_1
#define WATCH_BAT_ADC_UNIT  ADC_UNIT_1
#define WATCH_BAT_ADC_CH    ADC_CHANNEL_0

/* 分压比校准：Vbat = Vadc * WATCH_BAT_DIVIDER_RATIO；
 * 原理图为 1MΩ + 1MΩ 分压，比值 2.0；实测偏差再按万用表读数调整 */
#define WATCH_BAT_DIVIDER_RATIO  2.0f
#define WATCH_BAT_EMPTY_MV   3000
#define WATCH_BAT_FULL_MV    4200

/* BOOT 按键 / WS2812（预留，本工程暂未使用） */
#define WATCH_PIN_BOOT      GPIO_NUM_0
#define WATCH_PIN_WS2812    GPIO_NUM_42
