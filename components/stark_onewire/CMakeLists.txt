# The 1-Wire protocol core (STARK-1103, ADR-0034): the CRC-8, ROM codes, the read-only
# command table, Read ROM, Search ROM (application note 187) and the DS18B20 scratchpad,
# over a bus of three callbacks. All-pure L2 until STARK-1105 adds its service.
idf_component_register(
    SRCS
        "onewire.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_err
)
