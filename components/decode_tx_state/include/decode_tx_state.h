#pragma once

#include <cstdint>

// ============================================================================
// decode_tx_state.h
//
// The shared contract between the slot loop (main.cpp, core 0) and the
// audio/decode pipeline (main/audio/, core 1), owned here as accessor
// functions instead of shared as bare `extern` globals -- this is the "real
// interface" the original decode_tx_state.h (main/, now retired) named as
// the goal, done as part of docs/architecture/main_board.md (P4 (M5Stack Unit PoE-P4, U213)) rather than left for later.
//
// Semantics are unchanged from the file this replaces: the same
// single-writer/single-reader access pattern per field, the same `volatile`
// qualifier on the underlying storage wherever the original had one (see
// decode_tx_state.cpp), no new locking introduced. This is a relocation of
// an existing contract, not a redesign of it -- the actual slot-loop/
// decode-pipeline handshake this enables (g_decode_applied_slot_idx gating
// TX for slot N on slot N-1's decode) is unchanged.
// ============================================================================

// --- Decode configuration (read by the pipeline, set from the UI) -----------
bool decode_tx_state_get_decode_enabled(void);
void decode_tx_state_set_decode_enabled(bool enabled);

// --- Decode progress (written by the audio task, read by the slot loop) -----
// The applied index is the monotonic index of the most recent slot whose decode has been handed to the main
// loop (or whose audio was never decoded, e.g. paused/skipped): written by the decode task on core 1, read by
// check_slot_boundary on core 0. With decode_pipeline_result_pending() false, the main loop has also taken it
// (decode_pipeline_apply()). Enforces the sequential invariant "TX in slot N is blocked until the decode for
// slot N-1 has been applied." Stored as 32 bits, like the deaf index below, so core 0 never reads it
// half-written.
//
// One for each channel, named by its place in the plan the pipeline runs (docs/architecture/decode.md,
// Channels) and counted in that channel's own slots, FT4's 7.5 s periods for an FT4 channel: a transmission on
// a channel waits for that channel's previous slot, whatever its mode or band.
#define DECODE_TX_CHANNELS 4
int64_t decode_tx_state_get_applied_idx(int channel);
void    decode_tx_state_set_applied_idx(int channel, int64_t slot_idx);
// Every channel's marks back to -1: a new run's channels are other channels, counted in other units.
void    decode_tx_state_reset_channels(void);
bool    decode_tx_state_get_decode_in_progress(void);
void    decode_tx_state_set_decode_in_progress(bool in_progress);

// --- TX state (written by the slot loop, read by the pipeline) --------------
// was_txing stays set from TX start until the slot loop has ticked autoseq
// after the tones end. That clear is ~10 ms after 12.64 s, the same moment
// the 79th block arrives, so the pipeline does not skip on this flag alone.
bool decode_tx_state_get_tx_active(void);
void decode_tx_state_set_tx_active(bool active);
bool decode_tx_state_get_was_txing(void);
void decode_tx_state_set_was_txing(bool was_txing);
// The slot of each channel a transmission started in, in that channel's own slots. The pipeline skips that
// slot's decode and clears it. -1 means none. Stored as 32 bits: a slot index fits, and a 32-bit store is one
// write on the P4. Deaf by overlap (docs/architecture/decode.md): a transmission sets it for every channel of
// the run (ft8_tx_slot_transmit()), since one that ends before a channel's decode starts is not covered by
// tx_active alone.
int64_t decode_tx_state_get_tx_deaf_idx(int channel);
void    decode_tx_state_set_tx_deaf_idx(int channel, int64_t slot_idx);

// --- Stream state (set by stream_uac.cpp, read by the slot loop) -----------
bool decode_tx_state_get_streaming(void);
void decode_tx_state_set_streaming(bool streaming);
// Set after CDC-ACM opens during an explicit user connection; the slot loop
// consumes it once to synchronize the selected band and mode.
bool decode_tx_state_get_cdc_initial_sync_pending(void);
void decode_tx_state_set_cdc_initial_sync_pending(bool pending);
