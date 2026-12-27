# Decode: how fast it runs, and how that is measured

The decoder turns received audio into the messages an operator sees, in under two seconds at the end of each slot. This document covers what the decode costs on the main board, the tools that measure it, how it compares with other decoders, how the SNR it reports is held to WSJT-X's, and what was measured and not taken. The decoder's algorithms come from `ft8_lib` ([ft8_lib.md](ft8_lib.md)).

Three ideas organise this area:

1. **The decode has a deadline.** It starts late in the slot, to see as much of each signal as it can, and must finish before the next slot begins, because a reply goes out in that next slot.
2. **Work is counted, not timed.** A slot's decode stops at a budget of work, so where it stops depends only on the signal, and a desktop replays it exactly.
3. **Channels share the cores, and depth is the price.** Each channel added makes every channel search less deeply; none is ranked above another.

**Terms.** Main board (the P4), sidekick, Port A, QMX, HL2, slot, channel, dial, QSO, CQ, autoseq, PSRAM, FT8 and FT4 are defined in [system.md](system.md), **Terms**. This document adds:

- An FT4 slot, 7.5 s long, is also called a **period**, and the **boundary** is where one slot ends and the next begins.
- The **plan** is the list of channels listened to, and the **station's channel** leads it. A radio's receive side is its **source**, and one **run** of the pipeline serves one plan (**Channels**).
- The **front end** turns the radio's I/Q sample stream into audio for one channel. The stream is centred on the radio's local oscillator, the **LO** (**I/Q front end**).
- A **block** is one symbol's worth of audio, 160 ms in FT8. The **waterfall** is a slot's signal levels by time and frequency, built a block at a time by the **monitor**, the stage that runs the FFT. The **per-block AGC** first scales each block to a fixed level, by its **block gain** (**SNR**).
- **t2/f2** is the shipped search resolution: each symbol and each tone spacing is divided in two, so `time_osr` and `freq_osr` are both 2 (**Settings**). A candidate's `time_sub` and `freq_sub` name its subdivision.
- A **search** lists a slot's **candidates**, the places in the waterfall that look like the start of a signal, best first.
- **LDPC** is the modes' error-correcting code, run on a candidate for up to 25 **iterations**.
- The **trigger** is the block at which a slot is handed to the decoder, and the **guard** is the time from there to the boundary.
- A **unit** is the measure of decode work: one LDPC iteration. The **budget** is the most units a slot may spend, and a slot the budget stopped is **cut**.
- The **soft clock** is the station's clock, kept in software ([time.md](time.md)). The **sync step** is a correction to it, taken from the **DT** of a slot's decodes: each decode's start time against its slot.
- `jt9` is the decoder of WSJT-X, the reference FT8 program. **Recall** is the share of its messages that this decoder also finds, and an **extra** is a message this decoder finds and `jt9` does not.
- The **corpora** are two sets of off-air recordings scored against `jt9`: the **in-tree** set of 428 messages and the **busy** set of 1,041.
- The **helper** is a second decode thread; with it the decode has **two workers** (**Channels**).

The radio's samples arrive on an ingest task on core 0, where a front end turns the I/Q stream into 6 kHz audio for each channel and writes it into that channel's ring. The capture task on core 1 drains the rings a block at a time, adding a column to the channel's waterfall for each. At the trigger, late in the slot, capture hands the finished slot to the decode task, also on core 1, and starts filling a second waterfall.

The decode task searches the waterfall, runs LDPC on each candidate, lowers what it decoded in the waterfall and searches once more (**Subtraction**), while the helper on core 0 decodes the next candidate ahead; it stops when its budget is spent. The slot's decodes go to the main loop, which records them in the heard ring (**The heard ring**), hands the ones addressed to the station to autoseq, and sends them over Port A to the sidekick and the web app. Two things flow back: the timing of a slot's decodes steps the soft clock, and each decoded slot is marked applied, which lets the next transmission start.

```mermaid
flowchart LR
    radio["Radio<br/>I/Q stream"] --> ingest
    subgraph core0["Core 0"]
        ingest["Ingest task<br/>front end: I/Q to 6 kHz audio"]
        helper["Decode helper<br/>the next candidate ahead"]
        main["Main loop<br/>heard ring, autoseq, Port A"]
    end
    subgraph core1["Core 1"]
        capture["Capture task<br/>leveling, FFT, waterfall"]
        decode["Decode task<br/>search, LDPC, subtraction, SNR"]
    end
    ingest -- "a ring per channel" --> capture
    capture -- "the finished slot, at the trigger" --> decode
    decode <--> helper
    decode -- "the slot's decodes" --> main
    main -- "Port A" --> sidekick["Sidekick and web app"]
    decode -. "sync step" .-> clock["Soft clock"]
    decode -. "slot marked applied" .-> tx["Transmit trigger"]
```

