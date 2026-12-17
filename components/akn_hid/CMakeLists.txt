# The USB-HID family (AKN-1201…1205, ADR-0036). Pure, host-tested cores: the US key map and
# boot-keyboard reports (hid_keymap.c, hid_report.c), the akn-hid v1 parser and the output
# policy (hid_script.c, hid_policy.c), the runner (hid_run.c), the session and its console lines
# (hid_session.c, hid_log.c) and the run record (hid_record.c, AKN-1206). akn_hid.c binds them to akn_usb_transport, the clock and the
# status LED: the USB stack's one owner. L3: the pure cores stay host-testable.
idf_component_register(
    SRCS
        "hid_keymap.c"
        "hid_log.c"
        "hid_policy.c"
        "hid_record.c"
        "hid_report.c"
        "hid_run.c"
        "hid_script.c"
        "hid_session.c"
        "akn_hid.c"
    INCLUDE_DIRS
        "include"
    LDFRAGMENTS
        "linker.lf"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_usb_transport
        akn_board
        akn_hal
        akn_log
        freertos
)
