CXX      = g++
CC       = gcc
# -MMD -MP writes each object's header dependencies to a .d file, included at the bottom, so a
# changed header rebuilds what includes it. Without them a stale object linked into a test passes
# or fails on the old code (seen 2026-10-24).
CXXFLAGS = -DHOST_MOCK -std=c++17 -g -Wall -Wno-unused-variable -MMD -MP
CFLAGS   = -DHOST_MOCK -g -Wall -MMD -MP

# host_mock first so mock esp_log.h shadows the real one
INCLUDES = -I. \
           -I../components/station/include \
           -I../components/qso_log/include \
           -I../components/decode_types/include \
           -I../components/radio_control/include \
           -I../components/autoseq/include \
           -I../components/decode_tx_state/include \
           -I../components/callsign_hashtable/include \
           -I../components/protocol/include \
           -I../components/debug_log/include \
           -I../components/adif/include \
           -I../components/storage_service/include \
           -I../components/rtc_core/include \
           -I../components/decode_pipeline/include \
           -I../components/dial_history/include \
           -I../components/amp_band_prime/include \
           -I../components/swr_sweep/include \
           -I../components/swr_trip/include \
           -I../components/tx_watchdog/include \
           -I../components/ft8_lib -I../components/ft8_lib/vendor \
           -I../components/ft8_lib/vendor/ft8 \
           -I../components/porta_proto/include \
           -I../components/heard_ring/include \
           -I../components/hl2_proto/include \
           -I../components/iq_frontend/include

CORE_SRC   = ../components/autoseq/autoseq.cpp
MOCK_SRC   = host_main.cpp host_mocks.cpp json_parser.cpp scenario.cpp
# FT8 encode sources (uncomment to link real encoder):
# FT8_SRC  = ../components/ft8_lib/vendor/ft8/encode.c ../components/ft8_lib/vendor/ft8/message.c \
#            ../components/ft8_lib/vendor/ft8/crc.c ../components/ft8_lib/vendor/ft8/text.c

ALL_CXX_SRC = $(CORE_SRC) $(MOCK_SRC)
ALL_C_SRC   = $(FT8_SRC)

CXX_OBJ = $(ALL_CXX_SRC:.cpp=.o)
C_OBJ   = $(ALL_C_SRC:.c=.o)
OBJ     = $(CXX_OBJ) $(C_OBJ)

TARGET = host_test
SIM_TARGET = sim_station
UNIQUE_TARGET = host_test_unique_callsign
CQ_TRIES_TARGET = host_test_cq_tries
ADIF_TARGET = host_test_adif_merge
STATION_TARGET = host_test_station
DECODE_SORT_TARGET = host_test_decode_sort
QSO_BROWSE_TARGET = host_test_qso_browse
PORTA_PROTO_TARGET = host_test_porta_proto
PAIRING_TOKEN_TARGET = host_test_pairing_token
WEB_PAGE_TARGET = host_test_web_page
EVENT_STATE_TARGET = host_test_event_state
FW_POLICY_TARGET = host_test_fw_policy
AP_NAME_TARGET = host_test_ap_name
WIFI_MOVE_TARGET = host_test_wifi_move
STORAGE_GUARD_TARGET = host_test_storage_format_guard
APP_PACK_TARGET = host_test_app_pack
APP_PUSH_TARGET = host_test_app_push
PORTA_FW_RX_TARGET = host_test_porta_fw_rx
RECENT_QSO_TARGET = host_test_recent_qso
QUEUE_HEAD_TARGET = host_test_queue_head
CHANNEL_ENTRIES_TARGET = host_test_channel_entries
ROGERS_ONCE_TARGET = host_test_rogers_once
DIAL_HISTORY_TARGET = host_test_dial_history
ADIF_LOGGER_TARGET = host_test_adif_logger
CAT_REPLY_PARSER_TARGET = host_test_cat_reply_parser
AMP_BAND_PRIME_TARGET = host_test_amp_band_prime
SWR_SWEEP_TARGET = host_test_swr_sweep
SWR_TRIP_TARGET = host_test_swr_trip
TX_WATCHDOG_TARGET = host_test_tx_watchdog
TX_READY_TARGET = host_test_tx_ready
TX_OFFSET_TARGET = host_test_tx_offset
QMX_IQ_LINK_TARGET = host_test_qmx_iq_link
QMX_MENU_READ_TARGET = host_test_qmx_menu_read
QMX_MENU_WRITE_TARGET = host_test_qmx_menu_write
QMX_IQ_CHANNEL_TARGET = host_test_qmx_iq_channel
SLOT_DEFICIT_TARGET = host_test_slot_deficit
SAMPLE_RING_TARGET = host_test_sample_ring
BLOCK_ACTIVITY_TARGET = host_test_block_activity
TX_SLOT_TARGET = host_test_tx_slot
CORE_BUSY_TARGET = host_test_core_busy
DECODE_RETRY_TARGET = host_test_decode_retry
DECODE_BUDGET_TARGET = host_test_decode_budget
DECODE_SYNC_TARGET = host_test_decode_sync
DECODE_SNR_TARGET = host_test_decode_snr
PORTA_OUT_QUEUE_TARGET = host_test_porta_out_queue
HEARD_GRID_TARGET = host_test_heard_grid
DECODE_FIELDS_TARGET = host_test_decode_fields
RTC_CORE_TARGET = host_test_rtc_core
HL2_PROTO_TARGET = host_test_hl2_proto
HL2_TX_TARGET = host_test_hl2_tx
HL2_FILTER_SEQ_TARGET = host_test_hl2_filter_seq
RADIO_CONTROL_TARGET = host_test_radio_control
RADIO_CONTROL_QMX_TARGET = host_test_radio_control_qmx
HL2_FRONTEND_TARGET = host_test_hl2_frontend
IQ_FRONTEND_TARGET = host_test_iq_frontend
LISTEN_DSP_TARGET = host_test_listen_dsp
LISTEN_RING_TARGET = host_test_listen_ring

