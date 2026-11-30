#include "lvgl.h"
#include "esp_log.h"

static const char *TAG = "DRAWER";

static void app_clicked(lv_event_t *e)
{
    const char *name = (const char *)lv_event_get_user_data(e);
    ESP_LOGI(TAG, "App clicked: %s", name);
}

void page_drawer_create(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x18202A), 0);

    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "APPLICATIONS");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 12);

    const char *apps[] = {
        "Clock", "Settings",
        "Health", "Weather",
        "BLE",   "Calendar"
    };

    const int col_x[2] = {20, 170};
    const int row_y[3] = {56, 116, 176};

    for (int i = 0; i < 6; i++) {
        int col = i % 2;
        int row = i / 2;

        lv_obj_t *button = lv_button_create(screen);
        lv_obj_set_size(button, 130, 52);
        lv_obj_align(button, LV_ALIGN_TOP_LEFT, col_x[col], row_y[row]);
        lv_obj_set_style_radius(button, 12, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x2A3644), 0);

        lv_obj_t *label = lv_label_create(button);
        lv_label_set_text(label, apps[i]);
        lv_obj_center(label);

        lv_obj_add_event_cb(button, app_clicked, LV_EVENT_CLICKED, (void *)apps[i]);
    }
}
