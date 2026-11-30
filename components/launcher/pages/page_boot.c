#include "lvgl.h"
#include "launcher.h"

static void boot_timer_cb(lv_timer_t *t)
{
    lv_timer_del(t);
    launcher_navigate(PAGE_WATCHFACE);
}

void page_boot_create(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x080808), 0);

    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "NOEMIE WATCH");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(title);

    lv_obj_t *sub = lv_label_create(screen);
    lv_label_set_text(sub, "V0.3  320x240");
    lv_obj_set_style_text_color(sub, lv_color_hex(0x7A8896), 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 44);

    lv_timer_create(boot_timer_cb, 1500, NULL);
}
