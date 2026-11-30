#include "gesture.h"
#include "event_bus.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "GESTURE";

#define GESTURE_SAMPLE_MS      30
#define TAP_THRESHOLD_PX      12
#define SWIPE_THRESHOLD_PX    30
#define TAP_MAX_MS            300
#define LONG_PRESS_MS         500

typedef enum {
    GST_IDLE = 0,
    GST_PRESSED,
    GST_LONG_PRESSED
} gesture_state_t;

static gesture_state_t s_state = GST_IDLE;
static int16_t  s_x0 = 0;
static int16_t  s_y0 = 0;
static int16_t  s_x1 = 0;
static int16_t  s_y1 = 0;
static int64_t  s_t0_us = 0;
static bool     s_long_fired = false;

static void post_event(watch_event_type_t type, int32_t x, int32_t y)
{
    watch_event_t ev = {
        .type = type,
        .x = x,
        .y = y,
        .value = 0
    };
    event_bus_post(&ev);
}

static int64_t elapsed_ms(void)
{
    return (esp_timer_get_time() - s_t0_us) / 1000;
}

static void gesture_task(void *arg)
{
    touch_data_t frame;

    while (1) {
        touch_manager_latest(&frame);
        bool down = (frame.count > 0 && frame.points[0].pressed);

        if (down) {
            int16_t cx = frame.points[0].x;
            int16_t cy = frame.points[0].y;

            if (s_state == GST_IDLE) {
                s_state = GST_PRESSED;
                s_x0 = s_x1 = cx;
                s_y0 = s_y1 = cy;
                s_t0_us = esp_timer_get_time();
                s_long_fired = false;
            } else {
                s_x1 = cx;
                s_y1 = cy;

                /* 长按判定（保持不动且时长到），只投递一次 */
                if (s_state == GST_PRESSED && !s_long_fired) {
                    int16_t dx = s_x1 - s_x0;
                    int16_t dy = s_y1 - s_y0;
                    if (elapsed_ms() >= LONG_PRESS_MS &&
                        abs(dx) < TAP_THRESHOLD_PX && abs(dy) < TAP_THRESHOLD_PX) {
                        s_state = GST_LONG_PRESSED;
                        s_long_fired = true;
                        post_event(EVENT_TOUCH_LONG_PRESS, cx, cy);
                    }
                }
            }
        } else {
            /* 抬起：按下轨迹在抬起时归类 */
            if (s_state == GST_PRESSED || s_state == GST_LONG_PRESSED) {
                int16_t dx = s_x1 - s_x0;
                int16_t dy = s_y1 - s_y0;
                int32_t adx = abs(dx);
                int32_t ady = abs(dy);
                int64_t dur = elapsed_ms();

                if (s_state == GST_PRESSED && adx < TAP_THRESHOLD_PX &&
                    ady < TAP_THRESHOLD_PX && dur < TAP_MAX_MS) {
                    post_event(EVENT_TOUCH_CLICK, s_x1, s_y1);
                } else if (adx >= SWIPE_THRESHOLD_PX || ady >= SWIPE_THRESHOLD_PX) {
                    if (adx >= ady) {
                        if (dx > 0) post_event(EVENT_SWIPE_RIGHT, s_x1, s_y1);
                        else        post_event(EVENT_SWIPE_LEFT,  s_x1, s_y1);
                    } else {
                        if (dy > 0) post_event(EVENT_SWIPE_DOWN,  s_x1, s_y1);
                        else        post_event(EVENT_SWIPE_UP,     s_x1, s_y1);
                    }
                }
            }
            s_state = GST_IDLE;
            s_long_fired = false;
        }

        vTaskDelay(pdMS_TO_TICKS(GESTURE_SAMPLE_MS));
    }
}

esp_err_t gesture_init(void)
{
    s_state = GST_IDLE;
    BaseType_t ok = xTaskCreate(
        gesture_task,
        "gesture_task",
        4096,
        NULL,
        4,
        NULL
    );
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Gesture engine started");
    return ESP_OK;
}

void gesture_process(const touch_data_t *data)
{
    (void)data;
}
