#include "launcher.h"

#include "lvgl.h"
#include "esp_log.h"

#include "page_common.h"

static const char *TAG = "LAUNCHER";

static launcher_page_t s_current  = PAGE_BOOT;
static launcher_page_t s_previous  = PAGE_BOOT;
static bool s_initialized = false;

static void (*const page_create[PAGE_COUNT])(void) = {
    page_boot_create,
    page_watchface_create,
    page_drawer_create,
    page_quick_panel_create,
    page_settings_create
};

esp_err_t launcher_core_init(void)
{
    launcher_navigate(PAGE_BOOT);
    return ESP_OK;
}

void launcher_navigate(launcher_page_t page)
{
    if (page >= PAGE_COUNT) {
        return;
    }

    if (s_initialized && page == s_current && lv_screen_active()) {
        return;
    }

    s_initialized = true;

    s_previous = s_current;
    s_current  = page;

    lv_obj_t *screen = lv_obj_create(NULL);
    if (!screen) {
        return;
    }

    lv_screen_load_anim(
        screen,
        LV_SCR_LOAD_ANIM_FADE_IN,
        180,
        0,
        true
    );

    page_create[page]();

    ESP_LOGI(TAG, "Page changed: %d (prev %d)", page, s_previous);
}

void launcher_go_back(void)
{
    /* V0.1 简化：无返回栈，统一回表盘；V0.3 补返回栈管理 */
    launcher_navigate(PAGE_WATCHFACE);
}

launcher_page_t launcher_get_current_page(void)
{
    return s_current;
}

void launcher_handle_event(watch_event_type_t event)
{
    switch (event) {
        case EVENT_SWIPE_UP:
            if (s_current == PAGE_WATCHFACE) {
                launcher_navigate(PAGE_APP_DRAWER);
            }
            break;

        case EVENT_SWIPE_DOWN:
            if (s_current == PAGE_WATCHFACE) {
                launcher_navigate(PAGE_QUICK_PANEL);
            }
            break;

        case EVENT_SWIPE_LEFT:
        case EVENT_SWIPE_RIGHT:
        case EVENT_PAGE_BACK:
            if (s_current != PAGE_WATCHFACE && s_current != PAGE_BOOT) {
                launcher_go_back();
            }
            break;

        default:
            break;
    }
}
