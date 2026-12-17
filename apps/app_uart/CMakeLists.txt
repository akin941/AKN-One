# UART (AKN-0705, ADR-0023 §7): a hex/ASCII monitor, bounded sends, a loopback test, auto-baud and
# a card log on the two lab pins through akn_lab; 3.3 V TTL only. uart_views.c is pure
# (host-tested); uart_log.c talks to akn_storage only.
idf_component_register(SRCS "app_uart.c" "uart_views.c" "uart_log.c"
    REQUIRES akn_app akn_ui akn_gfx akn_event akn_input akn_lab akn_log akn_hal
             akn_storage
    WHOLE_ARCHIVE)
