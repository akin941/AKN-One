# Settings (AKN-0205): the four settings, live, committed on exit.
idf_component_register(SRCS "app_settings.c"
    REQUIRES akn_app akn_ui akn_settings
    WHOLE_ARCHIVE)
