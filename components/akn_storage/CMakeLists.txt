# Storage service (AKN-0201/0203, ADR-0018): storage_core.c, storage_path.c
# (pure) and storage_file.c + storage_io_posix.c are host-tested;
# akn_storage.c is the storage task (target-only). L3.
idf_component_register(
    SRCS
        "storage_core.c"
        "storage_path.c"
        "storage_file.c"
        "storage_io_posix.c"
        "storage_log.c"
        "log_rotate.c"
        "akn_storage.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_storage_medium
    PRIV_REQUIRES
        akn_board
        akn_event
        akn_log
        akn_usb_msc
        esp_timer
        freertos
        vfs
)
