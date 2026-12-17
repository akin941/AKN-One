# IR (AKN-0305/0306): receive, save, browse, replay — own devices only.
idf_component_register(SRCS "app_ir.c" "ir_view.c" "ir_save.c" "ir_browse.c" "ir_send.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_ir akn_module akn_storage akn_log
    WHOLE_ARCHIVE)
