# USB HID (AKN-1206, ADR-0036): types the user's own akn-hid v1 scripts from the card into a
# computer the user owns, armed only here, one run per confirmation, visible while typing, any key
# aborts; saves a record of what ran (not what was typed) to logs/hid_NNNN.txt. No capability
# gate: the USB port is onboard.
idf_component_register(SRCS "app_hid.c" "hid_work.c"
    REQUIRES akn_app akn_ui akn_gfx akn_event akn_hid akn_log akn_diag
             akn_storage akn_input freertos
    WHOLE_ARCHIVE)
