# Diagnostics (AKN-0109): akn_diag's snapshot and task table, live.
idf_component_register(SRCS "app_diagnostics.c" "sysmon_view.c"
    REQUIRES akn_app akn_ui akn_gfx akn_input akn_event akn_diag akn_log
    WHOLE_ARCHIVE)
