#pragma once

#include <stdint.h>

// Which of a channel's slots our transmission makes it deaf in, and the applied mark a skipped or decoded slot
// sets for the TX gate (decode_tx_state.h; docs/architecture/decode.md, Deaf by overlap). A channel is named by
// its place in the plan the pipeline runs, and its slot index is in its own mode's units: FT8's 15 s slots,
// FT4's 7.5 s periods.

// A transmission starts in the slot that begins at tx_slot_start_ms, on the clock slots are counted from, and
// is tx_period_ms long as its mode counts slots: each channel of the run whose own slots are at least that long
// is deaf in its slot that holds that moment. period_ms[c] is channel c's slot length, for the run's n channels.
// A channel with shorter slots is not told one: the transmission is still on the air at each of their triggers
// that it covers, which is what skips them (ft8_audio_pipeline.cpp, tx_active), and one cancelled early leaves
// them to decode.
void ft8_tx_slot_transmit(int64_t tx_slot_start_ms, int tx_period_ms, const int* period_ms, int n);
// Whether slot_idx is one our transmission covered, so its decode is skipped.
bool ft8_tx_slot_is_tx(int channel, int64_t slot_idx);
// Clears the transmission's index for this channel once its slot is skipped.
void ft8_tx_slot_clear(int channel, int64_t slot_idx);
// Marks slot_idx applied for the TX gate of this channel. A mark never goes back.
void ft8_tx_slot_mark_applied(int channel, int64_t slot_idx);
