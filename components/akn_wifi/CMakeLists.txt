# Wi-Fi analysis (AKN-1001…1005, 1008, 0004, ADR-0027/0028/0052). The dissectors,
# the survey, the analysis step, the full-frame capture ring, the channel/RSSI
# history, the PCAP writer and the survey file (dot11_frame.c, survey.c,
# wifi_svc.c, capture_core.c, history_core.c, pcap_writer.c, wifi_log.c) are pure,
# host-tested cores; akn_wifi.c binds them to the esp_wifi transport and FreeRTOS
# and runs the service task (target-only). L3 — the pure cores stay host-testable.
idf_component_register(
    SRCS
        "dot11_frame.c"
        "sec_audit.c"
        "survey.c"
        "capture_core.c"
        "history_core.c"
        "pcap_writer.c"
        "eapol_core.c"
        "wpa22000.c"
        "wifi_log.c"
        "wifi_svc.c"
        "akn_wifi.c"
    INCLUDE_DIRS
        "include"
    LDFRAGMENTS
        "linker.lf"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_event
        akn_log
        akn_wifi_transport
        esp_timer
        freertos
)
