# SPI (AKN-0706, ADR-0023 §6): one bounded, confirmed SPI transaction on a module slot whose
# module declares SPI and no function, through akn_lab; a slot owned by a driver is refused.
# spi_views.c is pure (host-tested).
idf_component_register(SRCS "app_spi.c" "spi_views.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_lab akn_log akn_module
    WHOLE_ARCHIVE)
