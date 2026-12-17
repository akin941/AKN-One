# Wi-Fi/BLE analysis (AKN-1007/1008, AKN-0005, ADR-0027…0030, ADR-0033, ADR-0056):
# a receive-only survey of the onboard radios — AP/security analyzer, BLE scan,
# started lazily on entry, the per-AP/device detail and history views and the
# confirmed save/read-back to logs/wifi_NNNN.txt.
idf_component_register(SRCS "app_wifi.c" "wifi_files.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_wifi akn_ble akn_log
             akn_diag akn_storage
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
