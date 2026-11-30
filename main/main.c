#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_err.h"
#include "nvs_flash.h"

#include "app_config.h"
#include "board.h"
#include "board_config.h"
#include "display.h"
#include "touch.h"
#include "event_bus.h"
#include "gesture.h"
#include "launcher.h"
#include "settings.h"
#include "battery.h"

static const char *TAG = "NOEMIE";

static void lvgl_task(void *arg)
{
    ESP_LOGI(TAG, "LVGL task started, fw %s", WATCH_FW_VERSION);

    while (1) {
        display_manager_lock();

        uint32_t wait_ms = lv_timer_handler();

        display_manager_unlock();

        if (wait_ms < 5) {
            wait_ms = 5;
        }
        if (wait_ms > 20) {
            wait_ms = 20;
        }

        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}

static void event_task(void *arg)
{
    watch_event_t event;
    while (1) {
        if (event_bus_receive(&event) == ESP_OK) {
            launcher_handle_event(event.type);
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Noemie Watch starting");

    ESP_ERROR_CHECK(nvs_flash_init());

    ESP_ERROR_CHECK(board_init());
    ESP_ERROR_CHECK(settings_init());
    ESP_ERROR_CHECK(event_bus_init());
    ESP_ERROR_CHECK(display_manager_init());

    /* 以下外设为可选：初始化失败仅告警，不阻塞主界面，避免反复重启 */
    if (touch_manager_init() != ESP_OK) {
        ESP_LOGW(TAG, "Touch init failed, continue without touch");
    }
    if (touch_indev_init() != ESP_OK) {
        ESP_LOGW(TAG, "Touch indev init failed");
    }
    if (battery_init() != ESP_OK) {
        ESP_LOGW(TAG, "Battery ADC init failed, voltage report disabled");
    }
    if (gesture_init() != ESP_OK) {
        ESP_LOGW(TAG, "Gesture init failed");
    }
    ESP_ERROR_CHECK(launcher_core_init());

    ESP_LOGI(TAG, "System initialized");

    xTaskCreate(lvgl_task,  "lvgl_task",  6144, NULL, 5, NULL);
    xTaskCreate(event_task, "event_task",  4096, NULL, 4, NULL);
}
