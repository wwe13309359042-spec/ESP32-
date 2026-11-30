idf_component_register(
    SRCS
        "main.c"

    INCLUDE_DIRS
        "."

    REQUIRES
        board
        display
        touch
        event_bus
        gesture
        launcher
        settings
        battery
        lvgl
        nvs_flash
        esp_timer
)
