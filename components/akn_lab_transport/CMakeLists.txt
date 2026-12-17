# The lab tools' wires (AKN-0701, ADR-0023 §2): pads through akn_hal, the shared I2C bus
# through ESP-IDF's I2C master driver (AKN-0704, lab_transport_i2c.c) and the lab UART through
# ESP-IDF's UART driver (AKN-0705, lab_transport_uart.c) and SPI on a leased module slot
# through akn_module's lease and SPI device (AKN-0706, lab_transport_spi.c). The
# emulator test image substitutes this component with one built on the test-only
# fake pads (test/emu/storage_image/components/). Layer 3 in scripts/check_layers.py:
# the pin guard reads akn_module's table and the SPI group uses its lease, so
# it cannot sit below it.
idf_component_register(
    SRCS
        "lab_transport_hal.c"
        "lab_transport_i2c.c"
        "lab_transport_spi.c"
        "lab_transport_uart.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_board
        akn_hal
        akn_module
    PRIV_REQUIRES
        esp_driver_i2c
        esp_driver_uart
        freertos
)
