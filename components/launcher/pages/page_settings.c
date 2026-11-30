#include "lvgl.h"
#include "settings.h"
#include "battery.h"
#include <stdio.h>

static lv_obj_t *s_bright_val;

static void brightness_changed(lv_event_t *event)
{
    lv_obj_t *slider = lv_event_get_target(event);
    uint8_t value = (uint8_t)lv_slider_get_value(slider);
    settings_set_brightness(value);

    char buf[16];
    snprintf(buf, sizeof(buf), "%u%%", value);
    lv_label_set_text(s_bright_val, buf);
}

void page_settings_create(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x111820), 0);

    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "SETTINGS");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 16);

    /* 亮度 */
    lv_obj_t *brightness = lv_slider_create(screen);
    lv_obj_set_width(brightness, 200);
    lv_obj_align(brightness, LV_ALIGN_CENTER, 0, -30);
    lv_slider_set_range(brightness, 10, 100);
    lv_slider_set_value(brightness, settings_get_brightness(), LV_ANIM_OFF);
    lv_obj_add_event_cb(brightness, brightness_changed, LV_EVENT_VALUE_CHANGED, NULL);

    s_bright_val = lv_label_create(screen);
    char buf[16];
    snprintf(buf, sizeof(buf), "%u%%", settings_get_brightness());
    lv_label_set_text(s_bright_val, buf);
    lv_obj_align(s_bright_val, LV_ALIGN_CENTER, 0, 4);

    /* 电量 / 电压 */
    uint32_t mv = battery_get_voltage_mv();
    uint8_t pct = battery_get_percent();
    lv_obj_t *bat = lv_label_create(screen);
    snprintf(buf, sizeof(buf), "Battery: %u%%  %umV", pct, mv);
    lv_label_set_text(bat, buf);
    lv_obj_set_style_text_color(bat, lv_color_hex(0x9AD19A), 0);
    lv_obj_align(bat, LV_ALIGN_CENTER, 0, 40);

    /* 版本 */
    lv_obj_t *ver = lv_label_create(screen);
    lv_label_set_text(ver, "Noemie OS V0.3  S3 N16R8");
    lv_obj_set_style_text_color(ver, lv_color_hex(0x7A8896), 0);
    lv_obj_align(ver, LV_ALIGN_BOTTOM_MID, 0, 14);
}
