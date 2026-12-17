# IR (AKN-0015, feature 9): learn/decode/replay, raw timings, `.ir` profiles.
idf_component_register(SRCS "app_ir.c" "ir_view.c" "ir_detail.c" "ir_save.c" "ir_browse.c"
                            "ir_edit.c" "ir_send.c" "ir_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_ir akn_module akn_storage akn_log akn_hal
    WHOLE_ARCHIVE)
