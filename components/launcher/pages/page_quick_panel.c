#include "lvgl.h"
#include "launcher.h"

static void back_clicked(lv_event_t *e)
{
    (void)e;
    launcher_navigate(PAGE_WATCHFACE);
}

void page_quick_panel_create(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x202A38), 0);

    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "QUICK SETTINGS");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 16);

    /* WiFi 开关 */
    lv_obj_t *wifi_label = lv_label_create(screen);
    lv_label_set_text(wifi_label, "Wi-Fi");
    lv_obj_align(wifi_label, LV_ALIGN_LEFT_MID, 30, -40);
    lv_obj_t *wifi = lv_switch_create(screen);
    lv_obj_align(wifi, LV_ALIGN_RIGHT_MID, -30, -40);

    /* BLE 开关 */
    lv_obj_t *ble_label = lv_label_create(screen);
    lv_label_set_text(ble_label, "Bluetooth");
    lv_obj_align(ble_label, LV_ALIGN_LEFT_MID, 30, 10);
    lv_obj_t *ble = lv_switch_create(screen);
    lv_obj_align(ble, LV_ALIGN_RIGHT_MID, -30, 10);

    /* 返回表盘 */
    lv_obj_t *back = lv_button_create(screen);
    lv_obj_set_size(back, 140, 44);
    lv_obj_align(back, LV_ALIGN_BOTTOM_MID, 0, 16);
    lv_obj_set_style_radius(back, 12, 0);
    lv_obj_t *back_label = lv_label_create(back);
    lv_label_set_text(back_label, "Back");
    lv_obj_center(back_label);
    lv_obj_add_event_cb(back, back_clicked, LV_EVENT_CLICKED, NULL);
}
