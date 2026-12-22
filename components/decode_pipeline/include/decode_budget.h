#pragma once

// A slot's decode budget and its search cost, by mode and by what shares its window (decode_limits.h;
// docs/architecture/decode.md, FT4). One rule the firmware and its host test both read.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The units one slot of `ft4` (0 FT8, 1 FT4) may spend. `period_idx` is the slot's index in its own mode's
// periods; `beside_other` is 1 when the source carries the other mode too. An FT4 period with an odd index
// is the second half of an FT8 slot: beside FT8 it decodes first and must be done before FT8 starts.
int decode_budget_units(int ft4, int64_t period_idx, int beside_other);

// The blocks of a slot's waterfall its decode starts after (decode_limits.h, DECODE_TRIGGER_*): FT8's start,
// FT4's, or FT4's earlier one for a second period beside FT8. Same arguments as above.
int decode_trigger_blocks(int ft4, int64_t period_idx, int beside_other);

// DECODE_COST_SEARCH for FT8, DECODE_COST_SEARCH_FT4 for FT4.
int decode_cost_search(int ft4);

// 1 when the plan's `n` channels share one budget (decode_plan_shares()): on more than one stream, or two of a mode,
// whose slots end together. 0 for one channel, and for FT8 with FT4 beside it, whose starts and own budgets above keep
// the two apart. `ft4[i]` is channel i's mode.
int decode_plan_shared(const int* ft4, int n, int streams_differ);

// A shared budget: `capacity_units` a 15 s cycle, split evenly between the plan's `n` channels, whatever their
// band or mode. `ft4[i]` is channel i's mode (0 FT8, 1 FT4). A channel never gets more than its mode's budget
// alone would be over the cycle (one FT8 slot, two FT4 periods); what it leaves is split evenly between the
// others. Writes each admitted channel's units for one of its periods to units_out, and returns how many
// channels are admitted: the plan's first m, the most for which no channel's period falls under its mode's
// floor (DECODE_SHARE_FLOOR_*). Channels past m get 0: they are refused, not decoded badly. Pure.
int decode_plan_shares(const int* ft4, int n, int capacity_units, int* units_out);

// The order slots waiting for decode are taken in, where channels share a budget (docs/architecture/decode.md,
// The work budget): the channel a reply waits on first, so its decode is done before the next slot's
// transmission, and the others as they came. Both pure.
//
// How long until the decode of a channel's period starts: its trigger, `trigger_ms` into a period of
// `period_ms`, against the clock. For `grace_ms` after the trigger it is still that one, 0 or less, since the
// slot reaches the decode task a little after its last block; then it is the next period's.
int32_t decode_order_due_ms(int64_t now_ms, int32_t period_ms, int32_t trigger_ms, int32_t grace_ms);

// Which of the `n` waiting slots to decode now, `channels[i]` the channel of the i-th in the order they came:
// its index, or -1 to wait. With no reply waited on (`reply_channel` < 0), the first. Else that channel's slot
// when one waits; and with none waiting, nothing while its next is due within `hold_ms` (`reply_due_ms`,
// above), since a decode started now would still be running when it came. Past that, the first.
int decode_order_pick(const int* channels, int n, int reply_channel, int32_t reply_due_ms, int32_t hold_ms);

// The units a slot of the channel a reply waits on may spend, of its share of a shared budget: no more than
// DECODE_REPLY_UNITS, so the decode ends before the transmission it decides. A share of 0 (the mode's own
// budget, one band) stays 0.
int decode_order_reply_units(int share_units);

#ifdef __cplusplus
}
#endif
