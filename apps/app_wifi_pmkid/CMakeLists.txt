# Wi-Fi PMKID / EAPOL 4-way capture, trigger and export (TASKS.md AKN-0009,
# ADR-0060): survey target selection, channel, passive vs bounded-trigger mode,
# explicit confirmation naming the target and single-radio limit, running
# counters + captured type (PMKID vs handshake) + export path, BACK stop and
# safe radio close on app exit. Pure parser/writers live in akn_wifi and the
# trigger wrapper in akn_wifi_attack; the radio port is the only esp_wifi caller.
idf_component_register(SRCS "app_wifi_pmkid.c" "pmkid_store.c" "capture_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_wifi
             akn_wifi_attack akn_storage akn_diag akn_log
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
