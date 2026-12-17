# The NFC transport (AKN-0402, ADR-0020 §2): the PN532 at 0x24 on the
# board's I2C bus, and the RC522 on the shared SPI2 bus (AKN-1603, ADR-0045). The emulator test image substitutes this component with
# one built on the test-only fake PN532 (test/emu/storage_image/components/).
# L1.
idf_component_register(
    SRCS
        "nfc_transport_i2c.c"
        "nfc_transport_spi.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_board
        esp_driver_i2c
        esp_driver_spi
)
