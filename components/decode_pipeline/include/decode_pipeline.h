#pragma once

#include <cstdint>
#include <string>

#include "decode_types.h"

#include "ft8_audio_pipeline.h"
#include "heard_ring.h"

// The decode/autoseq-arm/RTC-auto-sync pipeline (docs/architecture/main_board.md (P4 (M5Stack Unit PoE-P4, U213)) -- extracted
// out of main.cpp; this is what P4's "RX decode" milestone build-forces into
// components/, per STYLE's module-placement rule). Called once per slot of each channel by
// ft8_audio_pipeline_run()'s decode task (ft8_decode, core 1), with the channel's finished slot. Decodes it
// with the channel's own decode state (decode_core.h) and steps the clock on the decode task,
// then hands the slot's decodes to decode_pipeline_apply().
void decode_slot(const ft8_slot_t* slot);

// The main loop's half of each decode: applies each channel's slot decode_slot()
// last handed over -- the heard-grid and recently-worked tables, the sort,
// autoseq_on_decodes(), arming, the decode ids and porta_emit_decode() -- so the
// decode task touches none of them. Call it on every pass of the main loop,
// before the slot cycle.
void decode_pipeline_apply(void);

// True while the channel that gates this transmission, the one it goes out on, named by its place in the plan,
// has a decoded slot waiting for decode_pipeline_apply(). The TX trigger holds on it as on decode_in_progress:
// a slot's decode is not applied until the main loop has applied it.
bool decode_pipeline_result_pending(int channel);

// The station call the decode task tests decodes against (addressed to us,
// the DXpedition rewrite). The main loop sets it whenever the call changes;
// the decode task reads its own copy, never the board's g_call. Empty until
// set, which matches nothing.
void decode_pipeline_set_my_call(const std::string& call);

// Resolves a decode_id handed out by an earlier decode_pipeline_apply() call
// (see porta_emit_decode) back to the UiRxLine a QUEUE_REPLY names. Main loop.
bool find_decode_for_reply(uint32_t decode_id, UiRxLine* out);

// True if dxcall_norm was logged within the ADIF dedupe window (10 min) on the radio's band in this mode. Each
// board registers it with autoseq_set_recent_qso_callback(), which consults it
// only before starting a new QSO.
bool decode_pipeline_recently_logged(const std::string& dxcall_norm, RxChannel channel);

// Decodes addressed to us reach autoseq only on a channel `fn` says the station listens to now
// (station_listens(), station_channel.h), so none starts or advances a QSO while the radio is off the
// station's dial. Unset, every channel is listened to.
void decode_pipeline_set_channel_listened(bool (*fn)(RxChannel channel));

// What the station's log knows of a decode's sender (PORTA_WORKED_* bits, qso_log_store_worked()), asked as
// each decode goes to the sidekick, on the main loop. Unset, every decode goes with none.
void decode_pipeline_set_worked(uint8_t (*fn)(const char* call, uint32_t dial_hz));

// True while a station slot in the last two minutes showed the clock on its slots (decode_sync_phase_good()):
// a browser clock set may then move it only by whole slots (clock_set_decide(), docs/architecture/time.md).
bool decode_pipeline_phase_good(void);

// The grid dxcall_norm last sent in any decode (heard_grid.h). Each board
// registers it with autoseq_set_heard_grid_callback(), which consults it only
// when a QSO logs with no grid of its own.
bool decode_pipeline_heard_grid(const std::string& dxcall_norm, std::string* grid_out);

// Every decode the main board has made since boot, newest last (heard_ring.h; docs/architecture/decode.md, The heard ring). The main loop's:
// decode_pipeline_apply() adds to it, and only the main loop may read it.
const HeardRing* decode_pipeline_heard(void);

// The station's own transmission, kept in the heard ring when it ends (docs/architecture/decode.md, The heard
// ring): its message, its slot in its mode's slots (kept as 0 when counted on an unset clock), the dial and
// offset it went out on, and how it ended (0 sent whole, kHeardTxStopped, kHeardTxNotKeyed). The main loop's, as
// the ring is.
void decode_pipeline_heard_tx(const char* text, int64_t slot_idx, uint8_t slot_len_ds, uint32_t dial_hz,
                              int offset_hz, uint8_t outcome);
