#include "display.h"
#include "board_config.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_err.h"

#include "driver/gpio.h"
#include "driver/spi_common.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define DRAW_LINES 40

static const char *TAG = "DISPLAY";

static lv_display_t *s_display;
static esp_lcd_panel_handle_t s_panel;
static void *s_buffer1;
static void *s_buffer2;
static SemaphoreHandle_t s_mutex;

/* SPI 刷新：把 LVGL 脏区域通过 ST7789 面板送出 */
static void display_flush_cb(
    lv_display_t *display,
    const lv_area_t *area,
    uint8_t *px_map)
{
    (void)display;

    esp_lcd_panel_draw_bitmap(
        s_panel,
        area->x1, area->y1,
        area->x2, area->y2,
        px_map);

    lv_display_flush_ready(s_display);
}

static void lvgl_tick_cb(void *arg)
{
    (void)arg;
    lv_tick_inc(5);
}

static esp_err_t backlight_init(void)
{
    gpio_config_t bl = {
        .pin_bit_mask = 1ULL << WATCH_PIN_LCD_BL,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&bl));
    gpio_set_level(WATCH_PIN_LCD_BL, 1);   /* 先直接拉高点亮，PWM 调光留待后续 */
    return ESP_OK;
}

static esp_err_t lcd_panel_init(void)
{
    /* 1. SPI2 总线 */
    spi_bus_config_t bus_config = {
        .mosi_io_num = WATCH_PIN_LCD_MOSI,
        .miso_io_num = GPIO_NUM_NC,
        .sclk_io_num = WATCH_PIN_LCD_SCLK,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = WATCH_SCREEN_WIDTH * WATCH_SCREEN_HEIGHT * sizeof(uint16_t)
    };
    ESP_ERROR_CHECK(spi_bus_initialize(WATCH_LCD_SPI_HOST, &bus_config, SPI_DMA_CH_AUTO));

    /* 2. SPI 面板 IO */
    esp_lcd_panel_io_handle_t panel_io = NULL;
    esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = WATCH_PIN_LCD_CS,
        .dc_gpio_num = WATCH_PIN_LCD_DC,
        .spi_mode = 0,
        .pclk_hz = 40 * 1000 * 1000,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(WATCH_LCD_SPI_HOST, &io_config, &panel_io));

    /* 3. ST7789 面板 */
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = WATCH_PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io, &panel_config, &s_panel));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, WATCH_LCD_INVERT_COLOR));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, WATCH_LCD_SWAP_XY));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, WATCH_LCD_MIRROR_X, WATCH_LCD_MIRROR_Y));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));

    return ESP_OK;
}

esp_err_t display_manager_init(void)
{
    lv_init();

    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) {
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(backlight_init());
    ESP_ERROR_CHECK(lcd_panel_init());

    s_display = lv_display_create(WATCH_SCREEN_WIDTH, WATCH_SCREEN_HEIGHT);
    if (!s_display) {
        return ESP_ERR_NO_MEM;
    }

    size_t buffer_size =
        WATCH_SCREEN_WIDTH *
        DRAW_LINES *
        sizeof(lv_color16_t);

    s_buffer1 = heap_caps_malloc(buffer_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_buffer2 = heap_caps_malloc(buffer_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    if (!s_buffer1 || !s_buffer2) {
        return ESP_ERR_NO_MEM;
    }

    lv_display_set_color_format(s_display, LV_COLOR_FORMAT_RGB565);

    lv_display_set_buffers(
        s_display,
        s_buffer1,
        s_buffer2,
        buffer_size,
        LV_DISPLAY_RENDER_MODE_PARTIAL
    );

    lv_display_set_flush_cb(s_display, display_flush_cb);

    const esp_timer_create_args_t timer_args = {
        .callback = lvgl_tick_cb,
        .name = "lvgl_tick"
    };

    esp_timer_handle_t timer;
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer, 5000));

    ESP_LOGI(TAG, "LVGL display initialized (%ux%u, RGB565, partial)",
             WATCH_SCREEN_WIDTH, WATCH_SCREEN_HEIGHT);

    return ESP_OK;
}

lv_display_t *display_get_handle(void)
{
    return s_display;
}

void display_manager_lock(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
}

void display_manager_unlock(void)
{
    xSemaphoreGive(s_mutex);
}
