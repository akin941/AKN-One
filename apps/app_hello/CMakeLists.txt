# The reference app (ARCHITECTURE §11): the whole extension recipe in one
# directory plus one registry line in main/ (ADR-0016).
idf_component_register(SRCS "app_hello.c"
    REQUIRES akn_app akn_ui akn_gfx akn_event akn_log esp_timer
    WHOLE_ARCHIVE)
