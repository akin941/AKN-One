# Wi-Fi Beacon Spam / Probe Request Flood (TASKS.md AKN-0007, ADR-0058):
# mode/list/channel/rate/duration setup, explicit confirmation, running
# counters with visible channel, honest "frame-level spam" label and a safe
# radio stop on BACK/app exit. The pure controller and frame builders live in
# akn_wifi_attack; the radio port is the only esp_wifi caller.
idf_component_register(SRCS "app_wifi_beacon.c" "beacon_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal
             akn_wifi_attack akn_diag akn_log
    WHOLE_ARCHIVE)
