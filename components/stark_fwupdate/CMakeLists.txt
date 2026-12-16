# USB firmware update (STARK-1502…1505, ADR-0040, ADR-0041). The pure core — the staged image's
# verifier (fw_image.c, with its own SHA-256, fw_sha256.c), the update state machine (fw_update.c)
# and verify-then-write over a port (fw_apply.c) — has no ESP-IDF header and is host-tested in
# test/host. stark_fwupdate.c (STARK-1503) is the L3 service and OTA adapter, target-only: the one
# file in the firmware that includes an esp_ota header (scripts/check.sh, ota-adapter-only). It arms
# the fwstage volume over USB (stark_usb_msc, STARK-1504) and is that component's only caller.
idf_component_register(
    SRCS
        "fw_image.c"
        "fw_sha256.c"
        "fw_update.c"
        "fw_apply.c"
        "stark_fwupdate.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        stark_hal
        stark_log
        stark_usb_msc
        app_update
        esp_app_format
        freertos
)
