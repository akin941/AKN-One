# RFID/1-Wire (AKN-1106, ADR-0034/0035): read-only — a 125 kHz tag read (EM4100, HID Prox), a
# scan of the LF module's 1-Wire bus (iButtons, DS18B20 thermometers), and the confirmed save of
# the last read and scan to logs/lf_NNNN.txt. Gated on AKN_CAP_LF125.
idf_component_register(SRCS "app_lf.c" "lf_work.c"
    REQUIRES akn_app akn_ui akn_event akn_lf akn_onewire akn_module akn_log
             akn_diag akn_storage
    WHOLE_ARCHIVE)
