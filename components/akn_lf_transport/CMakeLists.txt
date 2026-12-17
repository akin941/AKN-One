# The LF lab module's wires (AKN-1104, ADR-0034/0035): the 125 kHz carrier (LEDC) on
# MOD_IRQ0, the envelope (RMT receive) on MOD_IRQ1, and the 1-Wire line (open-drain GPIO)
# on MOD_CS, all from the claimed slot's lease. The emulator LF test image substitutes
# this component with a fake (test/emu/lf_image/components). Layer 3 in
# scripts/check_layers.py: it uses akn_module's lease, like the CC1101's transport.
idf_component_register(
    SRCS
        "lf_transport_hw.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_module
    PRIV_REQUIRES
        akn_hal
        esp_driver_ledc
        esp_driver_rmt
        esp_driver_gpio
        esp_rom
        freertos
)
