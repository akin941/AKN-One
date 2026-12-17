# Storage (AKN-0202/0203): the card's state, Eject, Mount and the write test.
idf_component_register(SRCS "app_storage.c" "storage_wtest.c" "storage_files.c" "storage_files_core.c"
    REQUIRES akn_app akn_ui akn_input akn_event akn_storage akn_log
    WHOLE_ARCHIVE)
