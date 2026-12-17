# Wi-Fi/BLE analysis (AKN-1007/1008, ADR-0027…0030, ADR-0033): a receive-only
# survey of the onboard radios — AP/frame and BLE-device counts, started lazily on
# entry, the per-AP/device detail view and the confirmed save to logs/wifi_NNNN.txt.
idf_component_register(SRCS "app_wifi.c" "wifi_files.c"
    REQUIRES akn_app akn_ui akn_event akn_wifi akn_ble akn_log akn_diag
             akn_storage
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
