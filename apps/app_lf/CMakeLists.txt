# RFID/1-Wire (STARK-1106, ADR-0034/0035): read-only — a 125 kHz tag read (EM4100, HID Prox), a
# scan of the LF module's 1-Wire bus (iButtons, DS18B20 thermometers), and the confirmed save of
# the last read and scan to logs/lf_NNNN.txt. Gated on STARK_CAP_LF125.
idf_component_register(SRCS "app_lf.c" "lf_work.c"
    REQUIRES stark_app stark_ui stark_event stark_lf stark_onewire stark_module stark_log
             stark_diag stark_storage
    WHOLE_ARCHIVE)
