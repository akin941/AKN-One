# Crypto (AKN-0018): SHA-256/SHA-512/MD5 (legacy), Base64, HEX/ASCII and
# platform-RNG random bytes; pure core host-tested, target RNG port.
idf_component_register(SRCS "app_crypto.c" "crypto_core.c" "crypto_views.c" "crypto_rng_esp.c"
    REQUIRES akn_app akn_ui akn_gfx akn_input akn_log akn_err esp_hw_support
    WHOLE_ARCHIVE)
