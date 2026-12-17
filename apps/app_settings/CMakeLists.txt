# Settings (AKN-0205, AKN-0018): controls, storage/log info and factory reset.
idf_component_register(SRCS "app_settings.c"
    REQUIRES akn_app akn_ui akn_event akn_settings akn_storage akn_storage_medium akn_log
    WHOLE_ARCHIVE)