What is planned is on the roadmap: taking the stations that overlap a QSO partner out of the audio (row [kkap](../ROADMAP.md#kkap)), decoding with the expected bits of a QSO's next message filled in (row [qauk](../ROADMAP.md#qauk)), a larger corpus of recordings (row [B86](../roadmap/ideas.md#B86)), a finer time search (row [n2e7](../ROADMAP.md#n2e7)), and what is left of another fork's feature list (row [I26](../roadmap/ideas.md#I26)). The decode's time budget across several channels belongs to the several-channels epic ([u8mc](../roadmap/several-channels.md)).

## The time budget

This section covers when a slot's decode starts, the deadline it must meet, how audio reaches it, and the console lines that report each slot's timing. The capture loop, `ft8_audio_pipeline_run()`, is where a slot is handed to decode.

### The trigger and the guard

An FT8 slot is handed to decode after **83 blocks, 13.28 s** into the slot. Decode must finish before the next boundary at 15.0 s, which leaves a **1.72 s guard**. The trigger point is a design choice, not a property of FT8 (**Decoding later in the slot**, below).

Measurements in this document that name 79 blocks, 12.64 s or a 2.36 s guard were taken with an earlier trigger of 79 blocks, before the second worker made a later start affordable.

The clock that matters is candidate search plus decode: the search and the LDPC run on each candidate. The FFT is not on that clock, because it runs as audio arrives and takes about 2% of a core.

### How audio reaches the decode

Two tasks and a ring carry the audio ([main_board.md](main_board.md), **Tasks**). The ingest task reads the radio and writes each channel's audio into a ring of 16,384 samples, 2.7 s at 6 kHz, and the capture task drains it.

The capture task processes each block as soon as its last sample is in the ring, and sleeps one tick (10 ms) only when the ring is empty. Decode therefore starts within about a tick of the audio of the block that triggers it.

Each block is dated by its audio: the soft clock minus the samples still queued behind it. When a decode runs past the boundary, the queued tail of audio still belongs to the slot it was captured in, and the next slot's waterfall starts on its own audio. The overrun shows in the SLOT line's `left` field, and BDRY's `g` stays at its usual count (**Slot lines**).

Because the ring rejects new samples when it is full, the oldest queued audio is dated late by the size of the gap after a drop. Such a slot is not clean (**The clock's sync step**).

A 15 s slot is 93.75 blocks, so the place where a slot's first block falls cycles through four positions 40 ms apart, and the decode's margin moves with it.

### The clock's sync step

A decoded slot can step the soft clock. The step is the negated median start time of the slot's decodes. It is taken only when the slot has at least four decodes and the median is more than 0.3 s from zero, and it is capped at 320 ms either way.

Only a clean slot steps the clock. A slot is clean when exactly one boundary was crossed into it, the slot before it was whole to within one block, and the ingest ring dropped nothing from the start of that slot to this decode. A clock set or a step cuts a slot short, so the slot after one is not used.

### Slot lines

The main board reports every slot on its console, which is the serial output of its PROG port. A channel that is not the station's adds its mode after the line's name, as in `SLOT/FT4` and `BDRY/FT4`, and its band too when it is on another band (**Channels**).

**None of SLOT, BDRY, HEARD, SKIP, BUSY or PAUSED is a Port A log line.** Two to four of them a slot took a tenth of the sidekick's event ring from the decodes it is there for ([sidekick.md](sidekick.md), **Port A**).

**SLOT: one decoded slot.** The decode task writes it after the slot is marked done:

`SLOT <idx> c<candidates> m<messages> t<to us> dec<ms> left<ms> y<ms> u<units>p<searches>[!] b<core 0 %>/<core 1 %>`

| Field | Meaning |
| --- | --- |
| `c`, `m`, `t` | Candidates found, messages decoded, and messages addressed to the station. |
| `dec` | Search plus decode, in ms. It is read from `esp_timer` before the line is written, so a clock step in the same slot does not add to it. |
| `left` | The soft clock's time until the slot boundary when decode returns, in ms; negative if decode ran past it. |
| `y` | The slot's sync step in ms, 0 if none. |
| `u`, `p` | The units of work the slot counted, and the searches it ran (**The work budget**, below). |
| `!` | Present when the budget cut the slot short. |
| `b` | Each core's busy percent over this decode, core 0 then core 1. 100 means that core's idle task did not run. |

Three details matter when reading the line:

- `left` is read after the slot's clock step, so a line with `y320` reads `left` 320 ms lower than the decode's real margin.
- A line longer than 64 characters is written without `y`, so the line keeps a shape the tools that parse it expect.
- The busy percent comes from the FreeRTOS run-time counter, which `esp_timer` clocks at 1 µs and which is the same counter on both cores.

The decode writes no console line for each decoded message. At the console's speed such lines would sit inside the time `dec` measures. Likewise, raising `CONFIG_LOG_MAXIMUM_LEVEL` to see more is not a way to study a slow decode: it compiles in every `ESP_LOGD`, and that logging starves the decode by itself.

**BDRY: one slot boundary.** The capture task writes it:

`BDRY <idx> g<blocks> lost<samples> drop<samples> mon<us> fe<us>`

| Field | Meaning |
| --- | --- |
| `g` | Blocks captured after the decode reset, which follows the trigger: about 10 with the trigger at 83 blocks, and 14 at 79. |
| `lost` | Samples the slot came up short of a whole slot, which is 90,000 samples for FT8 at 6 kHz. |
| `drop` | Samples the ingest ring could not hold. |
| `mon` | The slot's `monitor_process()` time in µs, timed in place. It is the capture path's cost per channel ([epic u8mc](../roadmap/several-channels.md), **A channel, and its sources**). |
| `fe` | The I/Q path's time in µs since the last boundary, the 24-bit-to-float conversion included (**I/Q front end**, below). It is reported on the station's channel. |

`fe` is summed on the ingest task, which runs ahead of the capture task by the ring's depth. One slot's figure can therefore hold audio of the slot before or after. A mean over slots is right; a single slot's figure is not.

**HEARD: the heard ring's cost.** Each applied slot that has decodes also prints `HEARD <idx> n<decodes> us<µs>`, with `/FT4` after the name for an FT4 slot. The time is what the main loop spent adding the decodes to the heard ring ([memory.md](memory.md), **Who owns the large pieces**).

**SKIP, BUSY and PAUSED: a slot not decoded.** `SKIP <idx>` means the station's transmission overlapped the slot, `BUSY <idx>` that the decode before it still held the other waterfall, and `PAUSED <idx>` that decoding is off. For the station's channel alone, the main board also sends Port A's `UNDECODED` event. The sidekick serves it as `"d":9` with `si`, `sl` and `why`, where `why` is 1 to 3 in the order above, and the page's clock cue reads it ([webapp_decodes.md](webapp_decodes.md), **The clock cue**).

A transmitted slot is remembered by its index, for each channel. The flag `was_txing` clears about 10 ms after the tones end. In FT8 the tones end 13.14 s into the slot (**Deaf by overlap**), which is before the trigger, so the remembered index is what the skip checks.

**STALL: a hole in the source's audio.** This line diagnoses a slot whose audio came up short with nothing dropped. At the station channel's boundary, if the longest wait between reads that returned samples was over 50 ms, the main board sends, as a Port A log line:

`STALL <idx> gap<ms> empty<n> at<ms>`

`gap` is that longest wait, `empty` the reads that returned nothing meanwhile, and `at` when in the slot the wait ended. A stalled ingest task shows the wait with no empty reads. A source that sent nothing shows the empty reads, each up to the read's 200 ms timeout. A run's first slot sends no STALL: the pipeline restarted inside it, after a radio's restart or a change of the channels listened to, so its wait is the source coming up and not a hole.

**AUTOSEQ: the sequencer's state.** Lines tagged `AUTOSEQ` name autoseq's state (`calling`, `replying`, `report`, `roger`, `rogers`, `signoff`, or `idle`) and its next message (`tx1` to `tx6`).

**Recording the lines for the decode bench.** `tools/p4_console.py` records the console from the PROG port, one JSON row a line with the time it was read. `tools/decode_bench/score_events.py --console` scores that file beside an `/api/events` log. The corpora recorded before 2026-11-19 hold these lines as `d` 0 events in the events log, and score without `--console`.

### Measured on the air

These runs were made with the trigger at 79 blocks, so their margins are against a 2.36 s guard.

| What, on 15 m | Result |
| --- | --- |
| Mean `dec` plus `left`, before blocks were dated by their audio | 2.31 s |
| The same, with dated blocks paced to a 160 ms grid | 2.04 s |
| The same over the next 35 slots, with pacing removed | 2.28 s |
| The margin across the four block positions, on that run | 2.2 to 2.37 s |
| A slot with few messages (**Subtraction**, **Measured: on the P4**) | decodes in about 2.1 to 2.3 s |

A decode on a quiet band could therefore end up to about 0.1 s past the boundary. With blocks dated by their audio that cost the next slot nothing: `lost` was 720 at most and `drop` 0.

With FT4 beside FT8 on 20 m, two holes that STALL reports came in 12 minutes, of 1.72 s and 0.28 s (2026-11-07). None came in an hour of FT8 alone, and none in the hour both modes decoded on 20 m that evening. The cause is not known yet.

### Why not

- **The slot boundary taken from the clock when a block is processed.** On 15 m (2026-10-05) a decode that ran past the boundary then started the next waterfall about 2 s early. Decode times alternated between about −0.4 s and +1.7 s, the early slot's decode overran in turn, and syncing from both stepped the clock +320 and then −320 ms on alternate slots.
- **Pacing blocks to a 160 ms grid.** Once blocks were dated by their audio, pacing held each block back by up to a grid step, and that lag came off the guard: about 0.27 s on 15 m, as the table above shows.

**In the code**

| What | Where |
| --- | --- |
| The capture loop, and where the ingest task is created | `ft8_audio_pipeline_run()`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| The trigger, in blocks | `decode_trigger_blocks()`, `components/decode_pipeline/decode_budget.c`; `DECODE_TRIGGER_FT8`, `components/decode_pipeline/include/decode_limits.h` |
| Candidate search | `ftx_find_candidates()`, called from `decode_core_search()`, `components/decode_pipeline/decode_core.c` |
| The FFT as audio arrives | `monitor_process()`, `components/ft8_lib/common/monitor.c` |
| The ingest ring and its task | `kIngestRingSamples`, `audio_ingest_task()`, `ft8_audio_pipeline.cpp` |
| Dating a block by its audio | `ft8_block_slot_idx()`, `components/ft8_audio_pipeline/ft8_slot_deficit.c` |
| The sync step | `decode_sync_step_ms()`, `components/decode_pipeline/include/decode_sync.h` |
| The SLOT line | `log_slot_summary()`, `components/decode_pipeline/decode_pipeline.cpp` |
| The run-time counter behind `b` | `CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS`, `poe_p4/sdkconfig.defaults` |
| The BDRY and STALL lines | `channel_block()`, `ft8_audio_pipeline.cpp` |
| SKIP, BUSY, PAUSED and the `UNDECODED` event | `slot_undecoded()`, `ft8_audio_pipeline.cpp` |
| The HEARD line | `apply_slot_result()`, `decode_pipeline.cpp` |
| The transmitted slot, for each channel | `ft8_tx_slot_is_tx()`, `components/ft8_audio_pipeline/ft8_tx_slot.cpp`; `was_txing`, `components/decode_tx_state/include/decode_tx_state.h` |

## The work budget

Each slot's decode is counted in units and stops before it would spend more than its budget. This section covers what a unit is, where a decode stops, what each budget costs in messages, and how several channels share one budget. One function, `decode_budget_units()`, gives a slot its budget when the slot does not carry a share.

Because the count depends on the waterfall alone, the decode stops at the same place on every machine, and the host replays the P4's decode exactly.

### Units

An LDPC iteration is one unit. Our fork of `ft8_lib` reports how many each candidate ran ([ft8_lib.md](ft8_lib.md)). A search costs `DECODE_COST_SEARCH` units, and a candidate tried costs `DECODE_COST_CANDIDATE` beside its iterations.

Iterations are the cost that varies. A candidate that fails runs all 25, and one that decodes stops early, which is why a quiet slot costs more than a busy one.

With no budget, a slot on the two corpora counts 4,939 to 7,580 units, and the in-tree empty slot counts 6,770 (`python3 tools/decode_recall/budget.py --units`).

### Where it stops

The first search always runs. Before each candidate, the decode reserves that candidate's worst case, which is the candidate's cost plus every iteration. When there is no room for it, the slot takes no more candidates and no more searches, and is marked cut.

Candidates come from the search in score order, so a cut drops the weakest, including the weakest of the first search. That matters on a quiet band, where the first search alone is what overran.

The wall clock is the backstop: a negative `left` on the SLOT line means the costs are wrong.

### The costs, measured on the P4

The costs of a search and of a candidate were fitted on the P4. The device bench, `decode_bench` (**Measured (2026-09-23/24)**), prints each slot's searches, candidates tried and iterations beside its times. On its five slots at t2/f2, built at `-O2` with the waterfall in PSRAM (2026-11-06):

| What | Result |
| --- | --- |
| Decode | 159 ms plus 0.290 ms an iteration, within 9 ms on every slot |
| A search | 107 ms, about 370 iterations, which is the value of `DECODE_COST_SEARCH` |
| An empty slot, by the fit | 2,119 ms, against 2,152 ms on the air (15 m, 2026-10-05) |
| 6,000 units, by the fit | about 1.9 s of the 2.36 s guard |

A candidate's cost could not be separated from its iterations, because every slot tried 256. `DECODE_COST_CANDIDATE` is therefore 0, and the 159 ms is part of the margin.

### What a budget costs in recall

On the corpora, with the trigger at 79 blocks, a budget of 6,000 units cost nothing (`budget.py`). With no budget the two corpora decode 285 of 428 and 699 of 1,041 messages.

| Budget | Slots cut, of 62 | Messages lost against no budget |
| --- | --- | --- |
| 6,000 | 25 | none |
| 5,700 | 38 | none |
| 5,500 | | 1 on the busy set |
| 5,000 | | 3 on the busy set, 1 in-tree |

The recall harness scores the firmware's budget. `test_budget.py` holds that an ample budget changes nothing, and that a tight one stops the slot without changing what came before.

**On the air it cost 2 messages in 2,781.** An HL2 captured beside the P4 (2026-11-06: an hour of 12 m, 20 minutes of 20 m), and the captures were decoded on the host with no budget and with the P4's. Nothing was lost on 12 m, where the budget cut every slot. On 20 m 2 messages at −6 dB were lost, in second searches the budget stopped ([the corpus's README](../../tools/decode_bench/corpus/hl2-capture-2026-11-06/README.md); [hl2.md](hl2.md), **A capture beside the P4**). An hour on 12 m had no slot past the guard, and the least `left` was 298 ms.

**At 10,800 units the captures decode what 6,000 did, and what no budget does:** 827 messages on 12 m and 1,954 on 20 m each way, with no slot cut (`capture_ab.py --budget-units`, 2026-11-07).

### Two workers, and the budgets

The second worker, the helper (**Channels**, below), lets one slot carry 10,800 units, 1.8 times one worker's 6,000. Measured on `decode_bench` (2026-11-07, P4 rev 1.3, 360 MHz, `-O2`, PSRAM):

| What | One worker | Two workers |
| --- | --- | --- |
| A unit | 311 µs | 212 µs |
| A slot's search plus decode | 1,586 to 1,900 ms | 1,084 to 1,276 ms |

Every two-worker slot listed what its one-worker twin did. The fit is `test_apps/decode_bench/tools/fit_units.py` over the bench's `today`, `full` and `full3` rows and their `_2w` twins, which span 4,968 to 7,874 units. It puts 10,800 units at 2,306 ms and fills the 79-block guard at 11,053 units, more than any slot on the corpora counts (**Units**).

On the air a unit costs more than on the bench. The bench runs its helper on a free core, while on the air the helper shares core 0 with USB, ingest and the front ends. The SLOT lines of 2026-11-07, which count the hand-off and the SLOT line too, read 0.221 ms a unit for FT8 alone and 0.243 ms beside FT4.

That gain in speed was spent on a later start, not on more units (**Decoding later in the slot**). Each budget is what its start leaves at the on-air rate, with about 100 ms to spare: 7,300 units for FT8 alone and 6,500 beside FT4 (`decode_limits.h`).

Two results support those figures. The first build of the later start budgeted at 0.20 ms a unit, 7,800 units for FT8 alone; a 40 m slot of 7,501 units ended 64 ms before its boundary, so a slot of 7,800 would have met it. And at 83 blocks the corpora and both captures decode the same at 6,000 units as at 7,800.

### A shared budget

Channels on more than one stream, or two channels of one mode, share one budget evenly. That covers an HL2's two bands and a QMX's two FT8 channels. Their slots end together, so each would otherwise take the time the other was budgeted. One channel alone, and FT8 with FT4 beside it on one stream, keep the budgets above. The on-air figures in the rest of this section are an HL2's, except where a QMX is named.

When a budget is shared, 22,000 units for each 15 s cycle are split evenly between the plan's channels, whatever their band or mode. An FT4 channel's share is spread over its two periods. A channel takes no more than its mode alone would, 7,300 for FT8 and 7,000 a period for FT4, and what it leaves goes to the others.

| The plan | Units for each FT8 slot | Units for each FT4 period |
| --- | --- | --- |
| Two FT8 channels | 7,300 | |
| FT8 and FT4 on one band, FT8 on another | 7,300 | 3,700 |
| FT8 and FT4 on each of two bands | 5,500 | 2,750 |

**Depth is what a channel added costs,** never a channel: no band or mode is ranked ([several-channels.md](../roadmap/several-channels.md), **Decided**).

**A channel whose share would fall under its mode's floor is refused,** from the plan's end, and the console says so. FT8's floor, `DECODE_SHARE_FLOOR_FT8`, is 1,500 units, the least budget that has been scored. FT4's, `DECODE_SHARE_FLOOR_FT4`, is 500 and was chosen, not measured. With four channels at most, 22,000 units never reach a floor, so the refusal is held by the host test alone.

A slot carries its share with it, so the host replays a shared budget too. `tools/decode_recall/test_budget.py` runs four channels' shares among its budgets.

**Sharing channels start as a channel alone does, and may finish after the boundary.** Each is triggered at its mode's block, 83 for FT8 and 120 for FT4, and not at the earlier block FT4 uses beside FT8. They are decoded first come, first served. Channels due together are handed over in an order that turns by one every 15 s, so none is always last.

### The channel a reply waits on goes first

Among sharing channels, one decode is urgent: the one on the channel the station's next transmission goes out on, whether that is a CQ or a QSO's next message. The main loop works that channel out on each pass from autoseq's next message, and the decode task asks `decode_order_pick()` which waiting slot to take.

The reply's slot is taken ahead of any that arrived before it. No other channel's slot is started in the second before the reply channel's trigger or in the 300 ms after it. The reason is that a decode once started runs to its end, and FT4's slot comes due 20 ms before FT8's on the same receiver. A slot that never comes, because the station transmitted in it, releases the others when the 300 ms is up.

With no transmission queued, slots are decoded in the order they came. A run whose channels do not share a budget is never reordered.

**The reply's channel spends no more than fits before the boundary:** 4,000 units of its share (`DECODE_REPLY_UNITS`), while the others keep theirs. The cap was timed on a radio with a throwaway build, firmware changed for one measurement and never committed, that treated 40 m's FT8 as waited on in every slot, the station receive only (2026-12-16, 40 m and 20 m, four channels, twenty minutes each).

| Units | Decode took | Where it ended | Found on the corpora, of 1,006 |
| --- | --- | --- | --- |
| 5,500, the full share | 1.92 s, starting 70 ms after its trigger | 0.29 s past the boundary, in 75 slots of 78 | 1,005 |
| 4,200 | 1.37 s | a median 0.27 s before it in all 80 slots, 25 ms at the least | 990 |
| 4,000 | 1.28 s | a median 0.35 s before it in all 82 slots, 0.23 s at the least | 985 |

With the reply's channel first, the other FT8 channel ends about 3.4 s after its boundary, and FT4's periods are late about half the time.

**Unproven on a radio:** while two receivers stream, the station transmits nothing ([hl2.md](hl2.md), **Safety**, 12), so no reply is waited on there and the rule has run only in its host test.

**Not yet built:** the rest of the order (epic [u8mc](../roadmap/several-channels.md), **The scheduler**). It would decode the candidates near the partner's tone first, which would let the cap rise.

### What fewer units cost, on recordings

**FT8, on the corpora** (`tools/decode_recall/budget.py`, 2026-12-15). With no budget the two corpora hold 1,006 messages with the trigger at 83 blocks.

| Units | Messages found |
| --- | --- |
| 7,300 and 6,500 | 1,006 |
| 5,500 | 1,005 |
| 4,500 | 995 |
| 3,650 | 983 |
| 3,000 | 982 |
| 2,500 | 981 |
| 2,000 | 979 |
| 1,500 | 976, which is 97.0% |

The first search holds nearly everything. From 4,500 units down every slot is cut, and a third of the budget still finds 97%.

**FT4, on the 20 m recordings** (2026-12-19). The recordings are the 2026-11-02 QMX corpus's, which **FT4**, **Measured: recall, cost and on the air** describes. The command is `python3 tools/decode_bench/score_ft4_edge.py <20 m dir> --ours --budget-units <n> --trigger-blocks 120`.

| Units | Messages the firmware's decode finds |
| --- | --- |
| No budget, and FT4's 7,000 | 742 |
| 3,650, 2,750, 1,800 and 900 | 734 |
| 500, the floor | 730 |

2,750 is FT4's share of four channels. The 8 messages lost come from the second search, and every period is cut from 3,650 down. A shared budget therefore costs FT4 about one message in a hundred on a band like this. A busy FT4 band, such as a contest, is not measured (**FT4**, **Its start and budget**).

### On the air: two bands from one HL2

These runs were on 40 m and 80 m from one HL2 (2026-12-15 and -16, after dark, a 40 m end-fed antenna). An agent recorded the console lines, and the station was receive only.

| Run | Slots | Decode time | A unit | Notes |
| --- | --- | --- | --- | --- |
| Two FT8 channels at 7,300 units, an hour | 241 each | 2.1 to 2.3 s | 0.33 ms | 17.2 and 4.1 messages a slot; core 1 only 61% busy |
| The same with decodes run ahead, ten minutes | | 1.6 to 1.8 s | 0.25 ms | core 1 at 94 to 97% |
| FT8 and FT4 on both bands at 5,500 and 2,750, an hour | 238 FT8 slots and 475 FT4 periods on each band | FT8 1.7 to 1.9 s, FT4 0.8 s | 0.30 to 0.34 ms | the four take 6.8 s of each 15 s |

In the first run no packet was lost of 2.39 million and no slot was skipped. Core 1 was idle for part of each decode because the decode task waited on a helper, and two receivers leave the helper little of core 0. The second run is the same channels with decodes run ahead (**Channels**, below).

In the four-channel hour no packet was lost of 2.36 million, and no slot was skipped, stalled or dropped. An FT8 channel's decodes came a median 1.6 to 2.6 s after its boundary, and 3.6 s at the latest. FT4's were on time in 416 periods of 475. 40 m's FT8 found 15.9 messages a slot at 5,500 units, against 15.5 over the ten minutes before at up to 7,300, the band's change included. FT4 had almost nothing to hear, 0.2 messages a period on 40 m and none on 80 m, so this run measures FT4's cost and not its recall.

An hour of 40 m with 30 m, four channels, read the same: 239 slots and 479 periods on each band, 17.0 and 4.0 FT8 messages a slot, and nothing lost or skipped, with 40 m heard through 30 m's low-pass filter. Moving the second receiver from 30 m back to 80 m retuned it with the stream running.

The four front ends took 5.0 s of core 0 in each 15 s. Two channels took 2.5 s on two receivers and 2.4 s on one.

### On the air: two FT8 channels on a QMX

On a QMX with two FT8 channels (40 m, 2026-12-21, the second one quiet), each decode took about 1.35 to 1.6 s at 7,300 units, and the later one finished up to 1.6 s past the boundary. With FT4 beside them, FT8 took 1.5 to 1.8 s and FT4 0.9 s at 3,700 units, the last finishing up to 2.6 s past the boundary.

### A third of the budget, tried and not kept

A throwaway build shared 7,300 units, not 22,000, so FT8 had about 1,810 units and FT4 about 890 a period (2026-12-16, 06:30 to 07:30 CST, 40 m and 20 m, 239 slots and 478 periods on each band).

- FT8 decoded in 0.64 to 0.71 s and FT4 in 0.28 s. Nothing was lost of 2.39 million packets, and nothing was skipped.
- The FT8 channel first in line ended a median 0.34 to 0.40 s before the boundary.
- The FT8 channel second in line ended after the boundary, by 0.28 s as a rule and 0.34 s at the worst. Each band was therefore late in half its slots, 114 and 118 of 239, and one of the two was late in nearly every slot.
- FT4 was late in 4 periods of 956.
- 40 m found 18.9 messages a slot and 20 m 10.2, with 1.4 an FT4 period on 20 m. That was the first FT4 heard at a shared budget, and it was scored against nothing.

**So fewer units alone do not put four channels before the boundary, and the order does:** at this depth whichever channel is decoded first is done about a second early.

### Four channels on three receivers and on four

These runs were measured before either arrangement was built (2026-12-19, 14:03 to 16:50 UTC). Three receivers are built ([hl2.md](hl2.md), **Receive**). The fourth is **not yet built: row [zykw](../roadmap/several-channels.md#zykw)**, the row that would give an HL2 a fourth receiver.

The builds were throwaway builds of `cfd59a3` with transmit compiled out, so the station was receive only. They raised the limit to four receivers, and gave a band's FT8 and FT4 a receiver each where the two are too far apart for one. There were six runs of 20 minutes at the shipped shares, 5,500 and 2,750 units. An agent recorded the console lines, and `tools/decode_bench/score_slots.py` scored them over a window starting 75 s after each change.

No packet was lost in any run, of 1.09 to 1.48 million each. Three receivers send 960 packets a second and four send 1,263.

**The front ends' time follows the channels, not the receivers.** What a receiver adds is its packets, on core 0.

| Four channels on | Front ends, of each 15 s |
| --- | --- |
| Two receivers | 5.0 s |
| Three receivers | 5.0 s |
| Four receivers | 5.2 s |

**Three receivers decode every period as built.** 20 m had both modes on one receiver, and 10 m's FT8 and FT4 had one each, for 77 slots and 154 periods a channel. Core 0 was 96 to 97% busy. 20 m's FT8 found 19.6 messages a slot in 2.24 s, ending a median 2.9 s after its boundary and 4.5 s at the latest. FT4 took 0.88 to 0.94 s. 10 m had nothing to hear.

**Four receivers on one core's front ends do not hold.** The runs were 15 m and 10 m with both modes, then 20 m and 15 m with a receiver for every channel. Core 0 was 98 to 99% busy and core 1 only 57 to 67%, because decode's helper on core 0 got no time, as happened past four channels on 2026-12-16 ([several-channels.md](../roadmap/several-channels.md), **Open**). FT8 took 2.9 to 3.4 s, with 20 m's ending a median 5.1 s after its boundary and 8.1 s at the latest, and FT4 took 1.4 to 1.6 s. 3 FT4 periods of 308 and 2 of 316 were dropped as busy. On 15 m and 10 m two channels ran short of their share in half their slots.

**With the upper half of the receivers' front ends on a task on core 1, four receivers decode every period.** Core 0 fell to 93 to 95% busy and core 1 rose to 89 to 100%. The front ends took 3.0 s by the reader's clock and 2.5 s on core 1. On 20 m and 15 m, both modes, a receiver each (79 slots and 159 periods a channel), every channel ran at its full share:

| Channel | Messages | Decode time | Same channels unsplit, half an hour later |
| --- | --- | --- | --- |
| 20 m FT8 | 26.1 a slot | 2.51 s | 24.5 |
| 15 m FT8 | 6.2 a slot | 2.22 s | 6.6 |
| FT4, with 20 m's messages | 6.8 a period | 1.09 to 1.15 s | 6.9 |

20 m's FT8 ended a median 3.5 s after its boundary and 5.5 s at the latest. 15 m and 10 m read the same, with one task-watchdog warning in the 20 minutes, core 1's idle task starved, and no restart.

On three receivers the split changes little: 20 m's FT8 took 2.14 s against 2.24 s, and ended a median 2.5 s after its boundary against 2.9 s. On two receivers it is a small loss (2026-12-16; [several-channels.md](../roadmap/several-channels.md), **Open**).

**So four receivers need the split and three do not, and both show their decodes late.** An FT8 channel's decodes come a median 3 to 5 s after its boundary, against 1.6 to 2.6 s with two receivers. Three more things qualify these runs:

- No transmission was queued, so the order that decodes a reply's channel first did not run.
- A second receiver on a band whose pair fits one receiver buys nothing and costs 300 packets a second.
- 10 m and 15 m's FT4 had almost nothing to hear in any run, so these runs measure FT4's cost and not its recall.

The recordings, the scorer's windows and the builds' patches are the maintainer's `micro-ft8-bench/2026-12-19-four-channels-receivers/`.

### What one P4 carries

One P4 carries two HL2 bands, with FT8 and FT4 on each, at three quarters of FT8's depth. The corpora price that depth at one message in a thousand, and the later channels are shown a few seconds late.

The 22,000 units were sized before decodes ran ahead, at 0.48 ms a unit. At 0.31 ms there is room for more. More would buy almost no decodes and would finish later, so the figure stays.

**In the code**

| What | Where |
| --- | --- |
| A slot's budget by mode | `decode_budget_units()`, `components/decode_pipeline/decode_budget.c` |
| The budgets and the costs | `DECODE_BUDGET_UNITS`, `DECODE_COST_SEARCH`, `DECODE_COST_CANDIDATE`, `components/decode_pipeline/include/decode_limits.h` |
| Iterations a candidate ran | `ftx_decode_status_t.ldpc_iterations` |
| Reserving a candidate's worst case | `decode_core_afford()`, `components/decode_pipeline/decode_core.c` |
| Whether a plan shares, and each channel's share | `decode_plan_shared()`, `decode_plan_shares()`, `components/decode_pipeline/include/decode_budget.h` |
| The shared total and the floors | `DECODE_SHARED_UNITS`, `DECODE_SHARE_FLOOR_FT8`, `DECODE_SHARE_FLOOR_FT4`, `decode_limits.h` |
| Working out a run's shares | `decode_audio_task()`, `poe_p4/main/main.cpp` |
| The share a slot carries | `ft8_slot_t.budget_units`, `components/ft8_audio_pipeline/include/ft8_audio_pipeline.h` |
| The turning order of channels due together | `ft8_audio_pipeline_run()`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| Taking the reply's slot first | `decode_order_pick()`, `decode_order_due_ms()`, `decode_budget.h`; the decode task, `ft8_audio_pipeline.cpp` |
| Which channel a reply waits on | `reply_channel_tick()`, `main.cpp` |
| The reply's cap | `DECODE_REPLY_UNITS`, `decode_order_reply_units()`, `decode_budget.h` |
| The host test of sharing and of the order | `host_test_decode_budget` |
| Scoring budgets on the corpora and the captures | `tools/decode_recall/budget.py`, `tools/decode_recall/test_budget.py`, `tools/decode_bench/capture_ab.py` |

## Channels

The main board receives and decodes several **channels** at once ([epic u8mc](../roadmap/several-channels.md)). A channel is the samples of one mode at one frequency, and each channel has separate capture state and decode state. This section follows a channel from the station's settings to a decoded slot: which channels are listened to, how a radio places them, what each channel keeps for itself, and how one decode is shared between two cores.

The image holds four channels, `RX_MAX_CHANNELS`. From an HL2 that can be FT8 and FT4 on each of two bands, one channel on each of three bands, or any four that its three receivers hold ([hl2.md](hl2.md), **Receive**). From a QMX it is any that fit its window ([radio.md](radio.md), **The QMX's receive output**). Every channel decodes at t2/f2, and the chosen radio's source feeds them all (**The source and its placement**, below).

### The station's channel

One of the channels on the radio's band is the station's channel. It is FT8 on the band's standard dial where the station listens there, and otherwise the first channel of the plan (maintainer, 2026-12-21).

The choice follows from the clock. The clock's step needs decodes, so a quiet second FT8 frequency listed below the standard one must not be the station's channel: it would hold the step.

The station's mode, `g_protocol`, is this channel's mode. From either radio, an FT4 channel can run beside an FT8 one (**FT4**, below).

### Which channels

The station listens to the channels in one setting, `channels`. One function, `station_plan()`, turns a band's channels into a plan: the dial the radio is set to, and the channels heard there (maintainer, 2026-11-21).

**The list.** The setting is a list such as `FT8@14074 FT4@14080 FT8@28074`. Each entry is a mode and its dial in kHz, and the band of the first entry is the radio's band. The operator builds the list in the web app's radio drawer ([webapp_operate.md](webapp_operate.md), **Band and frequency**). The main board keeps the list itself, in the order it is written: the radio's band first, then the other bands in band order, and on each band FT8 before FT4.

A band can have several channels of one mode, and each is a separate channel. Two channels of one mode nearer than 3 kHz are refused, because they would decode the same stations twice: "Two FT8 channels on 20m are at least 3 kHz apart".

**What one band can hold.** To place a pair, `station_plan()` asks the radio's source, through its `place` operation (**The source and its placement**, below).

- **FT8 alone.** The station's channel is FT8, at FT8's dial.
- **FT4 alone**, on any band, 15 m and 10 m included. The station's channel is FT4, and the radio's dial is FT4's. FT4 is then channel 0 at the dial's place in the I/Q, and no second front end runs.
- **Both.** FT8's channel is the station's, and FT4's is beside it wherever the radio places the pair. A QMX places it where its window holds both, which is every band but 15 m and 10 m.
- **Both, on an HL2.** An HL2 places the pair on every band: on one receiver where that holds both, and on a receiver each on 15 m and 10 m, while the list leaves it the receivers ([hl2.md](hl2.md), **Receive**).
- **A second FT8 channel** sits beside the others the same way. On a QMX the radio's dial moves to where it hears them all ([radio.md](radio.md), **The QMX's receive output**).

**A list the radio does not place.** A settings write (`CONFIG`) refuses it. The refusal names the first channel that does not fit beside those before it, by its dial, and gives the source's reason. A list can also have been saved before the radio was changed. If the radio in use does not place it, the list is cut to the channels before the first one refused.

**The plan, on every pass.** The main loop works the plan out on each pass, as a list of channels, each a dial and a mode, with FT8's first where both are heard. The radio's VFO goes to the plan's dial.

A run of the pipeline ends when the plan changes, as it does on a change of radio, and the next run starts with the channels wanted then. One kind of change keeps its run: a plan on one band that only moved whole, with its channels as far apart as before, such as a band change with FT8 alone. The radio follows the dial, and nothing in a run is placed by the dial itself.

### Other bands

The plan is the channels of the radio's band, then the channels of each other band in the list, in band order. It is cut to `RX_MAX_CHANNELS`, and to what the radio's source places.

**No band is ranked.** The radio's band is first because the radio's dial is there, and nothing else follows from the order. Which channel steps the clock is a separate choice (**The station's channel**, above).

A settings write refuses a list that makes more channels than the image holds: "that is 5 channels, and the station decodes 4 at once". A list that the radio cannot carry is refused as **Which channels** describes. A QMX hears one band. An HL2 hears as many bands as it has receivers.

**A channel on another band is listened to like one on the radio's band:**

- The console names it by its band, as in `SLOT/FT8-80m` and `BDRY/FT4-80m`.
- Its decodes go to the web app with the dial they were heard on, and with what the log knows of the sender on that band.
- Its decodes reach autoseq, so a station there is replied to on that band ([autoseq.md](autoseq.md), **The station's channels**).
- The transmit trigger's marks and a transmission's deaf slot belong to each channel, named by its place in the plan (**Deaf by overlap**, below). A channel on another band therefore skips the slot the station transmitted in, and its marks release only a transmission on that channel.

**A transmission waits for the previous slot of its channel, and for nothing else.** A decode in progress on the station's channel holds only a transmission on the station's channel. The reason is the decode order: a reply on another channel has that channel decoded first and the station's after it, which with four channels ends past the boundary. When the station's decode held every transmission, a reply on 20 m beside 40 m keyed 3 s late (on the air, 2026-12-17).

### The source and its placement

A radio's receive side is a table of operations, `rx_source_ops_t`, beside the table for its transmit side, `radio_control_ops_t`. The table has `place`, `ready` and `set_placement`, and the three operations the pipeline calls: `read`, `should_stop` and `take_frontend_us`.

**`place` is given the plan, and places it or refuses it.** A placement gives three things for each channel: the stream it is on, where that stream's 0 Hz sits, and the channel's centre in the stream. The stream's place plus the centre is always the channel's dial plus 1,500 Hz. A refusal says which channel did not fit, and why, in words the web app can show.

`place` is a pure function for each radio, host-tested with the pairs and refusals the radios have:

- **A QMX** has every channel on its one I/Q stream. The stream's LO follows the radio's dial (**I/Q front end**, **The channel**), and the placement chooses that dial (`radio_dial_hz`).
- **An HL2** has each channel on one of its receivers. A receiver's NCO, its numerically controlled oscillator, sits on its first channel's dial, or midway between its channels ([hl2.md](hl2.md), **Receive**).

**A placement names each channel's stream.** A QMX has one stream and an HL2 has one for each receiver, so putting channels on another receiver changes no interface (epic [u8mc](../roadmap/several-channels.md)).

**From a plan to a pipeline run.** The task that runs the pipeline, `decode_audio_task()`, is the capture task. Before each run it does three things, whatever the radio:

1. It takes the chosen radio's source.
2. It has the source place the plan, and hands the placement back to the source.
3. It builds one pipeline config from the list. Channel `c` of the config is the `c`th channel of the plan, and the station's channel is marked.

Each channel's dial goes into the config as an offset from the radio's dial, because the radio's dial is what a decode's frequency is counted from (`dial_history`).

Each radio's transport keeps one front end for each channel placed, and sets them all up together from the placement's centres.

**The settings ask the same `place`** whether a list fits, for the radio being chosen as well as for the one in use, and take the refusal's wording from it. The simulator links the same two placement functions.

A plan with no dial, which is a band with no frequency set, decodes FT8 wherever the radio is tuned.

### One source, its channels

A pipeline run is one call of `ft8_audio_pipeline_run()`, and it reads one source. Each `read` fills every channel's buffer with the same count of samples, from one read of the radio. The ingest task writes each buffer into that channel's ring. The capture task drains every ring in turn, and sleeps one tick only when all are empty.

A run is built for one set of channels, the plan's, and ends when the plan changes, except when a one-band plan moved whole (**Which channels**, above).

### What is a channel's own

The pipeline config lists a source's channels. Each entry, an `ft8_audio_channel_config_t`, holds the channel's index, its mode, the waterfall's subdivisions, its dial against the radio's, and whether it is the station's.

**Capture keeps, for each channel:** the monitor and its waterfall, the FFT plan, the window, the frame and the FFT scratch, the ingest ring, the AGC and the block gains, the activity batch, and where the channel is in its slot.

**Decode keeps, for each channel:** the slot's decode in progress, the list it builds, and a one-slot hand-off to the main loop.

Where each buffer lives is in [memory.md](memory.md), **A channel's buffers**.

**Timing comes from the channel's mode:** the slot length, the decode trigger, the SLOT line's `left`, and each decode's time on the air. Nothing in capture or decode reads `g_protocol`.

**The callsign hash table is shared by every channel.** A message can carry a call as a hash, and the table turns the hash back into the call. The station's channel alone ages the table, once each 15 s whatever its mode. A hashed call therefore lives as long when the station listens to FT4 alone.

**Only the station's channel steps the clock, and only in FT8** ([time.md](time.md)). When the station listens to FT4 alone, decodes do not step the clock, because the clock snaps to FT8's 15 s slots.

**The transmit trigger waits on each channel separately.** Each channel marks its slots applied, by its place in the plan. A queue entry waits on the channel it goes out on, counted in that channel's slots. The station's channel alone sets the decode-in-progress flag ([autoseq.md](autoseq.md), **The slot cycle**).

The marks start again with each run, because a new run's channels are different channels. The first transmission after a change of channels therefore waits for one slot of its channel.

**Decodes addressed to the station go to autoseq from any channel it listens to.** Each goes with its channel, which is the dial it was heard on and its mode ([autoseq.md](autoseq.md), **The station's channels**).

### The finished slot is one value

At the trigger, capture hands decode one value, an `ft8_slot_t`. It holds the channel, its mode, its monitor, the block gains, the slot index dated by the audio, and whether the capture was clean (**The time budget**).

Decode reads nothing else of capture's. It subtracts from that waterfall, and capture takes the waterfall back once `decode_slot()` returns.

### Decode runs on its own task

Decode runs on the task `ft8_decode`, pinned to core 1 at priority 3. The capture task is on the same core at priority 4, so capture processes each block as it arrives while a decode runs ([main_board.md](main_board.md), **Tasks**).

**Each channel has two waterfalls, used in turn.** At the trigger, capture copies its monitor, queues the slot, and fills the other waterfall from the next block. The ingest ring therefore covers USB jitter and a busy core, not a decode.

The monitor copy is decode's: its waterfall, its block gains, and the constants that decode and the SNR read. The FFT state stays capture's. A waterfall goes back to capture when `decode_slot()` returns.

**A decode a whole slot long costs the next slot.** If decode has the other waterfall at the next trigger, that slot is not decoded, and `BUSY <idx>` goes out where `SKIP` and `PAUSED` do.

**A slot is marked applied after its decodes are published.** A slot handed to decode is marked by `decode_slot()`, after it publishes, and not at the boundary. The transmit trigger's order therefore holds ([autoseq.md](autoseq.md), **The slot cycle**). A pipeline run returns only once decode is done with the channel's buffers.

**What `dec` counts.** The SLOT line's `dec` includes the blocks that capture processes while the decode runs. That is the FFT's share of the core (**The time budget**): BDRY's `mon` reads about 325 ms a slot.

The decode task's second worker is the helper thread (**A decode may run ahead of the commits before it**, below).

### One decode, in steps

One file, `decode_core.c`, holds a slot's decode as a set of steps:

1. `begin` measures the SNR's noise, before any subtraction.
2. `search` finds the candidates.
3. `skip`, for each candidate, applies the retry skip (**Subtraction**) and passes over the other frequency subdivision.
4. `afford` asks the budget (**The work budget**).
5. `decode` runs LDPC, reading the waterfall and nothing else.
6. `commit` does the payload table, the unpack, the SNR and the subtraction.
7. `next_pass` starts the next search.

Steps 3 to 6 repeat for each candidate of a search. Run in candidate order, the steps are the decode that the sections below describe. The firmware's `decode_slot()` and the bench's `bench_run_slot()` both run them that way.

This file is the only copy of that loop. The recall harness, `decode_bench` and the firmware run the same file, so the recall floors score the P4's decode.

Four things around the steps stay the firmware's: the text dedupe, the DXpedition rewrite, the fields and flags of each list entry, and the `DEC_MAX` cap on the list.

### A decode may run ahead of the commits before it

Two workers share one search, and list exactly what the serial order lists, byte for byte. The rule that allows it is recorded in `decode_core.h`.

**The rule.** A decode reads only its candidate's tone bins, and a subtraction lowers only the decoded signal's bins (**Subtraction**, below). Each attempt therefore records how many of its search's subtractions were committed when it read the waterfall. At commit, the attempt is decoded again if a later subtraction lowered a bin within `n_tones` of its own. The retry skip uses the same rule.

The skip, the budget and the payload table are asked at commit, in candidate order, as in a serial decode. A decode that ran ahead for a candidate they refuse is discarded.

**The loop.** One function, `decode_drive_search()`, is the only copy of the loop that drives a search, and both `decode_slot()` and the bench call it. It runs the skip, the budget and every commit on the decode task, in candidate order. While the decode task decodes a candidate, a helper thread decodes the next one that is not skipped as things stand.

**The decode task never waits while there is a decode to run ahead.** When the candidate it has come to is the helper's, it decodes the next ones itself, up to three past it (`DECODE_AHEAD_MAX`). It also takes back a candidate that was posted to the helper and not yet begun.

The reason is the helper's core. The helper shares core 0 with the receive front end, and an HL2's two receivers leave it little. Waiting on the helper held core 1 to about 60% busy through a decode with two bands listened to (2026-12-15).

**The helper** is a pthread. ESP-IDF runs it as a FreeRTOS task pinned to core 0 at priority 1 ([main_board.md](main_board.md), **Tasks**), so the host runs the same code threaded. The count of subtractions that a decode stamps is read with acquire, and published with release after each subtraction (`decode_core.c`). If the helper cannot start, decode is serial, and the console says `DECODE helper could not start: one core`.

**Tests.** The recall harness's `--lookahead` option runs decodes ahead as more workers would. The test `tools/decode_recall/test_lookahead.py` holds two things to the serial output:

- three two-worker runs for each corpus and budget;
- a mix of channels in one run, held to each file decoded as its mode alone.

The mix is the in-tree FT8 slots interleaved with synthetic FT4 periods (`decode_recall --synth-ft4`). A file named `ft4:<path>` is decoded as FT4.

### Measured: running ahead

**What running ahead costs**, on both corpora, as a share of the decodes committed. Every run lists exactly the serial output.

| Run | Redone | Run ahead and discarded |
| --- | --- | --- |
| One candidate ahead, as two workers do | 0.0 to 0.1% | 0.5 to 0.9% |
| Three candidates ahead | 0.2 to 0.3% | 1.5 to 2.3% |
| A whole search decoded at once | 43 to 60% | — |
| Two worker threads on the host, the decode task never waiting | 0.1 to 0.2% | 1.0 to 1.2% |
| Two worker threads, FT8 and synthetic FT4 mixed | 0.1 to 0.2% | about 1% |

The first three rows are `--lookahead` runs of 2026-11-07, with no budget and with that day's budget. Committing in order therefore costs two workers about 1% more decodes. The fourth row shows that never waiting changes little when both threads are free, as on the host.

**Moving onto the shared steps changed no output** (2026-11-04). The outputs matched the copies they replaced, byte for byte: the recall decoder's under six configurations, and `decode_bench`'s host output on its five slots. The six configurations were that day's settings, one search, three searches, full subtraction without neighbours, AGC off, and a small cap.

**In the code**

| What | Where |
| --- | --- |
| How many channels the image holds | `RX_MAX_CHANNELS`, `components/protocol/include/channel_limits.h` |
| Choosing the station's channel | `station_lead_channel()`, `components/autoseq/include/station_channel.h`, host-tested |
| The station's mode | `g_protocol`, `poe_p4/main/main.cpp` |
| One band's plan | `station_plan()`, `station_channel.h`; host-tested by `host_mock/test_channel_entries.cpp` |
| The list as text, and refusing a list by its shape | `station_channels_text()`, `station_channels_refusal()`, `components/station/station.cpp`, host-tested |
| The list the main board keeps | `StationSettings::channels`, `components/station/include/station.h` |
| The radio's band, and a band's channels with FT8 first | `station_radio_band()`, `station_band_channels()`, `station.h` |
| Refusing a list the radio does not place, or the image does not hold | `channels_refusal()`, `poe_p4/main/porta_host.cpp` |
| Cutting a saved list to what the radio places | `keep_radio_bands()`, `porta_host.cpp` |
| The plan across bands, cut to the limit and the placement | `rx_plan_wanted()`, `porta_p4_rx_plan()`, `porta_host.cpp` |
| Working the plan out on each pass, and keeping a run when a plan moved whole | `rx_plan_tick()`, `main.cpp` |
| The dial the VFO is set to | `station_freq_hz()`, `porta_host.cpp` |
| The band in a channel's console name | `band_label`, `components/ft8_audio_pipeline/include/ft8_audio_pipeline.h` |
| The transmit trigger's wait on one channel | `check_slot_boundary()`, `poe_p4/main/tx_scheduler.cpp` |
| A source's operations | `rx_source_ops_t`, `poe_p4/main/rx_source.h` |
| The transmit side's operations | `radio_control_ops_t`, `components/radio_control/include/radio_control_backend.h` |
| A placement | `RxPlacement`, `components/decode_types/include/rx_placement.h` |
| Placing a plan on a QMX | `qmx_rx_place()`, `components/radio_control/include/qmx_iq_channel.h`; host-tested by `host_mock/test_qmx_iq_channel.cpp` |
| Placing a plan on an HL2 | `hl2_rx_place()`, `components/hl2_proto/include/hl2_rx_frontend.h`; host-tested by `host_mock/test_hl2_frontend.cpp` |
| Placing the plan and building the pipeline config | `decode_audio_task()`, `main.cpp` |
| The chosen radio's source | `rx_source_active()`, `poe_p4/main/radio_select.cpp` |
| Setting up the front ends from a placement | `qmx_audio_set_placement()`, `poe_p4/main/qmx_transport.cpp`; `hl2_audio_set_placement()`, `poe_p4/main/hl2_transport.cpp` |
| A pipeline run | `ft8_audio_pipeline_run()`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| A channel's entry in the pipeline config | `ft8_audio_channel_config_t`, `ft8_audio_pipeline.h`; its mode is a `const ProtocolConfig*` |
| A channel's capture state, and its two waterfalls | `Ft8Channel`, `ChannelBuffers`, `ft8_audio_pipeline.cpp` |
| A channel's decode state | `DecodeChannel`, `components/decode_pipeline/decode_pipeline.cpp` |
| A channel's applied mark | `decode_tx_state_get_applied_idx()`, `components/decode_tx_state/include/decode_tx_state.h` |
| The decode-in-progress flag | `decode_tx_state_set_decode_in_progress()`, `decode_tx_state.h` |
| Starting the marks again at each run | `decode_tx_state_reset_channels()`, `decode_tx_state.h` |
| The finished slot | `ft8_slot_t`, `ft8_audio_pipeline.h` |
| The firmware's decode of one slot | `decode_slot()`, `decode_pipeline.cpp` |
| The steps of one decode | `decode_core_begin()` to `decode_core_next_pass()`, `components/decode_pipeline/decode_core.c` |
| The bench's decode of one slot | `bench_run_slot()`, `test_apps/decode_bench/main/bench_core.c` |
| The cap on a slot's list | `DEC_MAX`, `decode_pipeline.cpp` |
| The rule for running ahead | `components/decode_pipeline/include/decode_core.h` |
| The loop that drives a search on two workers | `decode_drive_search()`, `components/decode_pipeline/decode_workers.c` |
| The candidates the decode task runs ahead | `next_ahead()`, `DECODE_AHEAD_MAX`, `decode_workers.c` |

## FT4

The decoder runs FT4 through the same steps as FT8, in `decode_core.c`: subtraction, the retry skip and the SNR take the mode's tones and symbols from the waterfall. What differs is covered here: where an FT4 channel sits beside FT8, when its decode starts and with what budget, and how the station's transmissions deafen each channel.

On the main board, FT4 runs in one of two ways. It is the station's channel when the station listens to FT4 alone, at FT4's dial. Otherwise it is a channel beside FT8, from the same I/Q, on either radio (**Channels**, above).

On the host, `decode_recall --mode ft4` decodes a period where the firmware starts an FT4 period that decodes alone (**Its start and budget**, below).

FT4's SNR constant is derived from FT8's (**SNR**, **The method**; `decode_snr.c`).

### Where it listens beside FT8

**On a QMX**, FT4 is a second front-end instance on the same I/Q. Its centre is FT8's 13,500 Hz, plus FT4's dial, minus FT8's dial. The two dials come from the band's channels (`station_band_channels()`). That is 19,500 Hz above the LO on 20 m, and 13,000 Hz below it on 40 m ([radio.md](radio.md), **The QMX's receive output**).

The pair is refused where FT4's audio would reach past 21.0 kHz either side of the LO, or would cover the LO. That happens on 15 m and 10 m, where FT4 is 66 and 106 kHz from FT8, so FT4 is heard there alone.

Every pipeline run that has the FT4 channel sets its front end up afresh, and resets FT8's with it. The two then decimate in step, and every read gives each the same count. Without the reset, a run of one channel in between (on 15 m, or with FT4 dropped) would leave FT4's filters stale and the two out of step.

**On an HL2**, FT4 is a second front-end instance on the I/Q of the receiver that holds both ([hl2.md](hl2.md), **Receive**). Every pipeline run sets it up together with FT8's, as on a QMX.

### Its decodes are answered on FT4

FT4's decodes go out on Port A with `sl` 75 and with FT4's dial in `fq`. A decode addressed to the station goes to autoseq in mode FT4, and a tap on one queues an FT4 QSO ([autoseq.md](autoseq.md), **The queue**). On 40 m that QSO is transmitted from FT4's dial, by a retune ([radio.md](radio.md), **TX timing on a QMX**).

FT4's periods hold back an FT4 transmission as FT8's slots hold back an FT8 one. Each published FT4 period marks its channel applied, whether the channel is the station's or beside it. A decoded period that is waiting for the main loop holds an FT4 transmission, as a waiting FT8 slot holds an FT8 one.

### Deaf by overlap

A channel skips each of its slots that the station's transmission overlaps. Two mechanisms do it, because an FT4 transmission is over before its period's decode starts.

**An FT8 transmission** keys from 0.5 to 13.14 s of its slot. That spans both FT4 triggers, so each FT4 period it covers skips on the transmitting flag, `tx_active`.

**An FT4 transmission** ends about 5.6 s into its period, before that period's trigger (**Its start and budget**, below), so the flag does not cover it. A transmission therefore also tells channels the slot it began in. It tells each channel of the run whose slots are as long as the transmission's slot or longer, and gives each one the index of that channel's slot:

- An FT4 transmission marks its period on an FT4 channel, and the FT8 slot it falls in on an FT8 channel.
- An FT8 transmission marks its slot on an FT8 channel.

Each channel skips and clears the slot it was told, in its mode's units, whatever its band. Two channels of one mode are therefore two channels, each told separately.

The units matter. A period index compared with an FT8 slot index never matches, and the station's CQ then decodes at about +33 dB.

After an FT4 transmission, the other FT4 period in the same FT8 slot decodes as usual.

**Console lines.** An FT4 channel beside FT8 prints `SLOT/FT4`, `BDRY/FT4`, `SKIP/FT4`, `BUSY/FT4` and `PAUSED/FT4` (**Slot lines**). Tools that read `SLOT <idx>` pass over these lines.

### Its start and budget

Two host-tested functions, `decode_trigger_blocks()` and `decode_budget_units()`, give each FT4 period its start and its budget.

| Period | Decode starts at | Budget |
| --- | --- | --- |
| A period that decodes alone: the first of an FT8 slot, or any period with FT4 alone | 120 blocks, 5.76 s into the period | 7,000 units |
| The second period, beside FT8 | 105 blocks, 12.54 s into FT8's slot | 2,800 units, about 650 ms on the air |

The second period is done before FT8's decode starts, so the two never share the cores. FT8's budget beside FT4, and the starts of channels that share one budget, are in **The work budget**.

**Why the two starts differ.** Until the starts moved later on 2026-11-07, both modes decoded from about 12.6 s and FT8 waited behind FT4. On 40 m, FT8's `left` fell to 96 ms.

**Why FT4 gets what room there is,** and not the least that served on the corpus. A busy FT4 band, such as a contest, has stations deeper in the candidate list, and that case is not measured.

**The cost of a search.** An FT4 search is counted as 90 units, `DECODE_COST_SEARCH_FT4`, against FT8's 370. The figure is scaled from the P4's FT8 search by a host timing, and is not yet timed on the P4.

### Measured: recall, cost and on the air

**Recall against jt9.** `python3 tools/decode_bench/score_ft4_edge.py <20 m dir> --ours` scores the firmware's FT4 decode on the 2026-11-02 QMX corpus (2026-11-07). The FT4 channel is 19.5 kHz above the LO, near the top of the window ([its README](../../tools/decode_bench/corpus/qmx-2026-11-02/README.md), **FT4 at the window's top**). The corpus has 120 periods of about 8 FT4 stations each, in which `jt9 -5` finds 980 messages.

| Run | First periods, of 472 | Second periods, of 508 |
| --- | --- | --- |
| The recall run | 342 | 355 |
| At the starts and budgets above | 362 | 355 |

The recall run found 71% of `jt9`'s messages, with 5 extras. FT8 on the same recordings finds about 48% of `jt9`'s.

**The budget barely matters on this corpus.** The 8 messages lost at 4,000 units came from the second search.

| Budget | Found |
| --- | --- |
| No budget | 701 |
| 4,000 or 3,000 units | 693 |
| 900 units | 689 |

**What a search and an iteration cost.** The `--costs` option times both modes on the same slots, on the host. An LDPC iteration costs FT4 1.02 to 1.13 times what it costs FT8, over two runs. A search costs FT4 0.24 of FT8's, because the waterfall is about half the bytes.

**On the air, an hour on 20 m with both** (2026-11-07, 16:01–17:01 CST, P4 `047b562`):

| | FT8 | FT4 |
| --- | --- | --- |
| Decoded | 241 slots | 480 periods |
| Messages in each | 18–32, mean 26.2 | 1–13, mean 6.8 |
| Least `left` | 37 ms | 46 ms |
| Median `left` | 308 ms | — |
| At its cap | none | 398 |
| `lost`, at most | 720 | 72 |

FT8 alone that day decoded 11–31 messages a slot. No slot or period ran past its deadline, and none went undecoded. `drop` was 0 on both channels, and no `STALL` or `BUSY` came.

**On the air, 20 m while operating** (2026-11-10, 21:19–22:38 UTC, `ceecbb6`, 207 transmissions; [station-2026-11-10](../../tools/decode_bench/corpus/station-2026-11-10/README.md)):

| | FT8 | FT4 |
| --- | --- | --- |
| Decoded | 111 slots | 419 periods |
| Messages in each | 17–31, mean 24.6 | 0–12, mean 5.3 |
| At its cap | none | 299 |
| Past its deadline | once, by 55 ms | twice, by 96 and 38 ms |

The load was lighter than in the hour above. Two of the three late decodes ended in the second a transmission started.

`STALL` came 14 times, 58–136 ms each with no empty reads, each ending within 0.7 s of a key-up. Ingest pauses at key-up, and the radio does not stop sending. Why is open (epic [u8mc](../roadmap/several-channels.md), **Open**).

**On the air from an HL2, with both** (2026-12-08, 15:43–16:06 UTC, a local build on `5f88fa4`). An agent ran it from the station's console and events, for minutes and not an hour.

| Run | FT8 | FT4 |
| --- | --- | --- |
| 20 m, ten minutes | 39 slots, 13–25 messages each, mean 20.1 | 79 periods, 2–9 each, mean 4.7, from 37 stations |
| 20 m, FT8 alone, the two minutes between | 18–29, mean 22.6 | — |
| 20 m, beside FT4, the two minutes before | 19–26, mean 22.2 | — |
| 40 m, the receiver midway and FT8's channel 14,750 Hz above it | 13 slots, 6–13 each | no station decoded in 28 periods of a mid-morning band |
| 20 m, FT4's dial moved 26.5 kHz above FT8's | 15 slots, 16–26 each, mean 21.8 | — |

Each decode carried its channel's dial. The last run puts FT8's channel 11,750 Hz below the receiver, where 40 m's FT4 sits. `drop` was 0 throughout, no `BUSY` or `STALL` came, and 2 packets were lost of 570,000.

**Decodes run past their boundary on an HL2,** whose budgets are the QMX's:

| Decode | How late |
| --- | --- |
| 20 m, FT4's first period at its full budget | a median 120 ms, all 40 periods |
| 20 m, FT8's slot | 4 to 101 ms, in 12 slots of 39 |
| 40 m, FT8 at its budget beside FT4 | a median 70 ms, in 11 slots of 13 |
| FT8 alone | not late in its 8 slots; least `left` 78 ms |

A unit costs more on an HL2. FT4's full budget took a median 1.82 s of the 1.74 s after its start, because core 0 carries the Ethernet stream as well as both front ends and the second worker.

A late decode skips nothing. The channel's next start is seconds away, and nothing else is decoding or keyed when it ends.

**In the code**

| What | Where |
| --- | --- |
| Whether a channel fits the QMX's window | `qmx_iq_channel_fits()`, `components/radio_control/include/qmx_iq_channel.h`, host-tested |
| A decoded period waiting for the main loop | `decode_pipeline_result_pending()`, `components/decode_pipeline/decode_pipeline.cpp` |
| Telling each channel the slot a transmission began in | `ft8_tx_slot_transmit()`, `components/ft8_audio_pipeline/ft8_tx_slot.cpp`; host-tested by `host_test_tx_slot` |
| The slot a channel was told | `decode_tx_state_get_tx_deaf_idx()`, `components/decode_tx_state/include/decode_tx_state.h` |
| The transmitting flag | `decode_tx_state_get_tx_active()`, `decode_tx_state.h` |
| A period's start and budget | `decode_trigger_blocks()`, `decode_budget_units()`, `components/decode_pipeline/decode_budget.c` |
| The cost of an FT4 search | `DECODE_COST_SEARCH_FT4`, `components/decode_pipeline/include/decode_limits.h` |
| FT4's SNR constant | `components/decode_pipeline/decode_snr.c` |

## Build: the decoder runs at `-O2`

The decoder is compiled for speed, and the rest of the image for debugging. `ft8_lib` and `decode_pipeline` compile at `-O2`, set by `target_compile_options` in each component's `CMakeLists.txt`. Everything else stays at ESP-IDF's default `-Og`, so it remains debuggable.

Decode output is byte-identical at both levels, so the change is pure speed: about **1.9× on the P4**, against 1.1–1.2× on a desktop. The P4 gains more because in-order cores lose more to `-Og`. It was the largest single speed lever measured.

## Measured (2026-09-23/24)

**Measured** here is what one bench settled: `test_apps/decode_bench/` times the decoder on the P4 and on a host. Its README has the commands.

### The bench

The bench builds one C core and one configuration table into both a device image and a host binary. It decodes a few corpus slots, stored in flash, under each configuration, and prints the messages and the find+decode time.

The P4 image uses the firmware's partition table and flashes the app slot only, so `nvs` and `storage` survive. Building is an agent's job. Flashing and reading the console are the operator's.

On the device, the bench works in static buffers the size of a firmware channel's. Host tools `malloc` to size, so they can run any configuration ([memory.md](memory.md)).

### Find + decode time

The times are the mean over the five busiest corpus slots, which hold 27–33 `jt9` decodes each, on one core. The worst slot is in brackets.

| Configuration | Decodes (5 slots) | P4 `-O2` | Host `-O2` (Apple M4) |
|---|---|---|---|
| 50 candidates (the cap before 256) | 72 | 315 ms (335) | 6.4 ms |
| freq_osr 1, 256 candidates | 83 | 1,870 ms (1,880) | 18.3 ms |
| Shipped (t2/f2, 256 candidates) | 96 | **1,747 ms** (1,790) | 16.3 ms |
| t4/f2, 256 candidates | 100 on host | allocation failed | 14.5 ms |

These times are about 1% slow: the bench filled 80 blocks where the firmware then used 79. Rerun the bench before quoting anything to better than a few percent.

### What these settle

**Host and device decode identically.** Every configuration and slot that ran, at both optimisation levels, produced exactly the host's messages, including frequency and DT. Sweeping decoder settings on the host is therefore sound for this decoder.

**A desktop core is about 50× a P4 core on light work, and about 100× on the LDPC-heavy candidate loop.** Decoders of `jt9`'s class therefore do not fit on the P4 (**Against other decoders**, below).

**The P4 bench fits the shipped t2/f2 decode inside the guard on one core.** With the waterfall and the decode working sets in PSRAM, the mean on the busiest slots is about 1.77 s and the worst about 1.82 s. That is the search the firmware runs, t2/f2 at nfft 1920 (**Settings**, below). It is timed before the second subtraction pass, which **Subtraction** describes.

**PSRAM is headroom, not a slowdown.** On the same five busy slots, t2/f2 `total_ms` with internal RAM and with PSRAM differed by about 3 ms, or 0.2% (`build_o2_internal` against `build_o2`, 2026-10-31). The `MSG` lines matched each other and the host. Internal statics dropped enough for the internal-RAM budget to be cut. The budget is `BUDGET_BYTES` in `tools/check_ram_budget.py` ([memory.md](memory.md)).

**Failing candidates are the cost.** Nearly all the time that 256 candidates add is LDPC spent on candidates that never decode.

**Large waterfalls need PSRAM.** Three things live in PSRAM: t2/f2's 161 KB waterfall, the decode working sets, and the capture path, which is the ingest ring and the FFT buffers. The capture path costs about 0.6% there, by BDRY's `mon` ([memory.md](memory.md)).

The 322 KB waterfall of t4/f2 belongs to the t4/f2 search (row [n2e7](../ROADMAP.md#n2e7)). That row is blocked until two bands decode on one P4 ([main_board.md](main_board.md), **P4**).

**In the code**

| What | Where |
| --- | --- |
| The bench | `test_apps/decode_bench/` |
| The partition table the bench image uses | `poe_p4/partitions.csv` |
| Placing a buffer in PSRAM | `DECODE_PSRAM_BSS`, `components/ft8_lib/common/decode_psram.h` |

## Settings

The firmware's decode settings are listed here beside those of the demo decoder in kgoba's `ft8_lib`. The Where column names each setting by symbol, such as `DECODE_MAX_CANDIDATES`, and not by line.

| Parameter | Firmware | kgoba's demo | Where |
|---|---|---|---|
| `time_osr` / `freq_osr` | 2 / 2 | 2 / 2 | `kRxFreqOsr` in `poe_p4/main/main.cpp`, the channel's pipeline config |
| candidates | 256 | 140 | `DECODE_MAX_CANDIDATES`, `components/decode_pipeline/include/decode_limits.h` |
| `min_score` | 5 | 10 | the decode config in `decode_pipeline.cpp` |
| LDPC iterations | 25 | 25 | the same config |
| decodes kept | 32 | 50 | `RX_MAX_DECODES`, `components/decode_types/include/decode_types.h` |

kgoba's values are the `k*` constants in `components/ft8_lib/vendor/demo/decode_ft8.c`.

No corpus file has filled the list of decodes kept at these settings, and keeping 50 copied the firmware's result exactly.

## Decoding later in the slot

When in the slot the decode starts is a design choice, set by `decode_trigger_blocks()`. This section records why the start is as late as it is, the two limits on it, and the measurements behind the starts.

### Why later decodes more

A decode that starts at 12.64 s, the firmware's start until 2026-11-07, cuts the tail of every signal. Transmitters start about 0.5 s after the boundary, plus their clock error, so a typical signal ends at 13.1–13.6 s. A later start sees more of each signal, and leaves less time to decode it.

**Two constraints are hard:** the station cannot capture while it transmits, and a reply in the next slot needs this slot's decode before the transmission starts. Everything else is CPU and memory.

WSJT-X decodes FT8 three times a slot, at about 11.8, 13.5 and 14.4 s, and its last pass subtracts what the earlier passes found (`lib/ft8_decode.f90`). Its middle pass sits where the curve below flattens.

### Measured: decodes by start time

Decodes summed over the five busiest corpus slots, by when the decode starts. These are host runs, and the host matches the boards exactly. The start the firmware uses is in bold.

| Decode starts at | 50 candidates | 256 candidates | t2/f2, 256 |
|---|---|---|---|
| 12.00 s (75 blocks) | 69 | 79 | 93 |
| 12.64 s (79) | 70 | 82 | 95 |
| 12.96 s (81) | 71 | 83 | 96 |
| **13.28 s (83)** | **76** | **84** | **97** |
| 13.60 s (85) | 75 | 85 | 97 |
| 14.08–14.88 s | 75 | 85 | 97 |

The uncapped columns rise to about 13.3–13.6 s and then stay flat. The 50-candidate column is not a curve: its list is full on every slot, so extra blocks only reshuffle which signals make it. The trigger and the candidate cap are therefore measured together.

### Measured: with two workers, at the budget each start leaves

A later start leaves less time, so each start is scored at the units that the P4's two workers fit before the deadline (`python3 tools/decode_recall/sweep_start.py`, 2026-11-07). The units come from `decode_bench`'s fit, 14 ms plus 0.2123 ms a unit, with the 54 ms margin that puts 79 blocks at 10,800 units.

FT8 is scored four ways: against the `jt9` truth of both corpora, and on the two HL2 captures made beside the P4, on 12 m and 20 m ([the capture's README](../../tools/decode_bench/corpus/hl2-capture-2026-11-06/README.md)).

| FT8 start | Units | In-tree | Busy | 12 m capture | 20 m capture |
|---|---|---|---|---|---|
| 77 blocks, 12.32 s | 12,303 | 281/428 | 692/1041 | 825 | 1,951 |
| 79, 12.64 s | 10,796 | 285 | 699 | 827 | 1,954 |
| 81, 12.96 s | 9,288 | 291 | 708 | 829 | 1,960 |
| **83, 13.28 s** | 7,781 | **295** | **711** | **831** | **1,962** |
| 85, 13.60 s | 6,274 | 293 | 712 | 832 | 1,963 |
| 87, 13.92 s | 4,766 | 294 | 711 | 832 | 1,943 |

FT4 is scored on the first periods of the QMX corpus's 20 m recordings, against `jt9 -5`.

| FT4 start (a period alone) | Units | Of jt9's 472 |
|---|---|---|
| 105 blocks, 5.04 s | 11,267 | 342 |
| 110, 5.28 s | 10,136 | 352 |
| 115, 5.52 s | 9,006 | 359 |
| **120, 5.76 s** | 7,875 | **362** |
| 125, 6.00 s | 6,745 | 361 |
| 130, 6.24 s | 5,614 | 359 |

FT8 gains 1 to 3% at 83 blocks and nothing after. FT4 gains 6% at 120.

The budgets cost nothing at those starts. At 83 blocks FT8 decodes the same at 7,000 units as at 7,800, on all four sets. FT4's first period at 120 blocks decodes the same at 7,000 units as with no budget.

## Stopping LDPC early

Stopping the LDPC decoder, `bp_decode()`, before its last iteration would save time on candidates that never decode. It was measured on 2026-10-14 and not taken.

### What the trace showed

A trace of every LDPC call on both corpora, 14,683 calls, put **98% of LDPC iterations on candidates that never reach zero errors**.

Successes mostly converge in 2–6 iterations, with a tail to 24, and with plateaus of up to 17 iterations before converging. Their error counts overlap the failures' at every iteration, so no threshold separates the two.

### What each rule costs

Every rule that saves time costs true `jt9` messages. Lost is the count on the in-tree set, then on the busy set. Busy decode is the busy set's decode time against 25 iterations.

| Rule | Lost | Busy decode |
|---|---|---|
| Cap at 20 iterations | 1 / 0 | −18% |
| Stop after 10 iterations without a better guess | 1 / 1 | −26% |
| Cap at 15 | 1 / 2 | −37% |
| Stop after 7 without a better guess | 2 / 2 | −40% |
| Stop after 5 without a better guess | 5 / 3 | −50% |
| Cap at 10 | 9 / 14 | −57% |

A stall rule beats a plain cap at equal time, but none is free, and the decode fits the guard.

### Where the change would go

The saved time is worth its cost only to something that spends it. A later start and a second channel are two such things, and both spend the decode's time (**Decoding later in the slot**, **FT4**).

The change would be in `bp_decode()`, in `components/ft8_lib/vendor/ft8/ldpc.c`. It would be a commit on `kb2slo/ft8_lib` ([ft8_lib.md](ft8_lib.md)). The QMX panadapter reports busy-band decode about twice as fast from such a stop (its v1.16.12).

## Against other decoders

This section compares the firmware's decoder with three others on the same recordings, and records why neither of the two stronger ones is ported. One script, `tools/decode_bench/build_variants.sh OUT_DIR`, rebuilds each variant from a pinned source plus one named edit and scores them.

The comparison was measured on 2026-09-23, on one Apple M4 core, on the two corpora and against the `jt9` truth that **Recall against jt9**, below, describes.

| Decoder | Recall, 428 set | Recall, 1,041 set | Host CPU per slot | License |
|---|---|---|---|---|
| kgoba `ft8_lib`, demo defaults | 65.7% | 65.8% | ~13 ms | MIT |
| `howard0su/ft8_lib` `55ccf01` | 72.9% | 72.2% | ~90–120 ms | MIT |
| **this firmware** (**Recall against jt9**) | 66.6% | 67.1% | ~19 ms | MIT |
| `jt9 -d 3` | reference | reference | ~1,450 ms | GPL-3.0 |

### `howard0su/ft8_lib`

This fork is kgoba's 2023-10 release plus five switchable features. With all of them off it decodes exactly what kgoba's code does. Leaving one feature out at a time, on the 1,041 set, shows what each is worth:

| Feature left out | Recall lost |
|---|---|
| Subtraction | 3.5 points |
| `time_osr` 4 | 1.7 points |
| OSD | 1.3 points |
| Three passes | 0.9 points |

**OSD is its worst value.** OSD, ordered-statistics decoding, is a second attempt at a codeword that LDPC could not decode. Here it buys those 1.3 points for about 3.6× the CPU, and it adds false decodes. It is order 1 only. Each call is a Gauss-Jordan elimination with about 40 KB on the stack (`b[174][182]`, one bit per byte), against a decode stack of 8 KB.

**Its subtraction is undefined behaviour.** The fork's `SUB_WF_ELEM_MAG()` adds a `+ 240` offset that belongs to absolute levels, so the result is negative. Converting a negative float to `uint8_t` differs by target: arm64 wraps, and the P4's gcc saturates to 0, which zeroes the tone. That partial subtraction beat a full one, which is how this firmware came to subtract half (**Subtraction**). The bug is reported upstream as [howard0su/ft8_lib#2](https://github.com/howard0su/ft8_lib/pull/2).

### Why not port one of them

- **Port WSJT-X's decoder.** Three things rule it out:
  - *CPU.* `jt9` spends 0.44–1.45 s per slot on a desktop core, and a desktop core is 50–100× a P4's, as the section **Measured (2026-09-23/24)**, above, shows. That is 22–145 s on the P4. The guard the decode had when this was measured was 2.36 s (**The time budget**).
  - *Language.* It is Fortran, and ESP-IDF's toolchains have no Fortran front end.
  - *License.* A translation is a derivative of GPL-3.0 code. Reimplementing from the published description avoids that, because algorithms are not copyrightable and code is. The description is Franke, Somerville and Taylor, "The FT4 and FT8 Communication Protocols", QEX 2020. This is the project's reading, not legal advice.
- **Take `howard0su/ft8_lib` wholesale.** It would buy OSD and FST4 that we may not want, a C++-leaning build, and the subtraction bug. Its gains are instead a feature list, taken one scoreable change at a time into the decoder we vendor.

## What the chips offer

This section records what the hardware of the station's two chips can and cannot do to speed the decode up, so that nobody goes looking for an accelerator that is not there.

- **Vector units are integer-only on both chips** (2026-09-23). The ESP-IDF assemblers accept integer vector operations and reject float ones: `esp.vmul.s16` assembles on the P4 and `esp.vmul.f32` does not. Espressif's P4 float DSP code uses no vector instructions either, only scalar `fmadd.s` and the zero-overhead loop `esp.lp.setup`.
- **So SIMD suits the candidate search, not LDPC.** The search runs over a `uint8` waterfall. The LDPC decoder is float, and would need rewriting as a fixed-point min-sum decoder first.
- **Neither chip has an FFT or DSP accelerator.** The P4's media and crypto blocks do not help.
- **The hot paths are `float` throughout**, with no hidden `double`. Examples are `log10f` and `fast_tanh`.
- **The FFT is not on the decode clock** (**The time budget**). A faster FFT, `esp-dsp` in place of `kiss_fft`, therefore buys headroom at capture time, not decode time.

## Recall against jt9

One command, `python3 tools/decode_recall/report.py`, scores the firmware's decode against what `jt9` found in the same recordings, and CI runs it so that a change to the decoder cannot quietly lose messages.

The decode it scores is the firmware's: the per-block AGC as the audio pipeline applies it, then the same decode steps the P4 runs (**Channels**, above). The truth is the output of `jt9 -8 -d 3` from WSJT-X 3.0.1, pinned and committed under `tools/decode_recall/truth/`, so CI does not run `jt9`.

### The corpora

There are two off-air corpora, both recorded at 12 kHz.

- **The in-tree set** is the 24 WAVs at 12 kHz in `components/ft8_lib/vendor/test/wav`, holding 428 messages.
- **`20m_busy`** is 38 slots, 1,041 messages. It is fetched from `howard0su/ft8_lib` at `55ccf01` into a gitignored cache, and is not committed.

The firmware decodes at 6 kHz, so for a 6 kHz configuration the harness low-pass filters each WAV and then decimates it 2:1, as the I/Q front end filters before it decimates (**I/Q front end**). A 12 kHz configuration takes the WAVs as they are.

### What the report prints

The match key is the normalised message text. The report gives:

- recall, and recall by `jt9`'s SNR;
- the discordant counts: the messages missed, and the extras, which are listed for review;
- how far our SNR sits from `jt9`'s (**SNR**, below);
- host wall time, which is not device time.

Flags select every shipped tunable: `time_osr`, `freq_osr`, candidates, `DEC_MAX`, `min_score`, LDPC iterations, sample rate, per-block AGC, waterfall levels, and subtraction.

A waterfall-levels value below 256 quantises each cell onto that many codes across a 32 dB window anchored at the noise floor, one value per byte. It simulates a waterfall of fewer bits; it is not packed storage.

### The synthetic tier

The synthetic tier encodes two messages with the vendored GFSK synthesiser, adds white noise at a known SNR in a 2500 Hz bandwidth, and scores whether that message comes back. Because we encoded the message, recall is exact, and the result is an absolute curve for this decoder.

It is not a test of the capture path. USB audio, the front end, and whether a full slot arrived can only be checked on the device.

**A synthesis trap.** `synth_fsk()` in `tests/tx_e2e/synth.c` is plain FSK without Gaussian shaping, an easier signal than a real one. The recall tier therefore uses the vendored GFSK synthesiser instead.

### Truth is tiered, and `jt9` is not the top tier

Scoring against another decoder caps recall at that decoder. Two tiers of truth are built: the synthetic tier above, and off-air recordings against `jt9`, which are the two corpora.

Not built:

- synthetic signals through a fading channel;
- synthetic signals injected over recorded band noise, which makes congestion a dial;
- **consensus** across independent decoders such as `jt9` and JTDX. This is the only tier that can score above WSJT-X (row [B86](../roadmap/ideas.md#B86)).

### Comparing two configurations

Two configurations are compared by their discordant decodes: the messages one found and the other missed on the same file. On 428 messages, a couple of points of total recall is noise. A discordant count of 15–2 is not.

### What CI checks

CI runs the command on the shipped settings. It fails if:

- either corpus drops more than a few messages under the recorded hits in `tools/decode_recall/baseline/today.txt`;
- a synthetic signal at −6 dB or stronger does not decode;
- the SNR drifts (**SNR**, below).

The slack of a few messages is there because a marginal candidate can fall either way under a different libm. On the host that wrote the baseline, the synthetic signals were solid from −18 dB up, and the recorded hits are the firmware row of the table in **Subtraction**.

**In the code**

| What | Where |
| --- | --- |
| The report, its flags and CI's checks | `tools/decode_recall/report.py` |
| The decode it scores | `bench_run_slot()`, `test_apps/decode_bench/main/bench_core.c` |
| The per-block AGC it reproduces | `ft8_audio_pipeline_run()`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| The committed `jt9` truth | `tools/decode_recall/truth/` |
| The recorded hits | `tools/decode_recall/baseline/today.txt` |
| The plain-FSK synthesiser the tier avoids | `synth_fsk()`, `tests/tx_e2e/synth.c` |

## I/Q front end

A radio that sends I/Q sends a complex stream, tens of kHz wide, centred on its local oscillator (LO), not demodulated audio. One component, `components/iq_frontend`, turns that stream into the upper-sideband audio the decoder already takes. Four steps do it:

1. An NCO, a numerically controlled oscillator, moves the channel to 0 Hz.
2. Half-band stages decimate it, 2:1 each.
3. A channel low-pass runs at the output rate.
4. The result is shifted up into the audio band, and its real part is taken.

The same code runs in two places. Offline it is `tools/iq_convert`, whose README has the commands. On the main board it is the QMX's only receive path, so what is measured offline is what runs on the board.

### The QMX's receive path

The main board decodes the QMX only from its I/Q. There is no setting for it, and no audio path.

The QMX's read function, `qmx_audio_read_ft8_samples()`, converts each USB read's 48 kHz stereo 24-bit frames to float. The left channel is I and the right is Q, not negated. The frames then go through one front end for each channel listened to, at that channel's place in the stream (**The channel**, below), with no IF trim and a 6 kHz output. These are the settings the 2026-11-02 corpus was scored with. Downstream, the ring, the monitor and the decode take the result as they would any 6 kHz audio.

The front ends are initialised, empty, each time the USB audio stream is published, and for every run of the pipeline (**FT4**, above).

The radio is put in IQ mode at each CAT link-up ([radio.md](radio.md), **The QMX's receive output**). Until it answers, the stream may still be the radio's audio, which the front end decodes as nothing, so the first slot after a link-up can be empty. In IQ mode the radio's headphone jack keeps playing demodulated audio (bench, 2026-11-03).

The front end runs in the read path, so on the ingest task. That task is on core 0 while decode holds core 1 ([main_board.md](main_board.md), **Tasks**). A decode therefore costs the front end nothing, and the front end costs the decode nothing but the ring between them.

### The channel

A channel is named by one number: the frequency, relative to the LO, that comes out at 1,500 Hz of audio. That is the dial plus 1,500 Hz.

On a QMX, FT8's channel is at 13,500 Hz. The QMX's IF is 12 kHz (QMX operating manual, §5.22), and qmx-panadapter's documentation puts the LO 12 kHz below the dial.

An IF trim in Hz is added to the channel's frequency. Because an uncorrected trim error moves every decoded frequency by that much, the offline tool prints the NCO frequency it applied.

Which channel of a frame carries I, and the sign of Q, are settings until a real recording settles them.

### The filter

The filter is symmetric about the decoder's band, not about 1,500 Hz. It passes 150–3,050 Hz of audio, and it stops the other sideband from 150 Hz below the band's lower edge. At a 6 kHz output, where 3 kHz is Nyquist, the pass band is 150–2,850 Hz.

The low edge is the QMX's audio passband, about 150 Hz. It was found live: with the edge at 200 Hz, IQ decoded 0.01 messages per slot below 300 Hz against audio's 0.34. The decoder itself searches only from 200 Hz up to 2,900 Hz (`f_min` in `ft8_audio_pipeline.cpp`), so the 50 Hz under 200 Hz is margin, not coverage.

The 300 Hz between the pass band's low edge and the other sideband is the one sharp transition. It is carried by the channel filter at the output rate, not at 48 kHz. The half-bands only keep aliases off the band, so they are short:

| Stage | Runs at | Taps |
|---|---|---|
| First half-band | 48 kHz | 15 |
| Second half-band | 24 kHz | 15 |
| Third half-band, for a 6 kHz output | 12 kHz | 19 |
| Channel filter, 12 kHz output | 12 kHz | 203 |
| Channel filter, 6 kHz output | 6 kHz | 103 |

The reasoning is in the opening comment of `iq_frontend.c`. The host test `host_test_iq_frontend` sweeps a tone every 50 Hz across ±24 kHz: the band is flat to 0.003 dB, and the worst tone landing in it from anywhere else is 81 dB down.

### Group delay

The group delay is 9.7 ms, constant across the band, because the filters are linear-phase. It is the sum for the firmware's 6 kHz output: the three half-bands and the 103-tap channel filter in the table above.

A block is dated by its audio, so decodes read about 10 ms later in `dt` than they would from the radio's audio. That is under a twentieth of a symbol, and well under the sync step's 0.3 s threshold. It is not compensated.

### The HL2's channel

The HL2's receiver puts its NCO on the dial, so the channel is named 1,500 Hz, with no IF, no trim and no image to correct. Q is negated, because the HL2 sends it the other way round (bench, 2026-11-03). The settings are in `components/hl2_proto/include/hl2_rx_frontend.h`.

The HL2's front end is a separate instance, in PSRAM, on the same ingest task, and the `fe` field of the `BDRY` console line counts it.

With FT4 beside FT8 there can be two channels on one receiver, and the receiver may sit off the dial ([hl2.md](hl2.md), **Receive**). Each channel is then named by its dial plus 1,500 Hz, measured against the receiver's NCO (`hl2_iq_channel_center_hz()`).

The host test `host_test_hl2_frontend` holds the orientation. A tone 1 kHz above the dial, as the HL2 sends it, comes out 104 dB over one 1 kHz below it, and 500 Hz to 2.5 kHz is flat.

### One instance per channel

A front-end instance serves one channel, and FT8 and FT4 on one band are two instances on one stream.

The instance is caller-owned. The component has no statics and uses no heap: its object file has no `.bss` or `.data`. Any block size in gives the same bits out.

An instance is 7,528 bytes. On a QMX the first channel's instance and the read buffer, 3,072 bytes, are internal RAM, in the transport's `.bss` (`s_iq_frontend`, `s_iq_frames`). The instances of further channels are in PSRAM.

### Level

Raw I/Q is far under the radio's audio. In the 2026-11-02 corpus, the median per-slot mean |x| of the front end's output sits this far under that of the audio files:

| Band | I/Q under audio |
|---|---|
| 15 m | 23 dB |
| 20 m | 21 dB |
| 40 m | 21 dB |

The per-block AGC does not make that up. Its gain is capped at ×10 and its target is 0.1, and audio is already under that target, at about 0.04 after the gain. The cap therefore leaves IQ about 21 dB lower at the waterfall, and no other gain is applied.

By arithmetic, not measured on the board, the waterfall's noise floor then sits near code 86 of 255, against 128 for audio. A code is 0.5 dB (`monitor.c`), so the floor is clear of 0.

The lower level harms nothing, because nothing downstream is absolute. The SNR divides the AGC out and is a ratio, and band activity is relative to each column's median.

The level also costs no decodes. The 2026-11-02 corpus's 20 m IQ slots decode the same, 26.65 to 26.75 messages a slot, from −20 dBFS down to the front end's raw output. On the P4 both paths fill the 256-candidate list, which the console showed as `c256/256`.

### No I/Q balance correction

A gain or phase error between I and Q puts an image of the mirror channel, the one on the far side of the LO, into ours. The front end does not correct it.

The host test measures the image against the textbook ratio: an error of 0.5 dB and 2° leaves the image 29.5 dB down. On a QMX (firmware 1_04_010) the uncorrected image is about 32 dB down, and a single channel decodes as well as from audio mode without correcting it.

One kind of interference is not an image. A signal 48 kHz from the channel, past the radio's analog filter, is sampled onto the channel itself. That is an alias at full level, and no balance correction removes it.

A correction, when two channels on one band need one, is estimated near the channel, for the reason given next.

### Why not a complex FFT, or a blind correction

- **A complex FFT in place of real audio.** It would replace the front of the monitor stage, refit the SNR constant and move the recall floors. Making real audio keeps the decode, the corpora and the harness as they are, for any I/Q radio.
- **A blind balance correction estimated across the whole window.** Tried at `c00fd97`, it converged to phases of 14–65° where the image implies about 4°, and on 20 m it made the image worse, 25 dB against 32. The imbalance differs across the window ([the 2026-11-02 corpus](../../tools/decode_bench/corpus/qmx-2026-11-02/README.md)).

### The synthetic I/Q arm of the recall check

The recall report (**Recall against jt9**) has an arm that exercises the front end. `report.py` makes each corpus WAV into 48 kHz I/Q at the QMX's FT8 channel, puts the corpus's next WAV at the same level in the mirror channel, and decodes what the front end gives back.

On the host it was run on (2026-11-02):

| Mixer | In-tree | Busy | Phantoms |
|---|---|---|---|
| Balanced | 289/428 | 700/1041 | none |
| 0.5 dB and 2° | 281/428 | 663/1041 | 19 and 127 |

A phantom is a message from the mirror slot that decodes in ours. The balanced arm matched four more messages in-tree and one more on the busy set than the real arm, and read the same SNR, with a median difference of 0.0 dB. The numbers are the same with the 150 Hz low edge (2026-11-03), because the corpora hold nothing the decoder searches below 200 Hz.

An equally busy mirror is a worst case. On 20 m, a QMX's mirror of the FT8 channel is 14.0485 MHz, in the CW segment. Whether the image costs real decodes is for the first QMX recordings to settle.

### Measured against audio on the P4

IQ decodes at least as well as audio, about 1% better. This was measured on 2026-11-03 with a QMX on firmware 1_04_010 and a 40 m end-fed half-wave. The build, at `3359b6f`, alternated the two paths every two slots, so that band drift cancels.

| Band | IQ − audio, paired |
|---|---|
| 20 m | +0.8% |
| 15 m | +2.6% |
| 17 m | +0.1% |
| 30 m | +0.6% |
| 40 m | +2.1% |
| 60 m | decoded nothing either way |
| **Pooled** | **+1.29% ± 0.57%** (95%: +0.2 to +2.4%) |

All five bands that decoded are positive. The first slot after a switch decodes no worse than the second.

A plausible cause, not shown: the audio path kept every eighth sample with no filter (row [B85](../roadmap/declined.md#B85)), where the front end filters before decimating. Offline on 20 m, the filtered audio path decoded 0.7% more than the unfiltered one.

How it was run and scored, and the raw logs: [the 2026-11-03 device run](../../tools/decode_bench/corpus/qmx-2026-11-03-device/README.md).

### Measured: cost

| What | Result |
|---|---|
| Multiplies per second of 48 kHz input, 12 kHz output, by count | about 3.2 M |
| Multiplies per second in the channel filter alone, at the firmware's 6 kHz output | 0.6 M |
| Host (x86, `-O2`), per 15 s slot | 10 ms |
| P4, core 0 per IQ slot, 150 Hz edge, over 737 slots | 1.261 s (8.4%) |
| P4, the same with a 200 Hz edge and its 77-tap channel filter | 1.145 s (7.6%) |
| P4, core 0 busy on an IQ slot | 12% |
| P4, core 0 busy on an audio slot | 4% |

The P4 figures are from the `fe` field of the `BDRY` line (2026-11-03). The front end costs the decode nothing: over five bands, as many slots ran past the boundary on IQ as on audio.

**In the code**

| What | Where |
| --- | --- |
| The front end, and the reasoning for its filters | `components/iq_frontend`; the opening comment of `components/iq_frontend/iq_frontend.c` |
| The offline converter | `tools/iq_convert` |
| The QMX's read path | `qmx_audio_read_ft8_samples()`, `poe_p4/main/qmx_transport.cpp` |
| The first channel's instance and the read buffer | `s_iq_frontend`, `s_iq_frames`, `qmx_transport.cpp` |
| The AGC's cap, and the decoder's search range | `f_min`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| The waterfall's 0.5 dB codes | `components/ft8_lib/common/monitor.c` |
| The HL2's settings, and a channel's centre | `hl2_iq_channel_center_hz()`, `components/hl2_proto/include/hl2_rx_frontend.h` |
| The host tests | `host_test_iq_frontend`, `host_test_hl2_frontend` |

## Subtraction

After each message decodes, the firmware removes it from the waterfall and searches again, so that a weaker signal hidden under it can be found. One function, `decode_subtract_message()`, does the removing: it re-encodes the message and lowers those tone bins.

### What is removed

The amount removed is half the estimated SNR. The estimate is the mean tone level minus the mean of the per-symbol minimum of the other tones. That minimum runs low, so a full subtraction digs a hole. On these corpora full subtraction lost a true message, and half did not.

The same lowering is applied at the decoded `time_sub` and at the neighbouring one, which at `time_osr` 2 is the other half of each symbol. It is applied at every `freq_sub`.

A candidate within 4 Hz of one already decoded in that pass is skipped. It is the other frequency subdivision of the same signal, and this keeps it from being subtracted twice.

### The second search

The firmware runs two passes. The second pass asks for half as many candidates as the first: the count is `256 / (pass + 1)`.

**The retry skip.** The second search skips a candidate that already failed at the same position when no subtracted signal overlaps its tone bins. A decode reads only its candidate's tone bins, and a subtraction lowers only the decoded signal's, so that candidate would fail again.

**A search that subtracts nothing is the last.**

Neither rule changes any output: both corpora and eight pure-noise slots decode exactly the same messages.

The two rules save the most time on a slot with few messages, which costs more than a busy one (**The work budget**, **Units**).

### Measured: recall and host time

Discordant counts in this table are true `jt9` messages gained and lost against the one-search decode it replaced (t2/f2, 256 candidates). No file filled `DEC_MAX` 32. Host find+decode is per slot over both corpora, on an Apple M4 at `-O2`. It ranks configurations; it is not device time.

| Config | In-tree | Busy | Discordant | Host find+decode |
|---|---|---|---|---|
| One search | 274/428 | 674/1041 | — | 16.2 ms |
| 2 passes, half, decoded `time_sub` only | 284/428 | 695/1041 | +10/−0, +21/−0 | 19.3 ms |
| **2 passes, half, neighbouring `time_sub` (firmware)** | **285/428** | **699/1041** | **+11/−0, +25/−0** | **18.8 ms** |
| 3 passes, half, neighbouring `time_sub` | 286/428 | 702/1041 | +12/−0, +28/−0 | 24.3 ms |
| 2 passes, full SNR, neighbouring `time_sub` | 284/428 | 696/1041 | +10/−0, +23/−1 | — |

Further results from the same runs:

- A quarter of the SNR was worse than half: 279/428 and 689/1041, with neighbours.
- The messages gained are not the weakest. On the busy set, recall in the weakest `jt9` bin moved 26/63 → 27/63, while −3..0 dB went 72/132 → 79/132 and ≥ 1 dB went 383/477 → 398/477.
- Extras, which are not scored as false, stayed at 4 on the in-tree set and went 8 → 10 on the busy set.
- The one-search row is itself +65/−0 and +169/−0 against a 50-candidate, `freq_osr` 1 decode.
- Both corpora favour the decoder their author tuned, so a win on them is expected, not proof.

The retry skip and the stop after an empty search cut host find+decode by this much:

| Messages in the slot | Host find+decode fell |
|---|---|
| None | 36% |
| 1–9 | 24% |
| 10–19 | 12% |
| 20 or more | 8% |

### Measured: on the P4

**Why two passes and not three.** The P4 bench for the one-search t2/f2 decode is 1,747 ms (**Measured (2026-09-23/24)**). Scaling by this host's find+decode ratio, 18.8 / 16.2, puts two passes near 2.0 s, about 0.3 s more. That is inside the 0.45–0.8 s of air guard measured on 20 m the same day. Three passes scale to about 0.9 s more, which overruns that guard, so they are not in the firmware.

On the P4:

| What | When | Result |
|---|---|---|
| Two passes, busy 20 m slots, the SLOT line's `dec` | 2026-10-05 | 1.6–2.0 s |
| A slot with no messages, 40 m, before a search that subtracts nothing was the last | 2026-10-02 | 3.27 s |
| A slot with one message, before the retry skip | — | about 3.2 s |
| A slot with no messages, 15 m, `left` positive | 2026-10-05 | 2,152 ms |
| Slots of 6–9 messages, 15 m, with the retry skip | 2026-10-05 | 2.1–2.3 s |
| Empty slots, antenna off, with the retry skip | 2026-10-05 | 2,145–2,152 ms |

**In the code**

| What | Where |
| --- | --- |
| Lowering a decoded message's tones | `decode_subtract_message()`, `components/decode_pipeline/decode_subtract.c` |
| The fraction, the pass count, the neighbouring `time_sub` and the 4 Hz skip | `DECODE_SUBTRACT_FRACTION`, `DECODE_SUBTRACT_PASSES`, `DECODE_SUBTRACT_NEIGHBORS`, `DECODE_SUBTRACT_FREQ_SKIP_HZ`, `components/decode_pipeline/include/decode_subtract.h` |
| The candidates a search asks for | `decode_core_search()`, `components/decode_pipeline/decode_core.c` |
| The retry skip | `decode_retry_unchanged()`, `components/decode_pipeline/include/decode_retry.h` |
| Whether another search runs | `decode_core_next_pass()`, `decode_core.c` |

## SNR

Every SNR the station shows or sends comes from one function, `decode_snr_message()`. That covers the console's `R` line for a received message, the web app's decode list, the report autoseq transmits, and the log's RST.

The SNR is on WSJT-X's scale, so a report means what a WSJT-X operator expects: the signal against the noise in 2500 Hz, in whole dB. It is floored at −24, as `jt9` is. It is capped at +49, the most a report can carry: WSJT-X's `ft8code` reads a sent +55 as −46.

### The method

The method is WSJT-X's, built here from its description and not from its code.

1. **Signal.** The mean power in the decoded message's tone cell, over every symbol the waterfall holds.
2. **Noise.** Each frequency column's mean power over the slot is worked out first. The noise at a signal is the 10th percentile of those means within ±400 Hz of its middle tone. On a busy band, the columns other stations occupy sit above that percentile.
3. **The scale.** The result is `10·log10(signal/noise − 1) + DECODE_SNR_FT8_OFFSET_DB`.

The constant is −26.1 dB. It is fitted on a synthetic grid that `jt9` reads within 0.2 dB of its injected SNR. It is close to the expected value: a 320 ms Hann window has a 4.7 Hz noise bandwidth, which gives −27.3 dB, and a 160 ms symbol fills only part of that window.

FT4 uses FT8's constant moved by the wider bandwidth of its shorter symbol. It is not fitted.

### The AGC is divided back out

The audio pipeline scales each 160 ms block to a fixed level before the waterfall, and passes those gains to the decode. Each cell is divided by the gain² under its analysis frame, which is the four half-blocks ending at that cell, weighted by the Hann window squared.

Without this, the noise is inflated by the high gain before a busy band's stations start, or while a strong one fades.

Frames that reach back before the slot are not measured. On the device they hold the previous slot's audio.

### What CI holds the SNR to

A change to the waterfall or the method must refit the constant. CI fails if:

- either corpus's mean error against `jt9` moves more than 0.5 dB from the recorded value;
- either corpus's standard deviation grows more than 0.5 dB;
- the synthetic grid reads more than 1.5 dB off at any level from −18 dB up.

### Measured: against the synthetic grid and `jt9`

Measured with `report.py` on 2026-10-10. The synthetic grid reads its injected SNR within 0.8 dB from −18 to +20 dB, and exactly from −10 dB up.

Against `jt9`, on the messages both decoded, our SNR minus theirs is:

| Corpus | Messages | Mean | sd | Slope |
|---|---|---|---|---|
| In-tree | 285 | +0.1 dB | 3.3 | 0.94 |
| Busy | 699 | +1.5 dB | 2.9 | 1.01 |

The estimate this method replaced was one waterfall cell minus the slot's 25th-percentile cell. It read a median 16 dB above `jt9`, with slope 0.44.

On the host the SNR costs 44 µs per slot and 4.5 µs per message. It adds 2.1 KB of static RAM, and reads one gain per block from the channel's static buffers.

### Measured: from the QMX's IQ

From the QMX's IQ, the SNR holds. This is the [2026-11-02 corpus](../../tools/decode_bench/corpus/qmx-2026-11-02/README.md), with both decoders on the same converted file, scored by `tools/decode_bench/score_snr.py` over its three bands. Our SNR minus `jt9`'s:

| Input | Messages | Mean | sd | Within 3 dB |
|---|---|---|---|---|
| IQ at −20 dBFS | 2,989 | −0.02 dB | 2.54 | 87% |
| IQ at its raw level, as the P4 takes it | 2,944 | −0.46 dB | 1.95 | 92% |
| The radio's audio | 3,009 | +0.08 dB | 2.72 | 84% |

IQ is no worse on any of the bands, 15, 20 and 40 m.

### Why not: the estimates that were tried

- **A median over time** instead of the mean: off-air it read about 6 dB high. Real band noise is not steady, and `jt9` averages.
- **The mean without dividing the AGC out:** strong signals compressed, +20 dB reading +15 on the synthetic grid, and the off-air sd rose to 4.0 dB.
- **One noise level for the whole band**, a global percentile: sd 5.7 dB off-air. The passband and a band's occupancy are not flat.
- **The signal's unused tones as the noise:** sd 10.5 dB. GFSK transitions and neighbouring stations leak into them.
- **Summing the neighbouring frequency sub-bins, or a baseline per tone:** no change in the result. The baseline is taken once, at the middle tone, which is 8× cheaper.

**In the code**

| What | Where |
| --- | --- |
| The SNR of one message | `decode_snr_message()`, `components/decode_pipeline/decode_snr.c` |
| The fitted constant | `DECODE_SNR_FT8_OFFSET_DB`, `components/decode_pipeline/include/decode_snr.h` |
| The block gains handed to the decode | `ft8_audio_pipeline_run()`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| Scoring the SNR on the QMX corpus | `tools/decode_bench/score_snr.py` |

## Band activity

While a slot is being received, the page's slot bar shows roughly how many signals are on the band, and where ([webapp_decodes.md](webapp_decodes.md), **The slot bar's activity trace**). One function, `ft8_block_activity()`, produces that from each column the capture adds to the waterfall, one per 160 ms block in FT8 and one per 48 ms block in FT4.

### What a block yields

Each block yields two things: a level, which is about how many signals the column holds, and a mask saying where they are.

- **A bin is active** at 10 dB or more above that column's median (`FT8_ACTIVITY_THRESHOLD_CODES`).
- **A signal** is a run of active bins with at most two inactive bins between them (`FT8_ACTIVITY_GAP_BINS`). The level is the count of such runs.
- **The mask** is 96 equal cells across the column, about 28 Hz each, half an FT8 signal's width (`FT8_ACTIVITY_CELLS`). A cell is set when any bin in it is active.

Only the first time and frequency subdivision of the column is read.

Because the AGC scales a whole block, a level measured against the median does not move with it. Noise alone passes about 0.1% of bins. A tone 10 dB up in one bin is about −16 dB SNR in 2500 Hz, so the weakest stations the decoder finds do not show, and signals too weak to decode do.

Nothing is computed while the station transmits (`tx_active` or `was_txing`), because that audio is not the band.

The cost is a pass over about 432 codes per block, in the capture task, and a 512-byte histogram on its stack. It uses no static RAM.

### Why clusters, not bins

A station's tone spreads over about four 6.25 Hz bins, more when it is strong. A count of active bins therefore measured how loud the band was more than how many stations were on it.

The first build counted bins. On 20 m (2026-10-27), slots of 21–23 decodes read 85–110 in every block. The two counts, on the 38 slots of the recall corpora (`tools/decode_recall`) with `jt9`'s decode count as the reference:

| `jt9` decodes in the slot | Bins | Clusters |
|---|---|---|
| 10 | about 30 | about 13 |
| 20–34 | 100–130 | 23–30 |

Clusters are close to the station count up to about 25, and then flat, because signals that close together merge. A gap of one bin and a gap of three gave the same counts.

### What the time axis shows

The time axis says little on a busy band. Every FT8 station transmits for the whole 12.6 s, so after the rise at about 0.5 s the level is flat until the signals end. What the axis carries is how busy the band is, and when the signals start and stop.

### Dating and batching

A block's place in its slot comes from the audio-dated clock, the same dating the decode uses (`ft8_block_pos()`).

A level and a 12-byte mask per block go out in batches as one `ACTIVITY` Port A event. A batch is 7 FT8 blocks or FT4 steps, about a second. The event also carries the span the cells cover, as `lo_hz` and `hi_hz` from the monitor's bins, and the step's length, as `block_ms`.

A batch holds at most twelve blocks. That limit is what keeps a batch in one frame, and its `/api/events` row inside the sidekick's row buffer; `host_test_porta_proto` checks the largest.

A batch also closes early at a new slot, at a skipped position, and at the decode trigger, so that the slot's last blocks go out ahead of its decodes. The decode does not hold the capture task, which processes each block as it arrives (**Channels**, **Decode runs on its own task**).

### FT4 goes in 144 ms steps

FT4's activity is merged into steps of three blocks, 144 ms (`FT8_ACTIVITY_FT4_PER`). A step's level is the highest of its blocks' levels, and its mask is their union. No step spans a period boundary. This is host-tested.

The merge is there so that FT4 beside FT8 does not halve the time the sidekick's 128-event ring covers. FT4's 48 ms blocks would have added about 1.7 events a second to FT8's 0.5. With the merge, on 20 m with both modes on and the station operating, the ring held 23 s (2026-11-21). In FT8, activity adds about one row a second to that ring.

### Every channel sends its own

Each channel sends its activity, a channel on another band included. The event is tagged with the channel's place in the channels listened to and with its mode (`channel` and `mode`). The page therefore draws a slot bar per channel, and a row of them per band once more than one band is listened to ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**).

Two bands with both modes send about four events a second. What that leaves of the sidekick's ring is not measured ([sidekick.md](sidekick.md), **Port A**).

### Not yet checked

The page's scale and the threshold are set from the corpora and one live session. They are not yet checked across bands (TEST_PLAN, Pending).

**In the code**

| What | Where |
| --- | --- |
| A column's level and mask | `ft8_block_activity()`, `components/ft8_audio_pipeline/ft8_block_activity.c` |
| The threshold, the gap and the cells | `FT8_ACTIVITY_THRESHOLD_CODES`, `FT8_ACTIVITY_GAP_BINS`, `FT8_ACTIVITY_CELLS`, `components/ft8_audio_pipeline/include/ft8_block_activity.h` |
| A block's place in its slot | `ft8_block_pos()`, `ft8_block_activity.c`; the same dating as `ft8_block_slot_idx()` |
| FT4's steps | `ft8_activity_merge_add()`, `FT8_ACTIVITY_FT4_PER` |
| Batches | `ft8_activity_batch_*`, `ft8_block_activity.c` |
| The event and its fields | `ACTIVITY`, `components/porta_proto/include/porta_proto.h` |
| The host tests | `host_test_block_activity`, `host_test_porta_proto` |

## The heard ring

Every decode the main board makes is kept, in RAM, so that a page can read what the station heard while no page was listening. The ring is declared in `components/heard_ring/include/heard_ring.h`, and its buffers are listed in [memory.md](memory.md), **Who owns the large pieces**.

The ring is RAM only. A restart starts it empty, so the callsign card says when its history starts.

### A record

The ring holds 65,536 records of 64 bytes each, about 9 h of a busy FT8 band. Records are numbered from 1 in the order heard; the number is the record's `seq`.

A record holds what the `DECODE` message carries: the text, slot, dial, offset, DT, SNR, mode and CQ flag. Each decode is added as it goes to the sidekick.

**The text holds 37 characters**, WSJT-X's longest message. WSJT-X's `lib/77bit/packjt77.f90` holds a message in `character*37`, and the longest in the corpora is 29. The DXpedition rewrite only shortens a message. A longer text is cut and counted in `too_long`, and none is expected.

**The record keeps text, not the 77-bit payload**, because a hashed call names a station only through the hash table as it was in that slot.

**The slot follows `DECODE`'s rule.** It is 0 for a slot counted on an unset clock, or before the clock was set, and no page places such a record in time. The reason is that a slot kept as counted from boot dates its decode in 1970: with the decodes made before the browser set the clock kept that way, the card's history began at 00:00z (bench, 2026-11-28).

### One writer, no lock

The main loop is the ring's one writer, and it answers every read of it, the `HEARD_PAGE` message ([sidekick.md](sidekick.md), **Port A**). The ring therefore takes no lock.

It is cleared once at boot, before decoding starts. Its cost on the main loop is reported by each slot's `HEARD` console line (**Slot lines**).

### A decode's id, and answering a reply

A decode's id is its record's `seq`. Each decode is added to the ring first, and is sent to the sidekick with the `seq` it was given. `POST /api/queue/reply` names that id.

The reply's decode is rebuilt from the record:

- its text, split into fields as the decoder splits it;
- its SNR and offset;
- its channel, from the dial and the mode;
- whether it was addressed to us, judged from the station's call now;
- whether its sender was recently worked, judged from the log now.

The slot's parity is a flag in the record (`kHeardOddSlot`), because a slot counted before the clock was set is kept as 0.

So any decode the ring still holds can be answered, and nothing else is kept for a reply. How old a decode may be answered is the page's rule, not the ring's ([webapp.md](webapp.md), **Operate**, `slotReplyOpen()`).

The ids restart from 1 at a restart. One of the station's own transmissions takes a `seq` too, so ids are not consecutive.

**Why not a separate list of recent decodes.** A list of the last 64 decodes was what a reply looked in. On a station listening to four channels, that was about 20 s of a busy evening, less than the two slots the page offers a reply for. A tap on a decode of the slot before was refused as "unknown decode" (bench, 2026-12-18, about 45 decodes every 15 s).

### Found by sender

A call's decodes can be read newest first without a scan. A table of 16,384 calls names each call's newest record, and each record names its sender's record before it. A link to a record that has been written over ends the walk. The sender is the decode's `field2`, the same field the worked marks look up.

- A lookup probes at most 64 slots of the table.
- A new call with no free slot takes the stalest one. A call still in the ring that loses its slot this way cannot then be found by call, and `evicted` counts it.
- An unresolved `<...>` sender is kept, but found by no call.
- Only the sender is indexed. A decode calling a station is not on that station's card.

### The summary

One function, `heard_ring_summary()`, summarises what a filter matches, for the callsign card:

- **Per band and mode**, newest first and at most 8: the count, first and last heard, and the SNR now, its median and its best.
- **Per UTC hour**: the median SNR of each of the ten hours ending on the ring's newest timed decode. The card draws this as its trend.
- **Where the history starts**: the oldest timed decode the ring holds (`since`), and whether older ones were written over.

The medians are exact. One walk puts the call's SNRs in a scratch buffer and sorts them.

### Who reads it

- **The callsign card** reads a call's decodes ([webapp.md](webapp.md), **The callsign card's heard section**).
- **Operate** reads the part of its two minutes that the sidekick's snapshot does not hold ([webapp_decodes.md](webapp_decodes.md), **Decode rows and tap to reply**).

Each row read goes out with what the log knows of its sender at the time of the read, so a station worked after it was heard reads as worked. The sender is split from the text for this.

### The station's own transmissions

The station's own transmissions are in the ring too (maintainer, 2026-11-28). Each gets one record when it ends, holding:

- its message;
- its slot, counted in its mode's slots;
- the dial and offset;
- the `kHeardTx` flag, and how it ended: sent whole, stopped, or not keyed. Stopped covers an operator's Stop, SWR protection and the watchdog, all of which go through the cancel or trip paths.

Such a record has no sender, so no call finds it and no summary counts it. Operate shows these records as sent lines ([webapp_decodes.md](webapp_decodes.md), **What we sent**).

**In the code**

| What | Where |
| --- | --- |
| The ring, its record and its counters | `HeardRecord`, `too_long`, `evicted`, `components/heard_ring/include/heard_ring.h` |
| The P4's buffers: 65,536 records, 16,384 calls | `kHeardRecords`, `kHeardCalls`, `components/decode_pipeline/decode_pipeline.cpp` |
| Adding each decode as it goes to the sidekick | `apply_slot_result()`, `decode_pipeline.cpp` |
| The slot a record keeps | `porta_proto_dated_slot_idx()`, `components/porta_proto/porta_proto.c` |
| Clearing the ring at boot | `porta_p4_adif_register()`, `poe_p4/main/porta_host.cpp` |
| Finding a reply's decode | `find_decode_for_reply()`, `decode_pipeline.cpp` |
| Rebuilding the decode from a record | `heard_reply_line()`, `components/decode_pipeline/include/heard_reply.h`; host-tested by `host_test_heard_reply` |
| The page's rule for how old a decode may be answered | `slotReplyOpen()`, `webapp/app/op_decodes.js` |
| The summary | `heard_ring_summary()`, `heard_ring.h` |
| What the log knows of a row's sender | `station_worked()`, `porta_host.cpp`; the sender split by `decode_fields_fill()` |
| Recording a transmission | `decode_pipeline_heard_tx()`, called from `heard_note_tx()`, `poe_p4/main/tx_scheduler.cpp` |

## Measuring decode yield on the air

The bench measures time. Any change that claims to decode *more* is measured on the air, by the procedure in this section, and not by impression.

- **The metric is unique decodes per slot.** Not total rows.
- **A/B at the same time of day, never the same evening.** Band conditions move faster than any change we would make.
- **Build the comparison version in a separate worktree**, so the two arms are not one tree at two times.
- **Full chip erase before each flash.** NVS carried over has changed behaviour between arms before.
- **60 slots (15 minutes) per arm.** Report the mean and the standard deviation, not the mean alone.
- **Change one thing at a time.**

The standard deviation is what stops a false result. In one independent project on this decoder, two arms averaged 15.38 decodes per slot each, with σ 5.70 against 6.65. A suspected regression turned out to be band fading.
