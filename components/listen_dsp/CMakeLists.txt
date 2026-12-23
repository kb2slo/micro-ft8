# Listen's receive DSP (listen_dsp.h): waterfall rows and one demodulated channel from a wide I/Q stream.
# Pure C, host-tested by host_test_listen_dsp.
idf_component_register(
    SRCS "listen_dsp.c"
    INCLUDE_DIRS "include"
    REQUIRES iq_frontend
)
