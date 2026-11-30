#include "touch.h"
#include "board_config.h"

#include "esp_log.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "TOUCH";

/* FT6336 / T6336G 寄存器映射 */
#define FT_REG_CHIP_ID   0x00
#define FT_REG_TD_STATUS 0x02
#define FT_REG_X_H       0x03
#define FT_REG_X_L       0x04
#define FT_REG_Y_H       0x05
#define FT_REG_Y_L       0x06
#define FT_CHIP_ID_EXPECT 0x33

/* 触摸原生（竖屏）分辨率；若上机发现坐标偏移，优先校准这两个值 */
#define TOUCH_NATIVE_W   240
#define TOUCH_NATIVE_H   320

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool s_present = false;

static touch_data_t s_latest;
static SemaphoreHandle_t s_lock;
static lv_indev_t *s_indev;

static esp_err_t ft_read_reg(uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, -1);
}

/* 与面板配置对应：SWAP_XY=true, MIRROR_X=true, MIRROR_Y=false */
void touch_map_coords(uint16_t *x, uint16_t *y)
{
    uint16_t rx = *x;
    uint16_t ry = *y;

    /* 先夹到原生范围 */
    if (rx > TOUCH_NATIVE_W) rx = TOUCH_NATIVE_W - 1;
    if (ry > TOUCH_NATIVE_H) ry = TOUCH_NATIVE_H - 1;

    uint16_t tx, ty;

#if WATCH_LCD_SWAP_XY
    tx = ry;
    ty = rx;
#else
    tx = rx;
    ty = ry;
#endif

#if WATCH_LCD_MIRROR_X
    tx = WATCH_SCREEN_WIDTH - 1 - tx;
#endif
#if WATCH_LCD_MIRROR_Y
    ty = WATCH_SCREEN_HEIGHT - 1 - ty;
#endif

    if (tx > WATCH_SCREEN_WIDTH - 1)  tx = WATCH_SCREEN_WIDTH - 1;
    if (ty > WATCH_SCREEN_HEIGHT - 1) ty = WATCH_SCREEN_HEIGHT - 1;

    *x = tx;
    *y = ty;
}

static esp_err_t ft6336_init(void)
{
    /* INT 中断脚：轮询读取，仅配为带上拉输入 */
    gpio_config_t int_cfg = {
        .pin_bit_mask = 1ULL << WATCH_PIN_TOUCH_INT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&int_cfg));

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = WATCH_TOUCH_I2C_PORT,
        .sda_io_num = WATCH_PIN_TOUCH_SDA,
        .scl_io_num = WATCH_PIN_TOUCH_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(err));
        return err;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = WATCH_TOUCH_I2C_ADDR,
        .sclk_speed = WATCH_TOUCH_I2C_FREQ
    };
    err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C device add failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t chip_id = 0;
    if (ft_read_reg(FT_REG_CHIP_ID, &chip_id, 1) == ESP_OK) {
        ESP_LOGI(TAG, "Touch chip ID: 0x%02X (expect 0x%02X)", chip_id, FT_CHIP_ID_EXPECT);
        s_present = (chip_id == FT_CHIP_ID_EXPECT);
    } else {
        ESP_LOGW(TAG, "Touch chip not responding; touch disabled");
        s_present = false;
    }

    return ESP_OK;
}

static esp_err_t ft6336_read(touch_data_t *data)
{
    if (!data) {
        return ESP_ERR_INVALID_ARG;
    }
    data->count = 0;

    if (!s_present) {
        return ESP_OK;
    }

    uint8_t status = 0;
    if (ft_read_reg(FT_REG_TD_STATUS, &status, 1) != ESP_OK) {
        return ESP_OK;
    }

    uint8_t points = status & 0x0F;
    if (points == 0) {
        return ESP_OK;
    }

    uint8_t buf[4] = {0};
    if (ft_read_reg(FT_REG_X_H, buf, 4) != ESP_OK) {
        return ESP_OK;
    }

    uint16_t x = (uint16_t)(((buf[0] & 0x0F) << 8) | buf[1]);
    uint16_t y = (uint16_t)(((buf[2] & 0x0F) << 8) | buf[3]);

    touch_map_coords(&x, &y);

    data->count = 1;
    data->points[0].id = 0;
    data->points[0].pressed = true;
    data->points[0].x = x;
    data->points[0].y = y;

    return ESP_OK;
}

static const touch_driver_t s_ft6336_driver = {
    .init = ft6336_init,
    .read = ft6336_read
};

static const touch_driver_t *s_driver = &s_ft6336_driver;

static void touch_indev_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    touch_data_t frame;

    if (s_driver->read(&frame) != ESP_OK || frame.count == 0) {
        data->state = LV_INDEV_STATE_RELEASED;
        if (s_lock) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_latest.count = 0;
            xSemaphoreGive(s_lock);
        }
        return;
    }

    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = frame.points[0].x;
    data->point.y = frame.points[0].y;

    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_latest = frame;
        xSemaphoreGive(s_lock);
    }
}

esp_err_t touch_manager_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) {
        return ESP_ERR_NO_MEM;
    }
    s_latest.count = 0;
    return s_driver->init();
}

esp_err_t touch_manager_read(touch_data_t *data)
{
    return s_driver->read(data);
}

esp_err_t touch_indev_init(void)
{
    s_indev = lv_indev_create();
    if (!s_indev) {
        return ESP_ERR_NO_MEM;
    }
    lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_indev, touch_indev_read_cb);
    ESP_LOGI(TAG, "LVGL touch indev registered");
    return ESP_OK;
}

void touch_manager_latest(touch_data_t *data)
{
    if (!data) {
        return;
    }
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        *data = s_latest;
        xSemaphoreGive(s_lock);
    } else {
        data->count = 0;
    }
}

void touch_manager_register_driver(const touch_driver_t *driver)
{
    if (driver && driver->init && driver->read) {
        s_driver = driver;
    }
}
