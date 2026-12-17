# Sub-GHz (AKN-0602…0605): an RSSI meter, a band scan, raw capture with its timing
# histogram, the saved captures and their gated replay (ADR-0022).
idf_component_register(SRCS "app_subghz.c" "subghz_view.c" "subghz_files.c" "subghz_send.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_subghz akn_module
             akn_storage akn_log
    WHOLE_ARCHIVE)
