# I2C (AKN-0704, ADR-0023 §5): scan the shared I2C bus, name likely devices from a generic table,
# read, dump and (after a confirmation) write registers through akn_lab; a module ID EEPROM is
# never written. i2c_views.c is pure (host-tested).
idf_component_register(SRCS "app_i2c.c" "i2c_views.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_lab akn_log
    WHOLE_ARCHIVE)
