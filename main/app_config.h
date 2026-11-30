#pragma once

/* 工程级总开关：V0.3 已接入触摸输入、手势识别、电池检测与横屏 UI */
#define WATCH_FW_VERSION        "V0.3"
#define WATCH_PROJECT_NAME      "noemie_watch_esp32s3"

/* 触摸驱动已接通；背光先 GPIO 直亮，PWM 调光留待后续 */
#define CONFIG_WATCH_HAS_TOUCH_DRIVER   1
#define CONFIG_WATCH_HAS_BACKLIGHT_PWM  0
