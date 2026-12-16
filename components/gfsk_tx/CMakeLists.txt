# An FT8 or FT4 transmission as complex baseband samples (gfsk_tx.h). No REQUIRES: pure arithmetic, host-tested
# by tests/tx_e2e/test_gfsk_tx.cpp.
idf_component_register(
    SRCS "gfsk_tx.cpp"
    INCLUDE_DIRS "include"
)
