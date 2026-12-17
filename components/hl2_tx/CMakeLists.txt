# One transmission on an HL2, packet by packet, and what may end it early (hl2_tx.h), and the N2ADR low-pass moved
# for one (hl2_filter_seq.h: called by nothing yet). Pure policy, host-tested by host_mock/test_hl2_tx.cpp and
# test_hl2_filter_seq.cpp.
idf_component_register(
    SRCS "hl2_tx.cpp" "hl2_filter_seq.cpp"
    INCLUDE_DIRS "include"
    REQUIRES hl2_proto gfsk_tx
)
