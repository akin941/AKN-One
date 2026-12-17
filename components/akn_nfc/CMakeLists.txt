# NFC (AKN-0401…0405, ADR-0020). The NFC core is pure and host-tested;
# akn_nfc.c binds it to the I2C or SPI transport and FreeRTOS (target-only). L3.
idf_component_register(
    SRCS
        "ndef.c"
        "pn532_frame.c"
        "pn532.c"
        "rc522.c"
        "nfc_frontend.c"
        "nfc_ident.c"
        "nfc_type2.c"
        "nfc_reader.c"
        "nfc_poll.c"
        "nfc_writer.c"
        "nfc_dump.c"
        "akn_nfc.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_event
        akn_log
        akn_nfc_transport
        esp_timer
        freertos
)
