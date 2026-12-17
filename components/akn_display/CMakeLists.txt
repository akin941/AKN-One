# Panel bring-up (AKN-0015; the kit's ST7789, ADR-0045) and band rendering
# (AKN-0016). espressif/esp_lcd_ili9341 comes from this component's
# idf_component.yml (exact pin, ADR-0004); the ST7789 driver is ESP-IDF's own
# esp_lcd. display_bands.c is pure and host-tested.
idf_component_register(
    SRCS
        "display_panel.c"
        "display_render.c"
        "display_bands.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_gfx
    PRIV_REQUIRES
        akn_board
        akn_hal
        akn_log
        esp_lcd
        heap
        freertos
)
