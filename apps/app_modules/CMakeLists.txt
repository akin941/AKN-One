# Modules (AKN-0505): a read-only view of what akn_module found (ADR-0021).
idf_component_register(SRCS "app_modules.c" "modules_view.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_module akn_log
    WHOLE_ARCHIVE)
