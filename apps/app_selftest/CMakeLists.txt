# Self-Test (AKN-0707, ADR-0023 section 8): runs the registered checks on the app worker, walks the
# operator through the attested ones and exports the report, all through akn_diag. selftest_views.c
# is pure (host-tested).
idf_component_register(SRCS "app_selftest.c" "selftest_views.c"
    REQUIRES akn_app akn_ui akn_gfx akn_event akn_input akn_diag akn_buzzer akn_hal
             akn_log
    WHOLE_ARCHIVE)
