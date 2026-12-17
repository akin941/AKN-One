# Wi-Fi Deauth/Dissoc (TASKS.md AKN-0006, ADR-0057): target selection from the
# survey, deauth/disassoc setup with reason/interval/duration, an explicit
# confirmation naming the target, countered running + stopped screens and a
# safe radio stop on BACK/app exit. The pure controller and frame builder live
# in akn_wifi_attack; the radio port is the only esp_wifi caller.
idf_component_register(SRCS "app_wifi_attack.c" "attack_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_wifi
             akn_wifi_attack akn_diag akn_log
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
