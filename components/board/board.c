#include "board.h"
#include "board_config.h"

#include "esp_log.h"

static const char *TAG = "BOARD";

const watch_profile_t profile_esp32s3_st7789 = {
    .model_name = "NiceMCU-S3-2.8IPS_ST7789_320x240",
    .source_os  = "Noemie OS (Android version TBD)",
    .launcher_version = "V4.1",

    .screen_width  = 320,
    .screen_height = 240,

    .has_touch = true,
    .has_rotary_encoder = false,
    .has_button = false,
    .has_gps = false,
    .has_wifi = true,
    .has_ble = true,
    .has_audio = false
};

esp_err_t board_init(void)
{
    ESP_LOGI(TAG, "Initializing ESP32-S3 watch");
    ESP_LOGI(TAG, "Profile: %s", profile_esp32s3_st7789.model_name);
    ESP_LOGI(TAG, "Screen: %ux%u",
             profile_esp32s3_st7789.screen_width,
             profile_esp32s3_st7789.screen_height);

    return ESP_OK;
}
