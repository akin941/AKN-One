# App Test (AKN-0105, AKN-0108): exercises the platform's app-facing
# services — the modal dialog, the worker helper and fault containment.
idf_component_register(SRCS "app_apptest.c" "app_apptest_worker.c" "app_apptest_ir.c"
    REQUIRES akn_app akn_ui akn_event akn_hal akn_log akn_ir
    WHOLE_ARCHIVE)
