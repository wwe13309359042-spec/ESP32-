idf_component_register(
    SRCS
        "launcher.c"
        "pages/page_boot.c"
        "pages/page_watchface.c"
        "pages/page_drawer.c"
        "pages/page_quick_panel.c"
        "pages/page_settings.c"

    INCLUDE_DIRS
        "."
        "pages"

    REQUIRES
        lvgl
        event_bus
        settings
        battery
)
