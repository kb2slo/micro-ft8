#pragma once

#include "decode_types.h"

#include <stdint.h>

#include "autoseq.h"

// B68: headless CAT tone TX scheduler for PoE-P4 (no UI).

// Slot parity the armed (or last armed) TX goes out on; SLOT_STATE's parity.
int tx_scheduler_target_parity(void);

void tx_scheduler_arm_from_autoseq(void);
void arm_pending_tx(const AutoseqTxEntry &pending);

// Re-arm from the queue after the operator changed it (Call CQ, the CQ's
// parity, an entry's tries). Leaves a TX on the air alone.
void tx_scheduler_rearm(void);

// Call CQ on `channel`, on the slot of its mode it can still key, or the next
// (autoseq_cq_parity()). False if a CQ is already queued or the queue is full.
bool tx_scheduler_call_cq(RxChannel channel);

// Call every main-loop tick: slot boundary + per-tone CAT TA.
void tx_scheduler_tick(void);

void tx_scheduler_cancel(void);

// The channel of the transmission on the air, false while none is. A settings write that ends that channel, or makes
// its band receive only, stops it (porta_host_config_set()).
bool tx_scheduler_on_air_channel(RxChannel *out);

// SWR protection (docs/architecture/radio.md, SWR protection trips on a QMX). The operator
// called CQ, replied or pressed Tune: leave the stopped state, clearing the radio's lock when
// it was set (`clear_anyway`: Tune, since its own trip leaves the lock set).
void tx_scheduler_swr_operator_start(bool clear_anyway);
// Why Call CQ and a reply are refused now, or null: a transmission's trip stopped the station a moment ago
// (swr_trip.h, kSwrStopHoldMs), so a tap already on its way is not the operator's decision to start again.
const char *tx_scheduler_swr_hold_refusal(void);
// The radio's lock is set now (the latest SR reply).
bool tx_scheduler_swr_tripped(void);
// Tune ended on a trip: the TX HUD shows it for the rest of the slot.
void tx_scheduler_swr_abort_note(void);
// Why the TX HUD shows an abort now, or null.
const char *tx_scheduler_hud_abort_reason(void);
// Why the message armed for this slot was not keyed, or nullptr when it was or nothing was due.
const char *tx_scheduler_hud_not_keyed_reason(void);

// Operate TX HUD: active while CAT tones are in flight; snapshot is the
// armed/in-flight message text, on-air offset and channel (power/SWR filled by the caller).
bool tx_scheduler_hud_active(void);
bool tx_scheduler_hud_snapshot(const char **text_out, int *offset_hz_out, RxChannel *channel_out);
// The mode the armed TX goes out in, whose slots the phone's slot bar counts; FT8 when nothing is armed.
RxMode tx_scheduler_armed_mode(void);

// The plan's channels, by their place in it, which is how the pipeline and the TX marks name a channel
// (decode_tx_state.h). Provided by main.cpp, which holds the plan; main loop only.
struct RxChannel;
int rx_plan_channel_of(const RxChannel &channel);  // -1: not a channel of the plan
int rx_plan_station_channel(void);                 // the station's (station_lead_channel()), in the pipeline's run
int rx_plan_periods_ms(int *out, int max);         // each channel's slot length; returns how many
