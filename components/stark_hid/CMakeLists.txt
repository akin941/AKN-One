# The USB-HID family (STARK-1201…1205, ADR-0036). Pure, host-tested cores: the US key map and
# boot-keyboard reports (hid_keymap.c, hid_report.c), the stark-hid v1 parser and the output
# policy (hid_script.c, hid_policy.c), the runner (hid_run.c), the session and its console lines
# (hid_session.c, hid_log.c) and the run record (hid_record.c, STARK-1206). stark_hid.c binds them to stark_usb_transport, the clock and the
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
        "stark_hid.c"
    INCLUDE_DIRS
        "include"
    LDFRAGMENTS
        "linker.lf"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        stark_usb_transport
        stark_board
        stark_hal
        stark_log
        freertos
)