all: $(TARGET) $(UNIQUE_TARGET) $(CQ_TRIES_TARGET) $(ADIF_TARGET) $(STATION_TARGET) \
     $(DECODE_SORT_TARGET) $(QSO_BROWSE_TARGET) \
     $(PORTA_PROTO_TARGET) $(PAIRING_TOKEN_TARGET) \
     $(WEB_PAGE_TARGET) $(EVENT_STATE_TARGET) $(FW_POLICY_TARGET) $(AP_NAME_TARGET) $(WIFI_MOVE_TARGET) $(STORAGE_GUARD_TARGET) $(APP_PACK_TARGET) $(APP_PUSH_TARGET) $(PORTA_FW_RX_TARGET) \
     $(RECENT_QSO_TARGET) $(QUEUE_HEAD_TARGET) $(CHANNEL_ENTRIES_TARGET) $(ROGERS_ONCE_TARGET) $(DIAL_HISTORY_TARGET) $(ADIF_LOGGER_TARGET) \
     $(CAT_REPLY_PARSER_TARGET) $(AMP_BAND_PRIME_TARGET) $(SWR_SWEEP_TARGET) $(SWR_TRIP_TARGET) $(TX_WATCHDOG_TARGET) $(TX_READY_TARGET) $(TX_OFFSET_TARGET) $(QMX_IQ_LINK_TARGET) $(QMX_MENU_READ_TARGET) $(QMX_MENU_WRITE_TARGET) $(QMX_IQ_CHANNEL_TARGET) \
     $(SLOT_DEFICIT_TARGET) $(SAMPLE_RING_TARGET) $(BLOCK_ACTIVITY_TARGET) $(TX_SLOT_TARGET) $(CORE_BUSY_TARGET) \
     $(DECODE_RETRY_TARGET) $(DECODE_BUDGET_TARGET) $(DECODE_SYNC_TARGET) $(DECODE_SNR_TARGET) \
     $(PORTA_OUT_QUEUE_TARGET) $(HEARD_GRID_TARGET) $(DECODE_FIELDS_TARGET) $(RTC_CORE_TARGET) \
     $(HL2_PROTO_TARGET) $(HL2_TX_TARGET) $(HL2_FILTER_SEQ_TARGET) $(RADIO_CONTROL_TARGET) $(RADIO_CONTROL_QMX_TARGET) $(IQ_FRONTEND_TARGET) $(HL2_FRONTEND_TARGET) $(LISTEN_DSP_TARGET) $(LISTEN_RING_TARGET) \
     $(SIM_TARGET)

$(TARGET): $(OBJ) porta_event_json.o heard_grid.o
	$(CXX) $(CXXFLAGS) -o $@ $^

porta_event_json.o: ../components/porta_proto/porta_event_json.c
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

SIM_OBJ = sim_station.o scenario.o host_mocks.o json_parser.o \
          ../components/autoseq/autoseq.o porta_proto.o porta_event_json.o swr_sweep.o heard_grid.o station.o heard_ring.o \
          station_file.o cJSON.o qmx_iq_channel.o sim_listen.o listen_dsp.o listen_ring.o iq_frontend.o
