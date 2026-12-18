# Net: DNS/DHCP (TASKS.md AKN-0023, ADR-0072): one app with two lab tools:
# DNS spoofing over the raw-L2 ARP poison/forward position (spoofed A answers
# with restore on stop/duration/exit) and bounded broadcast DHCP starvation
# (randomized local-admin MACs, 5-50 pps, <=60 s). Pure cores live in
# akn_net_attack; its port is the only esp_wifi caller.
idf_component_register(SRCS "app_net_dnsdhcp.c" "dnsdhcp_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_wifi
             akn_net_attack akn_diag akn_log
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
