idf_component_register(
    SRCS "app_about.c"
    REQUIRES akn_app akn_ui akn_gfx akn_event akn_board akn_log
             esp_app_format esp_hw_support spi_flash esp_timer heap
    WHOLE_ARCHIVE)
