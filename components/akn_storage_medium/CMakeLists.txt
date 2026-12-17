# The storage medium port (AKN-0201, ADR-0018 §2; AKN-0002, ADR-0050): microSD
# over the shared SPI2 bus, with internal flash (wear-levelled FAT "storage" partition) as
# the automatic fallback when no card answers. L1 — a hardware port, like
# akn_hal. Tests substitute this component as a whole
# (test/emu/storage_image/components/akn_storage_medium); nothing here knows
# about them.
idf_component_register(
    SRCS
        "medium_select_core.c"
        "medium_select.c"
        "medium_sdspi.c"
        "medium_flash_fat.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_board
        log
        fatfs
        sdmmc
        esp_driver_sdspi
        wear_levelling
        esp_partition
)
