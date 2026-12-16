# Wi-Fi/BLE analysis (STARK-1007/1008, ADR-0027…0030, ADR-0033): a receive-only
# survey of the onboard radios — AP/frame and BLE-device counts, started lazily on
# entry, the per-AP/device detail view and the confirmed save to logs/wifi_NNNN.txt.
idf_component_register(SRCS "app_wifi.c" "wifi_files.c"
    REQUIRES stark_app stark_ui stark_event stark_wifi stark_ble stark_log stark_diag
             stark_storage
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
