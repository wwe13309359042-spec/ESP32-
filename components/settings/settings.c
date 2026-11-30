#include "settings.h"

#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"

static const char *TAG = "SETTINGS";
static const char *NVS_NS = "watch";

static uint8_t s_brightness = 80;

static uint8_t clamp_brightness(uint8_t v)
{
    if (v < 10)  v = 10;
    if (v > 100) v = 100;
    return v;
}

esp_err_t settings_init(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_get_u8(handle, "brightness", &s_brightness);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        s_brightness = 80;
        err = nvs_set_u8(handle, "brightness", s_brightness);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
    }

    nvs_close(handle);
    ESP_LOGI(TAG, "Brightness loaded: %u%%", s_brightness);
    return err;
}

uint8_t settings_get_brightness(void)
{
    return s_brightness;
}

esp_err_t settings_set_brightness(uint8_t value)
{
    value = clamp_brightness(value);

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_u8(handle, "brightness", value);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }

    nvs_close(handle);

    if (err == ESP_OK) {
        s_brightness = value;
    }
    return err;
}
