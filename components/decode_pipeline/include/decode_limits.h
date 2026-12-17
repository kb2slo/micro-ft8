#pragma once

// How many candidates decode_slot() asks ftx_find_candidates() for.
// The recall harness and the decode bench's "today" row take this value, so a
// change here is what CI scores (tools/decode_recall).
#define DECODE_MAX_CANDIDATES 256

// Where each mode's decode starts, in blocks of its waterfall (decode.md, Decoding later in the slot): later
// sees more of each signal, and leaves less time. With two workers FT8 decodes most at 83 blocks (13.28 s)
// and FT4 at 120 (5.76 s into its period), on the host (tools/decode_recall/sweep_start.py, 2026-11-07).
// Beside FT8, FT4's second period keeps 105 blocks (12.54 s into FT8's slot) and finishes before FT8's
// starts, so the two never share the cores.
#define DECODE_TRIGGER_FT8 83
#define DECODE_TRIGGER_FT4 120
#define DECODE_TRIGGER_FT4_BESIDE_FT8 105

// A slot's decode budget in units (decode_core.h; decode.md, The work budget): an LDPC iteration is one unit,
// a search DECODE_COST_SEARCH, a candidate tried DECODE_COST_CANDIDATE beside its iterations. The costs are
// decode_bench's on the P4 (2026-11-06): a search about 370 iterations, a candidate nothing the five slots
// could separate from its iterations. Each budget is what the time from its start to its deadline holds at
// the rate two workers run on the air, hand-off and SLOT line included: 0.221 ms a unit for FT8 alone and
// 0.243 beside FT4 (the SLOT lines of 2026-11-07, its costliest slots), with about 100 ms to spare: FT8
// alone 7,300 in 1.72 s; FT8 beside FT4 6,500; FT4's first period 7,000 in its 1.74 s; its second 2,800 in
// the 0.74 s before FT8 starts. On the corpora and the captures none of them costs a message against no
// budget (decode.md). The recall harness scores these values, like the cap above.
#define DECODE_BUDGET_UNITS 7300
#define DECODE_BUDGET_FT8_BESIDE_FT4 6500
#define DECODE_BUDGET_FT4 7000
#define DECODE_BUDGET_FT4_BESIDE_FT8 2800
#define DECODE_COST_SEARCH 370
#define DECODE_COST_CANDIDATE 0

// An LDPC iteration costs FT4 what it costs FT8, and an FT4 search 0.24 of an FT8 one, on the host
// (tools/decode_bench/score_ft4_edge.py --ours --costs, 2026-11-07): about 90 units on the P4, scaled from
// DECODE_COST_SEARCH. Estimated, not yet timed on the P4.
#define DECODE_COST_SEARCH_FT4 90

// A shared budget (decode_budget.h, decode_plan_shares(); decode.md, The work budget): what channels on more
// than one stream, an HL2's two bands, may spend between them in each 15 s, and the least a channel is worth
// decoding with. Sized when two receivers and four front ends left decode's helper little of core 0 and a unit
// took about 0.48 ms against 0.22 ms for one channel (the SLOT lines of 2026-12-15, four channels), so 15 s held
// about 31,000 units. Since decodes run ahead on the decode task (decode_workers.c) a unit takes about 0.31 ms
// there and four channels 6.8 s of each 15 s (2026-12-16, an hour). It stays: 5,500 units cost FT8 one message
// in a thousand on the corpora, and more would finish later for almost nothing. FT8's floor is the least
// budget scored (tools/decode_recall/budget.py, 2026-12-15): 1,500 units still found 97.0% of what no budget
// finds on the two corpora, 5,500 all but one message in 1,006, and under 1,500 nothing is measured, so a
// channel that would get less is refused rather than decoded at a depth nobody has scored. FT4's floor, five
// searches, is chosen and not measured.
#define DECODE_SHARED_UNITS 22000
#define DECODE_SHARE_FLOOR_FT8 1500
#define DECODE_SHARE_FLOOR_FT4 500

// The most the channel a reply waits on spends of a shared budget in a period (decode_order_reply_units()): its
// decode starts about 70 ms after its trigger, 1.65 s before FT8's boundary, and with two receivers and four
// front ends a unit takes about 0.33 ms after 0.11 s (the SLOT lines of 2026-12-16: 1.92 s at 5,480 units, 0.29 s
// past the boundary in 75 slots of 78; at 4,180, 1.37 s and 0.27 s before it, 25 ms at the least of 80; at
// 3,990, 1.28 s and 0.35 s before it, 0.23 s at the least of 82). 4,000 finds 985 of the corpora's 1,006 messages against 1,005 at 5,500
// (tools/decode_recall/budget.py). Sized on FT8 at four channels; FT4's share is under it there.
#define DECODE_REPLY_UNITS 4000
