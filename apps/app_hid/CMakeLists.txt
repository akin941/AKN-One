# USB HID (STARK-1206, ADR-0036): types the user's own stark-hid v1 scripts from the card into a
# computer the user owns, armed only here, one run per confirmation, visible while typing, any key
# aborts; saves a record of what ran (not what was typed) to logs/hid_NNNN.txt. No capability
# gate: the USB port is onboard.
idf_component_register(SRCS "app_hid.c" "hid_work.c"
    REQUIRES stark_app stark_ui stark_gfx stark_event stark_hid stark_log stark_diag
             stark_storage stark_input freertos
    WHOLE_ARCHIVE)
