# Shared read-only record helpers (AKN-0039, ADR-0087): the record-name
# whitelist and the saved-survey parser used by both the Web UI and the Serial
# CLI. Pure C, no ESP-IDF headers, host-tested. record_survey.c reuses the pure
# Wi-Fi parsers in akn_wifi (same-layer edge allowlisted), so akn_records is
# classed L3.
idf_component_register(
    SRCS
        "record_names.c"
        "record_survey.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_wifi
)
