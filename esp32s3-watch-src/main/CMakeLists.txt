idf_component_register(
    SRCS "main.c" "usb_disk.c" "lv_font_cn12.c" "lv_font_cn14.c" "lv_font_cn16.c"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd driver esp_timer esp_wifi esp_netif esp_event nvs_flash
             spi_flash esp_psram lwip lvgl esp_adc fatfs wear_levelling esp_tinyusb
)
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error=misleading-indentation -Wno-error=format-truncation
    -Wno-error=unused-variable -Wno-error=sign-compare
    -Wno-error=unused-but-set-variable -Wno-error=maybe-uninitialized)
