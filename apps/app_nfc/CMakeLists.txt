# NFC (AKN-0404/0405): tag view, NDEF viewer, confirmed NDEF write, dumps —
# own tags only (ADR-0020).
idf_component_register(SRCS "app_nfc.c" "nfc_view.c" "nfc_write.c" "nfc_save.c" "nfc_mifare.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_nfc akn_module akn_storage akn_log
    WHOLE_ARCHIVE)
