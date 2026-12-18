# Serial CLI (AKN-0039, ADR-0087): cli_core.c is the pure, ESP-IDF-free line
# buffer, tokenizer, command table and bounded line writer (host-tested).
# port/cli_port.c is the only usb_serial_jtag caller (boot-time task, console
# logs stay on UART0). port/cli_services.c supplies the read-only hooks over
# the public akn_diag / akn_storage / akn_board APIs; no radio call exists in
# this component.
idf_component_register(
    SRCS
        "cli_core.c"
        "port/cli_port.c"
        "port/cli_services.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_records
    PRIV_REQUIRES
        akn_board
        akn_log
        akn_diag
        akn_storage
        akn_wifi
        esp_driver_usb_serial_jtag
        esp_app_format
        esp_hw_support
        esp_system
        esp_timer
        freertos
        heap
)