sim_listen.o: sim_listen.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -O2 -I../components/listen_dsp/include -I../components/iq_frontend/include -I../sidekick/main -c $< -o $@
$(SIM_TARGET): $(SIM_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lm -pthread

UNIQUE_OBJ = ../components/autoseq/autoseq.o host_mocks.o test_unique_callsign.o
$(UNIQUE_TARGET): $(UNIQUE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

CQ_TRIES_OBJ = ../components/autoseq/autoseq.o host_mocks.o test_cq_tries.o
$(CQ_TRIES_TARGET): $(CQ_TRIES_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

TX_WATCHDOG_OBJ = ../components/autoseq/autoseq.o host_mocks.o test_tx_watchdog.o
$(TX_WATCHDOG_TARGET): $(TX_WATCHDOG_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

TX_OFFSET_OBJ = ../components/autoseq/autoseq.o host_mocks.o test_tx_offset.o
$(TX_OFFSET_TARGET): $(TX_OFFSET_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

RECENT_QSO_OBJ = ../components/autoseq/autoseq.o host_mocks.o test_recent_qso.o
$(RECENT_QSO_TARGET): $(RECENT_QSO_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

QUEUE_HEAD_OBJ = ../components/autoseq/autoseq.o host_mocks.o test_queue_head.o
CHANNEL_ENTRIES_OBJ = ../components/autoseq/autoseq.o host_mocks.o qmx_iq_channel.o station.o test_channel_entries.o
HEARD_GRID_OBJ = ../components/autoseq/autoseq.o heard_grid.o decode_fields.o host_mocks.o test_heard_grid.o
heard_grid.o: ../components/decode_pipeline/heard_grid.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(HEARD_GRID_TARGET): $(HEARD_GRID_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

DECODE_FIELDS_OBJ = decode_fields.o test_decode_fields.o
decode_fields.o: ../components/decode_pipeline/decode_fields.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(DECODE_FIELDS_TARGET): $(DECODE_FIELDS_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

ROGERS_ONCE_OBJ = ../components/autoseq/autoseq.o host_mocks.o test_rogers_once.o
$(ROGERS_ONCE_TARGET): $(ROGERS_ONCE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

# settimeofday is renamed so the test never sets this machine's clock; the
# test defines rtc_test_settimeofday.
RTC_CORE_OBJ = rtc_core.o test_rtc_core.o
rtc_core.o: ../components/rtc_core/rtc_core.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -Dsettimeofday=rtc_test_settimeofday -c $< -o $@
$(RTC_CORE_TARGET): $(RTC_CORE_OBJ)
	$(CXX) $(CXXFLAGS) -pthread -o $@ $^

# The sweep runs about a thousand tones; -O2 keeps it to a second or two.
IQ_FRONTEND_OBJ = iq_frontend.o test_iq_frontend.o
iq_frontend.o: ../components/iq_frontend/iq_frontend.c
	$(CC) $(CFLAGS) -O2 -I../components/iq_frontend/include -c $< -o $@
test_iq_frontend.o: test_iq_frontend.cpp
	$(CXX) $(CXXFLAGS) -O2 -I../components/iq_frontend/include -c $< -o $@
$(IQ_FRONTEND_TARGET): $(IQ_FRONTEND_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lm

DIAL_HISTORY_OBJ = dial_history.o test_dial_history.o
dial_history.o: ../components/dial_history/dial_history.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(DIAL_HISTORY_TARGET): $(DIAL_HISTORY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

CAT_REPLY_PARSER_OBJ = cat_reply_parser.o test_cat_reply_parser.o
cat_reply_parser.o: ../components/radio_control/cat_reply_parser.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(CAT_REPLY_PARSER_TARGET): $(CAT_REPLY_PARSER_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

AMP_BAND_PRIME_OBJ = amp_band_prime.o test_amp_band_prime.o
amp_band_prime.o: ../components/amp_band_prime/amp_band_prime.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(AMP_BAND_PRIME_TARGET): $(AMP_BAND_PRIME_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

SWR_SWEEP_OBJ = swr_sweep.o test_swr_sweep.o
swr_sweep.o: ../components/swr_sweep/swr_sweep.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(SWR_SWEEP_TARGET): $(SWR_SWEEP_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

SWR_TRIP_OBJ = test_swr_trip.o
test_swr_trip.o: test_swr_trip.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(SWR_TRIP_TARGET): $(SWR_TRIP_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

TX_READY_OBJ = test_tx_ready.o
test_tx_ready.o: test_tx_ready.cpp ../components/radio_control/include/tx_ready.h
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(TX_READY_TARGET): $(TX_READY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

HL2_PROTO_OBJ = hl2_proto.o test_hl2_proto.o
hl2_proto.o: ../components/hl2_proto/hl2_proto.cpp
	$(CXX) $(CXXFLAGS) -I../components/hl2_proto/include -c $< -o $@
test_hl2_proto.o: test_hl2_proto.cpp
	$(CXX) $(CXXFLAGS) -I../components/hl2_proto/include -c $< -o $@
$(HL2_PROTO_TARGET): $(HL2_PROTO_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

HL2_TX_INC = -I../components/hl2_tx/include -I../components/hl2_proto/include -I../components/gfsk_tx/include
HL2_TX_OBJ = hl2_tx.o gfsk_tx.o hl2_proto.o test_hl2_tx.o
hl2_tx.o: ../components/hl2_tx/hl2_tx.cpp
	$(CXX) $(CXXFLAGS) $(HL2_TX_INC) -c $< -o $@
gfsk_tx.o: ../components/gfsk_tx/gfsk_tx.cpp
	$(CXX) $(CXXFLAGS) $(HL2_TX_INC) -c $< -o $@
test_hl2_tx.o: test_hl2_tx.cpp
	$(CXX) $(CXXFLAGS) $(HL2_TX_INC) -c $< -o $@
$(HL2_TX_TARGET): $(HL2_TX_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

HL2_FILTER_SEQ_OBJ = hl2_filter_seq.o hl2_proto.o test_hl2_filter_seq.o
hl2_filter_seq.o: ../components/hl2_tx/hl2_filter_seq.cpp
	$(CXX) $(CXXFLAGS) $(HL2_TX_INC) -c $< -o $@
test_hl2_filter_seq.o: test_hl2_filter_seq.cpp
	$(CXX) $(CXXFLAGS) $(HL2_TX_INC) -I../components/autoseq/include -I../components/radio_control/include \
	    -I../components/decode_types/include -I../components/protocol/include -c $< -o $@
$(HL2_FILTER_SEQ_TARGET): $(HL2_FILTER_SEQ_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

RADIO_CONTROL_OBJ = radio_control.o test_radio_control.o
radio_control.o: ../components/radio_control/radio_control.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
test_radio_control.o: test_radio_control.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(RADIO_CONTROL_TARGET): $(RADIO_CONTROL_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

RADIO_CONTROL_QMX_OBJ = radio_control_qmx.o test_radio_control_qmx.o
radio_control_qmx.o: ../components/radio_control/radio_control_qmx.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
test_radio_control_qmx.o: test_radio_control_qmx.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(RADIO_CONTROL_QMX_TARGET): radio_control.o $(RADIO_CONTROL_QMX_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

QMX_IQ_CHANNEL_OBJ = qmx_iq_channel.o station.o test_qmx_iq_channel.o
qmx_iq_channel.o: ../components/radio_control/qmx_iq_channel.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
test_qmx_iq_channel.o: test_qmx_iq_channel.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(QMX_IQ_CHANNEL_TARGET): $(QMX_IQ_CHANNEL_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

QMX_IQ_LINK_OBJ = test_qmx_iq_link.o
test_qmx_iq_link.o: test_qmx_iq_link.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(QMX_IQ_LINK_TARGET): $(QMX_IQ_LINK_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

QMX_MENU_READ_OBJ = test_qmx_menu_read.o
test_qmx_menu_read.o: test_qmx_menu_read.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(QMX_MENU_READ_TARGET): $(QMX_MENU_READ_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

QMX_MENU_WRITE_OBJ = test_qmx_menu_write.o
test_qmx_menu_write.o: test_qmx_menu_write.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(QMX_MENU_WRITE_TARGET): $(QMX_MENU_WRITE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

HL2_FRONTEND_OBJ = iq_frontend.o test_hl2_frontend.o
test_hl2_frontend.o: test_hl2_frontend.cpp
	$(CXX) $(CXXFLAGS) -I../components/hl2_proto/include -I../components/iq_frontend/include \
	      -I../components/decode_types/include -I../components/protocol/include -c $< -o $@
$(HL2_FRONTEND_TARGET): $(HL2_FRONTEND_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lm

LISTEN_DSP_OBJ = iq_frontend.o listen_dsp.o test_listen_dsp.o
listen_dsp.o: ../components/listen_dsp/listen_dsp.c
	$(CC) $(CFLAGS) -O2 -I../components/listen_dsp/include -I../components/iq_frontend/include -c $< -o $@
test_listen_dsp.o: test_listen_dsp.cpp
	$(CXX) $(CXXFLAGS) -O2 -I../components/listen_dsp/include -I../components/iq_frontend/include -c $< -o $@
$(LISTEN_DSP_TARGET): $(LISTEN_DSP_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lm

LISTEN_RING_OBJ = listen_ring.o test_listen_ring.o
listen_ring.o: ../sidekick/main/listen_ring.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_listen_ring.o: test_listen_ring.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(LISTEN_RING_TARGET): $(LISTEN_RING_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

SLOT_DEFICIT_OBJ = ft8_slot_deficit.o test_slot_deficit.o
ft8_slot_deficit.o: ../components/ft8_audio_pipeline/ft8_slot_deficit.c
	$(CC) $(CFLAGS) -I../components/ft8_audio_pipeline/include -c $< -o $@
test_slot_deficit.o: test_slot_deficit.cpp
	$(CXX) $(CXXFLAGS) -I../components/ft8_audio_pipeline/include -c $< -o $@
$(SLOT_DEFICIT_TARGET): $(SLOT_DEFICIT_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

SAMPLE_RING_OBJ = ft8_sample_ring.o test_sample_ring.o
ft8_sample_ring.o: ../components/ft8_audio_pipeline/ft8_sample_ring.c
	$(CC) $(CFLAGS) -I../components/ft8_audio_pipeline/include -c $< -o $@
test_sample_ring.o: test_sample_ring.cpp
	$(CXX) $(CXXFLAGS) -I../components/ft8_audio_pipeline/include -c $< -o $@
$(SAMPLE_RING_TARGET): $(SAMPLE_RING_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

BLOCK_ACTIVITY_OBJ = ft8_block_activity.o test_block_activity.o
ft8_block_activity.o: ../components/ft8_audio_pipeline/ft8_block_activity.c
	$(CC) $(CFLAGS) -I../components/ft8_audio_pipeline/include -c $< -o $@
test_block_activity.o: test_block_activity.cpp
	$(CXX) $(CXXFLAGS) -I../components/ft8_audio_pipeline/include -c $< -o $@
$(BLOCK_ACTIVITY_TARGET): $(BLOCK_ACTIVITY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

TX_SLOT_OBJ = ft8_tx_slot.o decode_tx_state.o test_tx_slot.o
TX_SLOT_INC = -I../components/ft8_audio_pipeline/include -I../components/decode_tx_state/include \
              -I../components/radio_control/include
ft8_tx_slot.o: ../components/ft8_audio_pipeline/ft8_tx_slot.cpp
	$(CXX) $(CXXFLAGS) $(TX_SLOT_INC) -c $< -o $@
decode_tx_state.o: ../components/decode_tx_state/decode_tx_state.cpp
	$(CXX) $(CXXFLAGS) $(TX_SLOT_INC) -c $< -o $@
test_tx_slot.o: test_tx_slot.cpp
	$(CXX) $(CXXFLAGS) $(TX_SLOT_INC) -c $< -o $@
$(TX_SLOT_TARGET): $(TX_SLOT_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

CORE_BUSY_OBJ = decode_core_busy.o test_core_busy.o
decode_core_busy.o: ../components/decode_pipeline/decode_core_busy.c
	$(CC) $(CFLAGS) -I../components/decode_pipeline/include -c $< -o $@
test_core_busy.o: test_core_busy.cpp
	$(CXX) $(CXXFLAGS) -I../components/decode_pipeline/include -c $< -o $@
$(CORE_BUSY_TARGET): $(CORE_BUSY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

DECODE_RETRY_OBJ = decode_retry.o test_decode_retry.o
DECODE_RETRY_INC = -I../components/decode_pipeline/include -I../components/ft8_lib/vendor
decode_retry.o: ../components/decode_pipeline/decode_retry.c
	$(CC) $(CFLAGS) $(DECODE_RETRY_INC) -c $< -o $@
test_decode_retry.o: test_decode_retry.cpp
	$(CXX) $(CXXFLAGS) $(DECODE_RETRY_INC) -c $< -o $@
$(DECODE_RETRY_TARGET): $(DECODE_RETRY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

DECODE_BUDGET_OBJ = decode_budget.o test_decode_budget.o
decode_budget.o: ../components/decode_pipeline/decode_budget.c
	$(CC) $(CFLAGS) $(DECODE_RETRY_INC) -c $< -o $@
test_decode_budget.o: test_decode_budget.cpp
	$(CXX) $(CXXFLAGS) $(DECODE_RETRY_INC) -c $< -o $@
$(DECODE_BUDGET_TARGET): $(DECODE_BUDGET_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

DECODE_SYNC_OBJ = decode_sync.o test_decode_sync.o
decode_sync.o: ../components/decode_pipeline/decode_sync.c
	$(CC) $(CFLAGS) -I../components/decode_pipeline/include -c $< -o $@
test_decode_sync.o: test_decode_sync.cpp
	$(CXX) $(CXXFLAGS) -I../components/decode_pipeline/include -c $< -o $@
$(DECODE_SYNC_TARGET): $(DECODE_SYNC_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lm

# decode_snr re-encodes the message for its tones: encode.c, constants.c, crc.c.
DECODE_SNR_OBJ = decode_snr.o snr_encode.o snr_constants.o snr_crc.o test_decode_snr.o
DECODE_SNR_INC = -I../components/decode_pipeline/include -I../components/ft8_lib -I../components/ft8_lib/vendor
decode_snr.o: ../components/decode_pipeline/decode_snr.c
	$(CC) $(CFLAGS) $(DECODE_SNR_INC) -c $< -o $@
snr_encode.o: ../components/ft8_lib/vendor/ft8/encode.c
	$(CC) $(CFLAGS) $(DECODE_SNR_INC) -c $< -o $@
snr_constants.o: ../components/ft8_lib/vendor/ft8/constants.c
	$(CC) $(CFLAGS) $(DECODE_SNR_INC) -c $< -o $@
snr_crc.o: ../components/ft8_lib/vendor/ft8/crc.c
	$(CC) $(CFLAGS) $(DECODE_SNR_INC) -c $< -o $@
test_decode_snr.o: test_decode_snr.cpp
	$(CXX) $(CXXFLAGS) $(DECODE_SNR_INC) -c $< -o $@
$(DECODE_SNR_TARGET): $(DECODE_SNR_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lm

$(QUEUE_HEAD_TARGET): $(QUEUE_HEAD_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(CHANNEL_ENTRIES_TARGET): $(CHANNEL_ENTRIES_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

ADIF_OBJ = adif.o test_adif_merge.o
adif.o: ../components/adif/adif.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(ADIF_TARGET): $(ADIF_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

STATION_OBJ = station.o test_station.o
station.o: ../components/station/station.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(STATION_TARGET): $(STATION_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

DECODE_SORT_OBJ = test_decode_sort.o
$(DECODE_SORT_TARGET): $(DECODE_SORT_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

PORTA_PROTO_OBJ = porta_proto.o porta_event_json.o porta_link_test.o test_porta_proto.o
porta_proto.o: ../components/porta_proto/porta_proto.c
	$(CC) $(CFLAGS) -I../components/porta_proto/include -c $< -o $@
porta_link_test.o: ../components/porta_proto/porta_link_test.c
	$(CC) $(CFLAGS) -I../components/porta_proto/include -c $< -o $@
test_porta_proto.o: test_porta_proto.cpp
	$(CXX) $(CXXFLAGS) -I../components/porta_proto/include -c $< -o $@
$(PORTA_PROTO_TARGET): $(PORTA_PROTO_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

PORTA_OUT_QUEUE_OBJ = porta_out_queue.o porta_proto.o test_porta_out_queue.o
porta_out_queue.o: ../components/porta/porta_out_queue.c
	$(CC) $(CFLAGS) -I../components/porta/include -I../components/porta_proto/include -c $< -o $@
test_porta_out_queue.o: test_porta_out_queue.cpp
	$(CXX) $(CXXFLAGS) -I../components/porta/include -I../components/porta_proto/include \
	      -I../components/decode_types/include -c $< -o $@
$(PORTA_OUT_QUEUE_TARGET): $(PORTA_OUT_QUEUE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

PAIRING_TOKEN_OBJ = pairing_token.o test_pairing_token.o
pairing_token.o: ../sidekick/main/pairing_token.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_pairing_token.o: test_pairing_token.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(PAIRING_TOKEN_TARGET): $(PAIRING_TOKEN_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

WEB_PAGE_OBJ = web_page.o test_web_page.o
web_page.o: ../sidekick/main/web_page.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_web_page.o: test_web_page.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(WEB_PAGE_TARGET): $(WEB_PAGE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

EVENT_STATE_OBJ = event_state.o porta_event_json.o test_event_state.o
event_state.o: ../sidekick/main/event_state.c
	$(CC) $(CFLAGS) -I../components/porta_proto/include -c $< -o $@
test_event_state.o: test_event_state.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../sidekick/main -c $< -o $@
$(EVENT_STATE_TARGET): $(EVENT_STATE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

FW_POLICY_OBJ = fw_policy.o porta_fw_rx.o porta_proto.o test_fw_policy.o
fw_policy.o: ../sidekick/main/fw_policy.c
	$(CC) $(CFLAGS) -I../sidekick/main -I../components/porta_proto/include -c $< -o $@
test_fw_policy.o: test_fw_policy.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -I../components/porta/include -I../components/porta_proto/include -c $< -o $@
$(FW_POLICY_TARGET): $(FW_POLICY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

AP_NAME_OBJ = ap_name.o test_ap_name.o
ap_name.o: ../sidekick/main/ap_name.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_ap_name.o: test_ap_name.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(AP_NAME_TARGET): $(AP_NAME_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

WIFI_MOVE_OBJ = test_wifi_move.o
test_wifi_move.o: test_wifi_move.cpp ../sidekick/main/wifi_move.h
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(WIFI_MOVE_TARGET): $(WIFI_MOVE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

STORAGE_GUARD_OBJ = test_storage_format_guard.o
test_storage_format_guard.o: test_storage_format_guard.cpp ../components/storage_service/include/storage_format_guard.h
	$(CXX) $(CXXFLAGS) -I../components/storage_service/include -c $< -o $@
$(STORAGE_GUARD_TARGET): $(STORAGE_GUARD_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

# The pack reader, against a pack the builder wrote: app_pack_sample.bin is made here by the web
# build's own packer, so the test reads what the other side of the format produces.
PYTHON ?= python3
APP_PACK_OBJ = app_pack.o asset_tag.o test_app_pack.o
app_pack.o: ../sidekick/main/app_pack.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_app_pack.o: test_app_pack.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
app_pack_sample.bin: ../webapp/tools/app_pack.py
	$(PYTHON) $< --sample $@
$(APP_PACK_TARGET): $(APP_PACK_OBJ) app_pack_sample.bin
	$(CXX) $(CXXFLAGS) -o $@ $(APP_PACK_OBJ)

APP_PUSH_OBJ = app_push.o test_app_push.o
app_push.o: ../sidekick/main/app_push.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_app_push.o: test_app_push.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(APP_PUSH_TARGET): $(APP_PUSH_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

PORTA_FW_RX_OBJ = porta_fw_rx.o test_porta_fw_rx.o
porta_fw_rx.o: ../components/porta/porta_fw_rx.c
	$(CC) $(CFLAGS) -I../components/porta/include -I../components/porta_proto/include -c $< -o $@
test_porta_fw_rx.o: test_porta_fw_rx.cpp
	$(CXX) $(CXXFLAGS) -I../components/porta/include -I../components/porta_proto/include -c $< -o $@
$(PORTA_FW_RX_TARGET): $(PORTA_FW_RX_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

QSO_BROWSE_OBJ = qso_browse.o test_qso_browse.o
qso_browse.o: ../components/qso_log/qso_browse.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(QSO_BROWSE_TARGET): $(QSO_BROWSE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

ADIF_LOGGER_OBJ = adif.o adif_logger.o host_mocks.o test_adif_logger.o
adif_logger.o: ../components/qso_log/adif_logger.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../components/qso_store/include -c $< -o $@
test_adif_logger.o: test_adif_logger.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../components/qso_store/include -c $< -o $@
$(ADIF_LOGGER_TARGET): $(ADIF_LOGGER_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

# The station's QSO log on the store, with storage stood in for in memory. Its whole build is this block,
# `all` and `clean` included.
QSO_LOG_STORE_TARGET = host_test_qso_log_store
QSO_LOG_STORE_OBJ = qso_log_store.o qso_browse.o qso_store.o qso_store_fields.o qso_store_journal.o qso_store_query.o \
                    host_mocks.o test_qso_log_store.o
all: $(QSO_LOG_STORE_TARGET)
qso_log_store.o: ../components/qso_log/qso_log_store.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../components/qso_store/include -I../components/storage_service/include -c $< -o $@
test_qso_log_store.o: test_qso_log_store.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../components/qso_store/include -I../components/storage_service/include -c $< -o $@
$(QSO_LOG_STORE_TARGET): $(QSO_LOG_STORE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: qso_log_store_clean
qso_log_store_clean:
	rm -f qso_log_store.o test_qso_log_store.o $(QSO_LOG_STORE_TARGET)
.PHONY: qso_log_store_clean

# The partition table a build carries against the one on flash. Its whole build is this block, `all` and
# `clean` included.
FLASH_TABLE_TARGET = host_test_flash_table
FLASH_TABLE_OBJ = flash_table.o test_flash_table.o
all: $(FLASH_TABLE_TARGET)
flash_table.o: ../components/flash_table/flash_table.cpp
	$(CXX) $(CXXFLAGS) -I../components/flash_table/include -c $< -o $@
test_flash_table.o: test_flash_table.cpp
	$(CXX) $(CXXFLAGS) -I../components/flash_table/include -c $< -o $@
$(FLASH_TABLE_TARGET): $(FLASH_TABLE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: flash_table_clean
flash_table_clean:
	rm -f $(FLASH_TABLE_OBJ) $(FLASH_TABLE_TARGET)
.PHONY: flash_table_clean

# station.json: the settings file, with flash stood in for in memory. Its whole build is this block,
# `all` and `clean` included.
STATION_FILE_TARGET = host_test_station_file
STATION_FILE_OBJ = station.o station_file.o cJSON.o test_station_file.o
all: $(STATION_FILE_TARGET)
station_file.o: ../components/station/station_file.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../components/cjson -c $< -o $@
cJSON.o: ../components/cjson/cJSON.c
	$(CC) -O2 -c $< -o $@
$(STATION_FILE_TARGET): $(STATION_FILE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: station_file_clean
station_file_clean:
	rm -f station_file.o cJSON.o test_station_file.o $(STATION_FILE_TARGET)
.PHONY: station_file_clean

# The QSO store. Its whole build is this block, `all` and `clean` included.
QSO_STORE_TARGET = host_test_qso_store
QSO_STORE_SRC_OBJ = qso_store.o qso_store_fields.o qso_store_journal.o qso_store_query.o
QSO_STORE_OBJ = $(QSO_STORE_SRC_OBJ) test_qso_store.o
all: $(QSO_STORE_TARGET)
$(QSO_STORE_SRC_OBJ): %.o: ../components/qso_store/%.cpp
	$(CXX) $(CXXFLAGS) -I../components/qso_store/include -c $< -o $@
test_qso_store.o: test_qso_store.cpp
	$(CXX) $(CXXFLAGS) -I../components/qso_store/include -c $< -o $@
$(QSO_STORE_TARGET): $(QSO_STORE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: qso_store_clean
qso_store_clean:
	rm -f $(QSO_STORE_OBJ) $(QSO_STORE_TARGET)
.PHONY: qso_store_clean

# The sidekick's query decoding. Its whole build is this block, `all` and `clean` included.
URL_QUERY_TARGET = host_test_url_query
URL_QUERY_OBJ = url_query.o test_url_query.o
all: $(URL_QUERY_TARGET)
url_query.o: ../sidekick/main/url_query.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_url_query.o: test_url_query.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(URL_QUERY_TARGET): $(URL_QUERY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: url_query_clean
url_query_clean:
	rm -f $(URL_QUERY_OBJ) $(URL_QUERY_TARGET)
.PHONY: url_query_clean

# Which of the web app's files the sidekick lets a browser keep. Its whole build is this block, `all` and
# `clean` included.
ASSET_TAG_TARGET = host_test_asset_tag
ASSET_TAG_OBJ = asset_tag.o test_asset_tag.o
all: $(ASSET_TAG_TARGET)
asset_tag.o: ../sidekick/main/asset_tag.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_asset_tag.o: test_asset_tag.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(ASSET_TAG_TARGET): $(ASSET_TAG_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: asset_tag_clean
asset_tag_clean:
	rm -f $(ASSET_TAG_OBJ) $(ASSET_TAG_TARGET)
.PHONY: asset_tag_clean

# Which connection the sidekick's web server closes to make room. Its whole build is this block, `all` and
# `clean` included.
HTTP_ROOM_TARGET = host_test_http_room
HTTP_ROOM_OBJ = http_room.o test_http_room.o
all: $(HTTP_ROOM_TARGET)
http_room.o: ../sidekick/main/http_room.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_http_room.o: test_http_room.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(HTTP_ROOM_TARGET): $(HTTP_ROOM_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: http_room_clean
http_room_clean:
	rm -f $(HTTP_ROOM_OBJ) $(HTTP_ROOM_TARGET)
.PHONY: http_room_clean

# Which connections the sidekick resets when an allocation fails. Its whole build is this block, `all` and
# `clean` included.
MEM_RELIEF_TARGET = host_test_mem_relief
MEM_RELIEF_OBJ = mem_relief.o test_mem_relief.o
all: $(MEM_RELIEF_TARGET)
mem_relief.o: ../sidekick/main/mem_relief.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_mem_relief.o: test_mem_relief.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(MEM_RELIEF_TARGET): $(MEM_RELIEF_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: mem_relief_clean
mem_relief_clean:
	rm -f $(MEM_RELIEF_OBJ) $(MEM_RELIEF_TARGET)
.PHONY: mem_relief_clean

# When the sidekick decides nothing it sends is leaving. Its whole build is this block, `all` and `clean`
# included.
NET_WATCH_TARGET = host_test_net_watch
NET_WATCH_OBJ = net_watch.o test_net_watch.o
all: $(NET_WATCH_TARGET)
net_watch.o: ../sidekick/main/net_watch.c
	$(CC) $(CFLAGS) -I../sidekick/main -c $< -o $@
test_net_watch.o: test_net_watch.cpp
	$(CXX) $(CXXFLAGS) -I../sidekick/main -c $< -o $@
$(NET_WATCH_TARGET): $(NET_WATCH_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: net_watch_clean
net_watch_clean:
	rm -f $(NET_WATCH_OBJ) $(NET_WATCH_TARGET)
.PHONY: net_watch_clean

# The heard ring. Its whole build is this block, `all` and `clean` included.
HEARD_RING_TARGET = host_test_heard_ring
HEARD_RING_OBJ = heard_ring.o test_heard_ring.o
all: $(HEARD_RING_TARGET)
heard_ring.o: ../components/heard_ring/heard_ring.cpp
	$(CXX) $(CXXFLAGS) -I../components/heard_ring/include -c $< -o $@
test_heard_ring.o: test_heard_ring.cpp
	$(CXX) $(CXXFLAGS) -I../components/heard_ring/include -c $< -o $@
$(HEARD_RING_TARGET): $(HEARD_RING_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: heard_ring_clean
heard_ring_clean:
	rm -f $(HEARD_RING_OBJ) $(HEARD_RING_TARGET)
.PHONY: heard_ring_clean

# The decode a reply names, from its heard-ring record. Its whole build is this block.
HEARD_REPLY_TARGET = host_test_heard_reply
HEARD_REPLY_OBJ = heard_ring.o heard_reply.o decode_fields.o test_heard_reply.o
all: $(HEARD_REPLY_TARGET)
heard_reply.o: ../components/decode_pipeline/heard_reply.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@
$(HEARD_REPLY_TARGET): $(HEARD_REPLY_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^
clean: heard_reply_clean
heard_reply_clean:
	rm -f heard_reply.o test_heard_reply.o $(HEARD_REPLY_TARGET)
.PHONY: heard_reply_clean

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -f *.d $(OBJ) porta_event_json.o sim_station.o sim_listen.o $(SIM_TARGET) \
	      $(UNIQUE_OBJ) $(CQ_TRIES_OBJ) $(ADIF_OBJ) $(STATION_OBJ) \
	      $(DECODE_SORT_OBJ) $(QSO_BROWSE_OBJ) \
	      $(TARGET) $(UNIQUE_TARGET) $(CQ_TRIES_TARGET) $(ADIF_TARGET) $(STATION_TARGET) \
	      $(DECODE_SORT_TARGET) $(QSO_BROWSE_TARGET) \
	      $(PAIRING_TOKEN_OBJ) $(PAIRING_TOKEN_TARGET) \
	      $(WEB_PAGE_OBJ) $(WEB_PAGE_TARGET) \
	      $(EVENT_STATE_OBJ) $(EVENT_STATE_TARGET) \
	      $(FW_POLICY_OBJ) $(FW_POLICY_TARGET) \
	      $(AP_NAME_OBJ) $(AP_NAME_TARGET) \
	      $(WIFI_MOVE_OBJ) $(WIFI_MOVE_TARGET) $(STORAGE_GUARD_OBJ) $(STORAGE_GUARD_TARGET) \
	      $(APP_PACK_OBJ) $(APP_PACK_TARGET) app_pack_sample.bin \
	      $(APP_PUSH_OBJ) $(APP_PUSH_TARGET) \
	      $(PORTA_FW_RX_OBJ) $(PORTA_FW_RX_TARGET) \
	      $(DIAL_HISTORY_OBJ) $(DIAL_HISTORY_TARGET) \
	      $(ADIF_LOGGER_OBJ) $(ADIF_LOGGER_TARGET) \
	      $(CAT_REPLY_PARSER_OBJ) $(CAT_REPLY_PARSER_TARGET) \
	      $(AMP_BAND_PRIME_OBJ) $(AMP_BAND_PRIME_TARGET) \
	      $(SWR_SWEEP_OBJ) $(SWR_SWEEP_TARGET) \
	      $(QMX_IQ_LINK_OBJ) $(QMX_IQ_LINK_TARGET) \
	      $(QMX_MENU_READ_OBJ) $(QMX_MENU_READ_TARGET) \
	      $(QMX_MENU_WRITE_OBJ) $(QMX_MENU_WRITE_TARGET) \
	      $(QMX_IQ_CHANNEL_OBJ) $(QMX_IQ_CHANNEL_TARGET) \
	      $(PORTA_PROTO_OBJ) $(PORTA_PROTO_TARGET) \
	      $(PORTA_OUT_QUEUE_OBJ) $(PORTA_OUT_QUEUE_TARGET) \
	      $(DECODE_RETRY_OBJ) $(DECODE_RETRY_TARGET) \
	      $(DECODE_BUDGET_OBJ) $(DECODE_BUDGET_TARGET) \
	      $(DECODE_SYNC_OBJ) $(DECODE_SYNC_TARGET) \
	      $(DECODE_SNR_OBJ) $(DECODE_SNR_TARGET) \
	      $(BLOCK_ACTIVITY_OBJ) $(BLOCK_ACTIVITY_TARGET) \
	      $(TX_SLOT_OBJ) $(TX_SLOT_TARGET) \
	      $(ROGERS_ONCE_OBJ) $(ROGERS_ONCE_TARGET) \
	      $(HEARD_GRID_OBJ) $(HEARD_GRID_TARGET) \
	      $(DECODE_FIELDS_OBJ) $(DECODE_FIELDS_TARGET) \
	      $(RTC_CORE_OBJ) $(RTC_CORE_TARGET) \
	      $(HL2_PROTO_OBJ) $(HL2_PROTO_TARGET) \
	      $(HL2_TX_OBJ) $(HL2_TX_TARGET) \
	      $(HL2_FILTER_SEQ_OBJ) $(HL2_FILTER_SEQ_TARGET) \
	      $(RADIO_CONTROL_OBJ) $(RADIO_CONTROL_TARGET) \
	      $(RADIO_CONTROL_QMX_OBJ) $(RADIO_CONTROL_QMX_TARGET) \
	      $(IQ_FRONTEND_OBJ) $(IQ_FRONTEND_TARGET) \
	      $(HL2_FRONTEND_OBJ) $(HL2_FRONTEND_TARGET)

.PHONY: all clean

# autoseq.o is built beside its source, so its .d is there too (a stale autoseq.o after a decode_types.h change
# failed the scenarios, 2026-11-07).
-include $(wildcard *.d) $(wildcard ../components/autoseq/*.d)
