# Screen stack, status bar, damage-driven rendering, UI loop (AKN-0017;
# multi-rect damage set + frame statistics, AKN-0101);
# list menu widget + pure, host-tested menu model (AKN-0018).
idf_component_register(
    SRCS
        "ui_stack.c"
        "ui_damage.c"
        "ui_dialog.c"
        "ui_dialog_layout.c"
        "ui_statusbar.c"
        "ui_menu.c"
        "ui_menu_model.c"
        "ui_format.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_event
        akn_gfx
    PRIV_REQUIRES
        akn_buzzer
        akn_display
        akn_hal
        akn_input
        akn_log
)
