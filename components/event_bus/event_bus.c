#include "event_bus.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static QueueHandle_t s_queue;

esp_err_t event_bus_init(void)
{
    s_queue = xQueueCreate(24, sizeof(watch_event_t));
    return s_queue ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t event_bus_post(const watch_event_t *event)
{
    if (!event || !s_queue) {
        return ESP_ERR_INVALID_ARG;
    }
    return xQueueSend(s_queue, event, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t event_bus_receive(watch_event_t *event)
{
    if (!event || !s_queue) {
        return ESP_ERR_INVALID_ARG;
    }
    return xQueueReceive(s_queue, event, portMAX_DELAY) == pdTRUE
        ? ESP_OK : ESP_FAIL;
}
