# BLE Scanner + Advertising Spam (TASKS.md AKN-0011, ADR-0061): passive scan
# list and detail (address/type/name/RSSI/last seen + parsed AD fields, beacon
# detection), spam mode/rate/duration/burst setup, explicit confirmation with
# the single-radio note, running counters, immediate stop and scan resume.
# The pure spam controller/presets live in akn_ble_attack; the NimBLE TX port
# stays the only radio caller.
idf_component_register(SRCS "app_ble.c" "ble_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_ble
             akn_ble_attack akn_ble_gatt akn_diag akn_log
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
