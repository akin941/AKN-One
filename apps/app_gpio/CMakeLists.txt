# GPIO (AKN-0702, ADR-0023): read, drive, pulse and PWM the pins the lab offers (akn_lab),
# every pin released to hi-Z when the app stops. gpio_views.c is pure (host-tested).
idf_component_register(SRCS "app_gpio.c" "gpio_views.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_lab akn_module akn_log
    WHOLE_ARCHIVE)
