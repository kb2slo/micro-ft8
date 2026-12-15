# One transmission on an HL2, packet by packet, and what may end it early (hl2_tx.h). Pure policy, host-tested by
# host_mock/test_hl2_tx.cpp.
idf_component_register(
    SRCS "hl2_tx.cpp"
    INCLUDE_DIRS "include"
    REQUIRES hl2_proto gfsk_tx
)
