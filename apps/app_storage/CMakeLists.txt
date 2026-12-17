# Storage (AKN-0202/0203): the card's state, Eject, Mount and the write test.
idf_component_register(SRCS "app_storage.c" "storage_wtest.c"
    REQUIRES akn_app akn_ui akn_event akn_storage akn_log
    WHOLE_ARCHIVE)
