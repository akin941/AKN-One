# Net: ARP Spoof (TASKS.md AKN-0022, ADR-0071): lab-confirmed raw-L2 ARP
# poisoning with bounded interval/duration, optional forwarding, restore on
# stop/duration/exit and a safe radio close. Pure raw-L2/ARP cores live in
# akn_net_attack; its port is the only esp_wifi caller.
idf_component_register(SRCS "app_net_attack.c" "arp_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_wifi
             akn_net_attack akn_diag akn_log
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
