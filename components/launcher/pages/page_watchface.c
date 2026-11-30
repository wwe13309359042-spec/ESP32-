#include "lvgl.h"
#include "battery.h"
#include "esp_timer.h"
#include <stdio.h>

static lv_obj_t *s_screen;
static lv_obj_t *s_time_label;
static lv_obj_t *s_bat_label;
static lv_timer_t *s_timer;

static void watchface_timer_cb(lv_timer_t *t)
{
    if (lv_screen_active() != s_screen) {
        lv_timer_del(t);
        return;
    }

    /* 未连网前显示开机运行时长，连上 NTP 后替换为本地时间 */
    int64_t sec = esp_timer_get_time() / 1000000;
    int hh = (int)(sec / 3600) % 24;
    int mm = (int)(sec / 60) % 60;

    char buf[32];
    snprintf(buf, sizeof(buf), "%02d:%02d", hh, mm);
    lv_label_set_text(s_time_label, buf);

    uint32_t mv = battery_get_voltage_mv();
    uint8_t pct = battery_get_percent();
    snprintf(buf, sizeof(buf), "%u%%  %umV", pct, mv);
    lv_label_set_text(s_bat_label, buf);
}

void page_watchface_create(void)
{
    s_screen = lv_screen_active();
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(0x101820), 0);

    /* 顶部状态栏：右侧电量 */
    s_bat_label = lv_label_create(s_screen);
    lv_obj_set_style_text_color(s_bat_label, lv_color_hex(0x9AD19A), 0);
    lv_obj_align(s_bat_label, LV_ALIGN_TOP_RIGHT, -12, 10);

    /* 中央大时间 */
    s_time_label = lv_label_create(s_screen);
    lv_obj_set_style_text_font(s_time_label, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_time_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_align(s_time_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_time_label);

    /* 底部提示 */
    lv_obj_t *hint = lv_label_create(s_screen);
    lv_label_set_text(hint, "UP: Apps   DOWN: Quick");
    lv_obj_set_style_text_color(hint, lv_color_hex(0x7A8896), 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, 10);

    s_timer = lv_timer_create(watchface_timer_cb, 1000, NULL);
    watchface_timer_cb(s_timer);
}
