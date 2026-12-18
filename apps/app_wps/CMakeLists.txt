# WiFi: WPS PIN (TASKS.md AKN-0034, ADR-0082): the operator-facing app over
# the AKN-0028 pure WPS on-air engine + port. Warning -> survey WPS-vendor-IE
# target or manual BSSID/channel -> split PIN scan (10000 + 1000) or single
# 8-digit checksum-validated PIN -> explicit confirmation naming the target
# and bounds -> running screen (stage/auth/assoc/M1-M8, attempts, split
# progress, failures/lockout/countdown, BACK stops) -> result (DONE with
# PIN/SSID/PSK, LOCKED/NACK/TIMEOUT/EXHAUSTED/STOPPED) -> Save to
# captures/wps_result_NNNN.txt after explicit confirmation. Logs contain no
# PIN/PSK/SSID/BSSID; the port is the only esp_wifi caller.
idf_component_register(SRCS "app_wps.c" "wps_store.c" "wps_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_wifi
             akn_wifi_attack akn_storage akn_diag akn_log
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
