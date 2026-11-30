# Host build of the decode benchmark for the host/device parity check. `make` then
#   ./decode_bench_host ../data/slot_*.raw
ROOT := ../../..
LIB  := $(ROOT)/components/ft8_lib
SRCS := host_main.c ../main/bench_core.c ../main/bench_asub.c \
        $(ROOT)/tools/decode_recall/audio_subtract.c \
        $(LIB)/vendor/ft8/decode.c $(LIB)/vendor/ft8/message.c $(LIB)/vendor/ft8/text.c \
        $(LIB)/vendor/ft8/encode.c $(LIB)/vendor/ft8/constants.c $(LIB)/vendor/ft8/crc.c \
        $(LIB)/vendor/ft8/ldpc.c $(LIB)/vendor/fft/kiss_fft.c $(LIB)/vendor/fft/kiss_fftr.c \
        $(LIB)/common/monitor.c $(LIB)/common/fft_wrapper.c \
        $(ROOT)/components/decode_pipeline/decode_core.c \
        $(ROOT)/components/decode_pipeline/decode_workers.c \
        $(ROOT)/components/decode_pipeline/decode_budget.c \
        $(ROOT)/components/decode_pipeline/decode_subtract.c \
        $(ROOT)/components/decode_pipeline/decode_retry.c \
        $(ROOT)/components/decode_pipeline/decode_snr.c
OPT  ?= -O2
CFLAGS := $(OPT) -std=gnu11 -I../main -I$(LIB) -I$(LIB)/vendor \
          -I$(ROOT)/components/decode_pipeline/include -I$(ROOT)/tools/decode_recall -Wno-format

decode_bench_host: $(SRCS) ../main/bench_core.h ../main/bench_configs.h ../main/bench_asub.h \
        $(ROOT)/tools/decode_recall/audio_subtract.h \
        $(ROOT)/components/decode_pipeline/include/decode_limits.h \
        $(ROOT)/components/decode_pipeline/include/decode_core.h
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lm -pthread

clean:
	rm -f decode_bench_host
