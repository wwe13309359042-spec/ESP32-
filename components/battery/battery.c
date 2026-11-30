#include "battery.h"
#include "board_config.h"

#include "esp_log.h"
#include "esp_adc/adc_oneshot.h"

static const char *TAG = "BATTERY";

#define BAT_SAMPLE_COUNT  8
#define ADC_REF_VOLT_MV   3300
#define ADC_MAX_RAW       4095

static adc_oneshot_unit_handle_t s_adc = NULL;

esp_err_t battery_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = WATCH_BAT_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC unit init failed: %s", esp_err_to_name(err));
        return err;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12
    };
    err = adc_oneshot_config_channel(s_adc, WATCH_BAT_ADC_CH, &chan_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC channel config failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "Battery ADC initialized");
    return ESP_OK;
}

uint32_t battery_get_voltage_mv(void)
{
    if (!s_adc) {
        return 0;
    }

    int32_t raw_sum = 0;
    for (int i = 0; i < BAT_SAMPLE_COUNT; i++) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, WATCH_BAT_ADC_CH, &raw) == ESP_OK) {
            raw_sum += raw;
        }
    }

    int raw_avg = raw_sum / BAT_SAMPLE_COUNT;
    uint32_t adc_mv = (uint32_t)((uint64_t)raw_avg * ADC_REF_VOLT_MV / ADC_MAX_RAW);
    uint32_t bat_mv = (uint32_t)(adc_mv * WATCH_BAT_DIVIDER_RATIO);

    return bat_mv;
}

uint8_t battery_get_percent(void)
{
    uint32_t mv = battery_get_voltage_mv();

    if (mv <= WATCH_BAT_EMPTY_MV) return 0;
    if (mv >= WATCH_BAT_FULL_MV) return 100;

    uint32_t span = WATCH_BAT_FULL_MV - WATCH_BAT_EMPTY_MV;
    uint32_t pct = (mv - WATCH_BAT_EMPTY_MV) * 100 / span;
    return (uint8_t)pct;
}
