#pragma once

#include "esp_err.h"
#include "touch.h"

/* 手势引擎：周期采样触摸轨迹，识别单击 / 长按 / 四向滑动，
 * 识别结果经 event_bus 投递给 launcher。 */
esp_err_t gesture_init(void);

/* 喂入一帧触摸数据（预留，当前由内部任务直接采样） */
void gesture_process(const touch_data_t *data);
