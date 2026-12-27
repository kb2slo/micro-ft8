# Autoseq: the QSO queue and the slot cycle

Autoseq, the station's automatic sequencer, decides what the station transmits next. It replies to stations that call us, works the stations the operator picks, sends the CQ, bounds how many times each message goes out, and logs each QSO. This document covers its queue, a contact's states, where entries come from, tries, the slot cycle, logging, and the inactive zone. Clock and slot timing are in [time.md](time.md).

Three ideas organise this area:

1. **One queue, and only its head transmits.** Every contact, and the CQ, is an entry in one sorted array. The entry at the front is the only one that goes on the air.
2. **A decode only arms; the slot boundary transmits.** Decodes and the operator change the queue. A separate cycle keys the radio at a slot boundary, then advances the entry that went out.
3. **Every message is counted, and a used-up contact is parked, not forgotten.** Each message goes out a bounded number of times. An entry whose details are still worth keeping is then parked for a while, so a late reply still finds them.

**Terms.** The terms every doc shares (main board, sidekick, Port A, QMX, HL2, FT8 and FT4, QSO, slot, CQ, dial) are defined in [system.md](system.md), **Terms**. A channel, which is a dial and a mode, is defined under **The queue**.

- **DX** is the other station of a QSO, and **our call** is the station's callsign.
- A **decode** is one message the receiver decoded in a slot. Its **offset** is its position in Hz above the dial.
- A slot's **parity** is whether it is even or odd. The two stations of a QSO transmit in opposite parities.
- A **grid** is a four-character locator such as `FN42`. A **report** is a signal-to-noise figure in dB such as `-12`, and an **R+report** such as `R-12` also acknowledges the report received. **RR73** (or **RRR**) and **73** close a QSO.
- **TX1** to **TX6** are WSJT-X's numbers for the standard messages of a QSO (**States and messages**).
- **WSJT-X** is the reference FT8 program. **Mini-FT8** is the project this code descends from, and **DX-FT8** the transceiver whose sequencer was ported.
- A **touch**, or tap, is the operator choosing a decode in the web app to call the station that sent it. **Tail-ending** is calling a station by answering the last message of its QSO with someone else.
- A **Station key** is one of the station's settings, such as `tries`, written over Port A. **Skip TX1** is the setting that opens a QSO with a report in place of our grid.
- **CAT** is the control link to the radio. Besides a message, three things key it: **Tune**, a steady carrier; an **SWR sweep**, which measures the antenna's match; and an **amplifier prime**, a short carrier that sets an amplifier's band ([radio.md](radio.md)).
- **Tries** are transmissions of one message, counted against a limit (**Tries**).
- The **head** is the entry at the front of the queue, `queue[0]` in the code's comments.
- An entry is **parked** when it moves to the inactive zone and **revived** when a decode brings it back. It is **evicted** when it is removed outright. The operator **drops** an entry with the × on its row, which evicts the CQ and parks a QSO.
- To **arm** a transmission is to copy the head's message for the next slot. The **trigger** keys it, and the **tick** runs after it ends (**The slot cycle**).

After each slot the main loop passes the decodes addressed to us to autoseq. Each one advances the entry of the station that sent it, revives that station's parked entry, or creates a new entry. The operator adds entries from the web app: a touch arrives over Port A as `QUEUE_REPLY`, and Call CQ as `CQ_CALL`. Autoseq sorts the active entries and renders the head's message. The slot cycle arms that message, and at the next slot boundary of the entry's parity the trigger keys the radio. A transmission that starts an RR73 or a 73 logs the QSO. After the transmission, the tick counts a try against the entry that went out: the entry stays to resend, is parked, or is removed. A parked entry returns when its station is decoded again, and expires otherwise. Each change to an entry goes to the web app as a `QUEUE_ENTRY` event, and a drop comes back as `QUEUE_CANCEL`.

```mermaid
flowchart TD
    decodes["Decodes addressed to us<br/>after each slot"]
    touch["A touch on a decode<br/>QUEUE_REPLY"]
    cq["Call CQ<br/>CQ_CALL"]
    app["Web app's queue"]
    subgraph engine["Autoseq engine"]
        active["Active zone<br/>sorted, the head transmits"]
        parked["Inactive zone<br/>parked entries"]
    end
    subgraph cycle["Slot cycle"]
        arm["Arm<br/>the head's message"] --> trigger["Trigger<br/>at the slot boundary"]
        trigger --> tx["Transmit"]
        tx --> tick["Tick<br/>counts the try"]
    end
    decodes --> active
    touch --> active
    cq --> active
    active --> arm
    tick -- "resend" --> active
    tick -- "park" --> parked
    tick -- "remove" --> gone["Removed"]
    parked -- "its station is decoded again" --> active
    parked -- "expires" --> gone
    tx -- "RR73 or 73 starts" --> log["QSO logged"]
    active -- "QUEUE_ENTRY" --> app
    app -- "QUEUE_CANCEL" --> active
```

The engine is a component, `components/autoseq/`, and `components/autoseq/include/autoseq.h` is its API. The slot cycle that drives it is board code, `poe_p4/main/tx_scheduler.cpp`. The engine is a port of the DX-FT8 transceiver's `autoseq_engine.c`, and that lineage is where the two ordering rules under **The slot cycle** come from.

## The queue

Autoseq keeps every contact, and the CQ, as an entry in one array, `s_queue`. This section covers how the array is laid out, which entry transmits, how entries are ordered and identified, and the channel each entry runs on.

### One array, two zones

The array holds 30 entries (`AUTOSEQ_MAX_QUEUE`), one for each contact, in two zones:

- The **active zone** grows from index 0. Its entries are the ones that transmit.
- The **inactive zone** grows from the back. It holds parked entries: contacts that ran out of tries but whose details are worth keeping (**Inactive zone**).

The two zones share the free space between them. When they meet, a new entry evicts the oldest parked one. A parked entry also expires a fixed time after it was parked (**Inactive zone**).

### Only `queue[0]` transmits

The head of the active zone is the only entry that goes on the air. When a transmission starts, autoseq records the head's ID as the entry on the air, and logs its QSO if the message closes one (**Logging**). The head's message text is rendered into one buffer, and the slot cycle reads its next transmission from that buffer. Every public call that can change the head refreshes the buffer, so an empty queue and an empty buffer always go together.

### Sort order

The active zone is sorted by three rules, in order. After a sort, the idle entries at the front are removed.

1. An IDLE entry, a finished one, sorts first, so that it is removed.
2. Then entries sort by state, the one furthest along first: SIGNOFF, ROGERS, ROGER_REPORT, REPORT, REPLYING, CALLING. A QSO near completion goes before a new one, and the CQ comes last.
3. **Within one state, the entry with fewer tries sent goes first.** Contacts at the same stage take turns, so that one does not use all its tries while the others wait.

**Channel does not sort.** A queued CQ stays last when the operator taps a reply on another channel, for example an FT8 CQ and an FT4 reply. The reply goes first, and the CQ resumes after it in the CQ's slots. This ran on the air on 2026-11-08: a CQ, an FT4 reply's three tries, an FT4 QSO from a station that called, then the CQ again. The alternative was to pause or cancel the CQ. Keeping it is the least surprise, and costs the CQ only the slots the reply uses.

**The queue is sorted only on the call paths that need it:** after decodes, after a touch and after a parked entry is revived, but not after the tick (`autoseq_tick()`). A tick removes only the entry it advanced, and only if that entry finished, so the turn-taking of rule 3 takes effect at the next decode.

### Stable IDs

Each entry gets an `entry_id` when it is created. The ID is never reused within a boot, and it travels with the entry as the array re-sorts. Port A's `QUEUE_ENTRY` and `QUEUE_CANCEL` address an entry by this ID, because the browser's snapshot of the queue and the live order can disagree by the time a cancel arrives ([webapp.md](webapp.md), **Screens**).

### Each entry runs on one channel

An entry's channel is the channel of the decode it came from, or the one Call CQ named.

**A channel is its dial and its mode** (maintainer, 2026-11-20). The dial is the RF frequency in Hz that the channel's audio offsets count from: 14.074 MHz for FT8 on 20 m and 14.080 MHz for the FT4 beside it, 7.0475 MHz for FT4 on 40 m, below FT8's 7.074 MHz. Band is derived from the dial wherever it is needed, in the log and in the recently-worked check. Two channels are the same only when both the dial and the mode match, so two FT8 channels in one window, or several HL2 bands, need no other identity.

The channel is part of how an entry is found and what it does:

- **Matching.** A decode, a touch and the revival of a parked entry each match an entry by call *and* channel. One station worked on FT8 and on FT4 is therefore two QSOs, as POTA, the award programme for parks, and the other awards count them. An FT8 report never advances the FT4 QSO, and a touch on one channel leaves a QSO with that station on another channel alone.
- **Slots.** The entry's slot parity counts the slots of its channel's mode, and an FT4 entry goes out in FT4's periods (**The slot cycle**). Rotate stays within one channel (**Dropping an entry, and Rotate**).
- **Transmitting and logging.** The transmission that autoseq hands the board carries the channel, and so does the QSO it logs: the log's mode and frequency are the channel's mode and dial.
- **Recently worked.** The recently-worked check (**Where entries come from**, step 3) is asked for the decode's channel, its band and mode, as POTA counts a contact. A station just worked on FT8 can therefore start a QSO on FT4.
- **On the wire.** Port A's `QUEUE_ENTRY` names an entry's channel, in its `mode` and `dial_hz` fields.

### The station's channels

The station's channels are every channel of the list in force, the Station key `channels`, each at its dial. They are on the radio's band and on any other band the radio's receive source places ([decode.md](decode.md), **Channels**). The receive plan is those channels as the radio's receiver carries them at the moment, with the dial the radio is set to for them. The channels count only **while the radio reports the plan's dial**, which on a QMX may be no channel's dial ([radio.md](radio.md), **The QMX's receive output**). A decode reaches autoseq only on a channel the station listens to.

**A QSO stays on the channel it began on, whichever band.** A reply to a decode from another band that an HL2 listens to, and a station that calls us there, are queued on that channel. The transmission goes out on the channel's dial, the HL2 puts that band's low-pass filter in line ([hl2.md](hl2.md), **Safety**, 12), and the QSO is logged with the channel's band and frequency. Call CQ can be on any of the station's channels on a band that is not receive only (**Call CQ**, below).

**A dial moved by hand belongs to no channel** (maintainer, 2026-11-20). While the radio reports any dial but the plan's, after a knob turn or a frequency it refused, three things hold:

1. Nothing is listened to.
2. Call CQ and a reply are refused with "Radio's dial was moved off 14.074 MHz".
3. Once that has held for 2 s (`kChannelGoneMs`), every queue entry on a channel the station does not listen to ends as a drop ends it: the CQ is removed and a QSO is parked. One line goes to the console and the sidekick's log: "Radio's dial was moved off 14.074 MHz: CQ ended, 1 queued QSO(s) parked".

None of this applies while the station itself moves the dial: during a transmission (including the retune for FT4 on 40 m within it), an amplifier prime, or an SWR sweep.

Decodes keep their true frequency throughout ([radio.md](radio.md), **The dial a decode was heard on**). Once the radio is back on the dial, a parked QSO is revived by its station's next decode, if that comes before the entry expires. **The main board never retunes back by itself:** the QMX reports its dial after our commands as well as after a knob turn, and the radio's report stays the truth.

**A channel the operator removes from the list** ends its entries by the same check ([webapp_operate.md](webapp_operate.md), **Band and frequency**). The app also cancels those entries itself, after asking. Entries on every channel that stays are left alone.

**A transmission on the air on a channel removed is cut at once,** whatever the page did first (maintainer, 2026-12-17). A `channels` or `rx_only_bands` write can take the channel on the air out of the channels listened to, or make its band receive only. Such a write ends that entry and unkeys the radio, as a drop of the entry on the air does, and logs "TX on 14.080 MHz stopped: the channel is no longer transmitted on". The same write does two more things:

- It takes Tune off such a channel too, including when the write also moves the radio's dial. The page's confirm says so: "stops the transmission on the air".
- It cancels an amplifier prime in flight on a band the write leaves the station not transmitting on, whether the band was removed or made receive only.

A write that moves the radio's dial while Tune is on a channel the write keeps is refused instead, with "Tune is on". The carrier would otherwise be moved under the operator, who stops Tune first.

### A receive-only band

The Station key `rx_only_bands` names the bands the station never keys on. It is how the operator keeps the transmitter off a band the antenna does not suit. The key is a list of bands, such as "80 30", kept per radio, and a band may be in it whether the station listens to it or not.

Receive only belongs to the band, not to a channel. The reason is the antenna, and an SWR sweep asks about frequencies that are on no channel.

Everything that keys the radio asks, and is refused with "80m is receive only":

- Call CQ;
- a tap on a decode;
- Tune;
- an SWR sweep with a point in the band;
- the start of a transmission, for an entry queued before the band was made receive only.

The amplifier prime is never on such a band, and a prime in flight on a band that stops transmitting is cancelled (**The station's channels**, above).

A call to us on a receive-only band is decoded and shown, and starts no QSO. An entry already queued on a band made receive only ends as an entry on a removed channel does, and a transmission on the air there ends at once (**The station's channels**, above).

The page sets the key from each band's **TX** / **RX only** chip in the radio drawer ([webapp_operate.md](webapp_operate.md), **Band and frequency**).

**In the code**

| What | Where |
| --- | --- |
| The queue, its zones and the buffer for the head's message | `s_queue`, `s_tx_msg_buffer`, `components/autoseq/autoseq.cpp` |
| An entry, with its channel, ID and slot parity | `QsoContext` (`channel`, `entry_id`, `slot_id`), `components/autoseq/include/autoseq.h` |
| Recording the entry on the air, and logging it | `autoseq_on_tx_starting()`, `autoseq.cpp` |
| Rendering the head's message | `refresh_tx_msg_buffer()`, `autoseq.cpp` |
| Reading the head's message for the next transmission | `autoseq_fetch_pending_tx()`, `autoseq.cpp` |
| The sort order, and removing idle entries after a sort | `compare_ctx()`, `sort_and_clean()`, `autoseq.cpp` |
| A channel | `RxChannel`, `components/decode_types/include/decode_types.h` |
| The channel, and with it the mode, of the transmission handed to the board | `AutoseqTxEntry::channel`, `autoseq.h` |
| Host test of entries by channel, the station's channels, and the dial a transmission goes out on | `host_mock/test_channel_entries.cpp` |
| Whether the station listens to a channel, as host-tested | `station_listens()`, `components/autoseq/include/station_channel.h` |
| The same question on the main board, and a channel's place in the receive plan | `station_listens_now()`, `poe_p4/main/porta_host.cpp`; `rx_plan_channel_of()`, `poe_p4/main/main.cpp` |
| Passing a decode to autoseq only on a listened channel | `decode_pipeline_set_channel_listened()`, `components/decode_pipeline/decode_pipeline.cpp` |
| Transmitting on the channel's dial | `station_tx_dial_offset_hz()`, `station_channel.h`; `tx_plan()`, `components/radio_control/include/tx_timing.h`; `tx_start()`, `poe_p4/main/tx_scheduler.cpp` |
| Ending entries on a channel that is gone, after the 2 s | `channel_gone_tick()`, `kChannelGoneMs`, `tx_scheduler.cpp` |
| Cutting a transmission on a removed channel | `cut_what_is_ended()`, `porta_host.cpp`; `tx_scheduler_on_air_channel()`, `tx_scheduler.cpp` |
| The receive-only refusal | `station_rx_only_refusal()`, `components/station/station.cpp` (host-tested); `porta_p4_station_rx_only_refusal()`, `porta_host.cpp`; the guard at the start of a transmission is in `tx_start()` |
| The band an amplifier prime may use | `station_tx_band()`, `station.cpp` |

## States and messages

Each entry moves through a small set of states, and one table, in `apply_table()`, decides every move. This section gives the states, how a received message is classified, the table, and where the report we send comes from.

A contact's state is **what we last sent**. Its `next_tx` field is what we send next. In the messages below, `DX` is the other station's call and `ME` is ours.

| State | We sent | Canonical `next_tx` |
|---|---|---|
| CALLING | CQ | `TX_NONE`: text comes from the CQ template |
| REPLYING | TX1 `DX ME GRID` | TX1 |
| REPORT | TX2 `DX ME ±NN` | TX2 |
| ROGER_REPORT | TX3 `DX ME R±NN` | TX3 |
| ROGERS | TX4 `DX ME RR73` | TX4 |
| SIGNOFF | TX5 `DX ME 73` | TX5 |
| IDLE | done | `TX_NONE`; popped |

`TX6`, the CQ, exists in the enum but is never assigned to `next_tx`.

### Classifying what DX sent

A received message is classified by its third field:

| Third field | Classified as | Also sets |
| --- | --- | --- |
| `RR73` or `RRR` | TX4 | |
| `73` | TX5 | |
| A four-character grid | TX1 | the entry's grid, `dxgrid`, if it is still empty |
| `R±NN` | TX3 | the report we received, `snr_rx` |
| `±NN` | TX2 | `snr_rx` |
| Anything else | `TX_NONE` | |

`RR73` is excluded from the grid test, because it matches a grid's shape. A report counts as one only within ±30: a figure outside that range classifies as `TX_NONE`.

**A grid DX sent in this QSO or in the CQ we tapped is the QSO's grid.** A QSO with neither logs the grid DX last sent in any message we decoded, which autoseq asks the board for through a callback. Tail-ending an RR73 or a report therefore logs a grid. So does a QSO whose tapped CQ's entry ran out of tries before DX answered (**Inactive zone**).

That grid comes from the heard-grid table, in `components/decode_pipeline`:

- The table takes a grid only from a standard message, FT8 types 1 and 2, because free text can spell anything.
- The field after the sender must be a Maidenhead square. That is a CQ, with or without a modifier such as `CQ DX` or `CQ POTA`, or a reply to anyone. The decode's field split puts the sender in `field2` either way.
- It keeps one entry per call, for 128 calls, and a full table drops the call heard longest ago. Each entry is kept 4 hours from when the call was last heard.
- Its times are uptime, so a reboot empties it and it never waits on the clock being set ([time.md](time.md)).
- The main loop notes every decode in it and reads it when a QSO logs, so it is not locked ([main_board.md](main_board.md), **Tasks**).

Nothing is filled in when the call was not heard sending a grid. The log row then shows no grid, region or distance. The web app's info-card grid cache is separate: it lives in the browser and never reaches the log.

**Differs from WSJT-X** by decision (operator, 2026-10-23). WSJT-X sets its DX grid only from a grid in the tapped message, and clears it when the base call changes (`widgets/mainwindow.cpp` at `967c85a`, line 9414). Its one fallback is a user's `CALL3.TXT`, which this table stands in for.

### Transitions

Rows are our state and columns are what DX sent. "→ X" means the state becomes X with fresh tries. "keep" means we resend the state's canonical message.

| We are in | DX sent TX1 | TX2 | TX3 | TX4 (RR73) | TX5 (73) |
|---|---|---|---|---|---|
| CALLING | → REPORT | → ROGER_REPORT | → ROGERS | keep | → IDLE |
| REPLYING | keep | → ROGER_REPORT | → ROGERS | → SIGNOFF | → IDLE |
| REPORT | keep | → ROGER_REPORT | → ROGERS | → SIGNOFF | → IDLE |
| ROGER_REPORT | keep | keep | keep | → SIGNOFF | → IDLE |
| ROGERS | keep | keep | → ROGERS (RR73 again) | → IDLE | → IDLE |
| SIGNOFF | keep | keep | keep | → SIGNOFF (73 again) | → IDLE |

**The table is total over (state, received).** Every cell is explicit, and "keep" rewrites `next_tx` to the canonical value. A message that classifies as `TX_NONE` returns before the table and changes nothing. Callers reach the table through `generate_response()`, which applies it and then sets the report we send (**`snr_tx`**, below).

**Reviving an entry restores `next_tx` itself.** Parking an entry clears `next_tx`, and reviving it sets `next_tx` back to the state's canonical value before the table runs. Relying on the table's "keep" is not enough, because a message the classifier cannot place, one with no third field for example, returns before the table. An active entry with `TX_NONE` renders no text, so at the head it would stop every transmission, the CQ's included.

**A new contact enters through the same table.** For a new entry, the table is called with its override flag set. It then first sets the state *before* the one the received message answers:

| DX sent | State set first |
| --- | --- |
| TX1 | CALLING |
| TX2 | REPLYING |
| TX3 | REPORT |
| TX4 | ROGER_REPORT |
| TX5 | ROGERS |

Then it applies the table. A grid answering our CQ lands in REPORT, and a straight report lands in ROGER_REPORT. The new entry takes DX's audio offset, and the slot parity opposite the one DX sent in.

### `snr_tx`

`snr_tx` is the report we send. It is the SNR of DX's latest message, taken whenever our next message carries a report, TX2 or TX3, so a resent report follows DX's latest signal. A touch sets it from the tapped decode, and DX's reply then replaces it.

This is WSJT-X's rule: for FT8 and FT4, its `processMessage()` resets the report from each message the QSO partner sends ("Change report within a QSO").

Once our next message is RR73 or 73, which carry no report, `snr_tx` stops changing. The report logged is therefore the one we last sent, as WSJT-X logs the report from its last transmitted message.

### No Field Day operation

Field Day is an annual contest with its own exchange in place of a report. Autoseq does not sequence it. A tapped `CQ FD` gets an ordinary reply. An exchange sent to us, such as `1B SCV`, is not a message the table knows, so it is ignored and our message goes out again under its tries.

**Differs from Wei's Mini-FT8,** which sends and sequences Field Day exchanges. That is left out here on purpose (maintainer, 2026-11-13), because it was never worked on the air and the received exchange was logged nowhere. Do not port it back.

**In the code**

| What | Where |
| --- | --- |
| Classifying a received message | `parse_rcvd_msg()`, `components/autoseq/autoseq.cpp` |
| The callback that asks for a heard grid | `autoseq_set_heard_grid_callback()`, `autoseq.cpp`; the board's `decode_pipeline_heard_grid()`, `components/decode_pipeline/decode_pipeline.cpp` |
| The heard-grid table | `components/decode_pipeline/include/heard_grid.h` |
| The sender in `field2` | `components/decode_pipeline/include/decode_fields.h` |
| Noting every decode in the table | `decode_pipeline_apply()`, `decode_pipeline.cpp` |
| The transition table, and its caller | `apply_table()`, `generate_response()`, `autoseq.cpp` |
| Clearing `next_tx` on parking, restoring it on revival | `move_to_inactive()`, `reactivate()`, `canonical_next_tx()`, `autoseq.cpp` |
| Test: a revived entry can transmit | `host_mock/test_queue_head.cpp` |
| Test: the report follows each message DX sends, and the one logged is the last one sent | `host_mock/test_called_by_report.json` |
| Test: a tapped `CQ FD` and a Field Day exchange | `host_mock/test_cq_fd_tapped.json` |

## Where entries come from

A queue entry is created in three ways: by a decode addressed to us, by a touch, or by Call CQ. This section covers each, the checks that refuse a touch or a Call CQ, and how an entry leaves the queue by hand. Decodes arrive through one call, `autoseq_on_decodes()`.

### Decodes addressed to us

The decode task hands each slot's decodes to the main loop. The main loop builds the list of decodes whose first field is our call and passes it to autoseq.

**It does so while a transmission is on the air too.** A slot that our transmission overlaps is never decoded ([decode.md](decode.md), **Deaf by overlap**). A decode applied while the radio is keyed was therefore heard before the key went down, on a channel whose decode finished after it. With several channels, that is the usual case for an answer on a channel other than the one transmitting.

When such decodes were held back, a station that answered on 20 m while we called others on 40 m sent its report four slots running and was never answered (on the air, 2026-12-25). The entry on the air is advanced by its tick wherever the sort moves it (**The slot cycle**), and only the arming waits for that tick.

For each decode, autoseq then takes the first of these that applies:

1. It finds an active entry for the sender and applies the table, re-anchoring the entry's slot parity to the decode.
2. It finds a parked entry, revives it with fresh tries, and applies the table. Parked entries that have expired are removed before any lookup, so a stale one is never found.
3. It creates a new entry. A grid or a report starts a QSO. Three kinds of decode do not: `RR73`, `RRR` or `73`, which is a late signoff for a QSO we do not hold; an R+report (**Inactive zone** says why); and any message from a station inside the recently-worked window.

**The recently-worked check sits only at step 3.** Autoseq asks it through a callback, which the main board sets to the log's duplicate window. That window is as long as a parked entry's lifetime (**Inactive zone**). It is asked for that call, in the decode's mode, on the band of the decode's channel ([logging.md](logging.md), **The writer**).

The check must never filter before steps 1 and 2. A QSO is logged when we send RR73. The station's 73, or an R+report it resends because it missed our RR73, therefore arrives after the call is already "recent", and must still reach its entry. Filtering in the decode pipeline did exactly that, and the ROGERS entry resent RR73 on every retry.

The decode list shows recent calls grey and sorts them last, and a touch is never filtered.

### A touch

A touch arrives as Port A's `QUEUE_REPLY`. It names a decode that the heard ring still holds, of any age. The heard ring is the main board's record of recent decodes ([decode.md](decode.md), **The heard ring**). The decode is a row of the list on Operate, the web app's operating screen, within two slots, or one that the callsign card's **Call** chose from what was heard of a station ([webapp.md](webapp.md), **The callsign card calls the station**).

**How old a decode may be called is station policy, and ours is any the ring holds** (maintainer, 2026-12-26). WSJT-X likewise calls from any decode in its window. The card keeps an old message to us from being answered as a live exchange.

A decode heard on a channel that is not in the receive plan is refused with "not a channel the station listens to", because the entry would go out on that channel. Otherwise:

- If that call is the head, in any state from REPLYING to SIGNOFF, the touch is ignored, with "QSO in progress".
- If not, every entry for that call, active or parked, is removed and a fresh one is created.
- A decode addressed to us enters through the table. Anything else, a CQ or a tail-ended RR73 or 73, starts in REPLYING sending TX1, or in REPORT sending TX2 when Skip TX1 is on.
- The new entry is moved to the front. While a transmission is on the air it goes behind the head instead, so the transmission in flight is not displaced.

### Nothing transmits without a callsign

The station's call must be a real one before anything keys the radio (maintainer, 2026-11-20). A new station's `YOURCALL`, `NOCALL`, and anything that is not 3 to 13 letters, digits and `/` with at least one letter and one digit, all fail the test. A call that fails has three effects:

- Call CQ, a reply, Tune and an SWR sweep are refused with "No callsign set".
- The amplifier prime on a band change is skipped.
- As the last guard, the slot of an entry that was queued before the call was cleared is skipped. The entry goes out once a real call is set.

### Refused unless the radio is ready

Call CQ and a reply are refused unless the radio is ready. The checks run in order: a callsign is set, then CAT is up, audio is arriving, and the decoder is running. The reason is given in the radio bar's words: `No callsign set`, `No radio`, `CAT not ready`, `no audio from the radio` or `Not decoding`.

Without this check, an entry queued with no radio has each slot skipped as "CAT not ready". A skipped slot uses no try, so the entry never ends, and it keys by itself when a radio is plugged in, however much later (bench, 2026-11-12).

An entry already queued when the radio is lost is ended at that moment: the CQ ends and every QSO is parked. The same happens on a second SWR trip in a row. Nothing therefore keys by itself when the radio returns. A parked QSO is still revived by its station's next message, once the radio is back and decoding.

### Call CQ

Call CQ arrives as Port A's `CQ_CALL`, which names a channel by its mode and dial. It queues one CQ entry on that channel, in the slots of the channel's mode, with the CQ default's tries (**Tries**).

- **Which channel.** The channel is any of the list's, on whichever band. The page offers each channel on a band that is not receive only ([webapp_operate.md](webapp_operate.md), **The CQ row**), and nothing else about the CQ is configured.
- **Refusals.** A channel the station does not listen to is refused: with "FT4 is not decoded", or with "not a channel the station listens to" for a dial that a page holds from before a band change.
- **One CQ.** Only one CQ is ever queued, on any channel. A second Call CQ is refused and leaves the first as it is.
- **FT4.** An FT4 CQ counts its tries as an FT8 one does, one try for each transmission, so its tries end in half the time.
- **Text.** The CQ's text is rendered from a template each time the head's message is refreshed, so a change of call, grid or modifier applies to a CQ already queued.

### The CQ's modifier

A CQ is `CQ [modifier] call grid`, which is a standard message whatever the modifier. `CQ DX K1ABC FN42` is an example, and it is how WSJT-X sends a directed CQ.

The modifier is the Station key `cq_mod`. It is empty for a plain CQ, and otherwise one to four letters or three digits, which is what the message can carry. The main board refuses any other value, so every CQ carries our call and grid.

Settings › Station offers DX, POTA, SOTA and QRP by name and takes any other valid modifier ([webapp_settings.md](webapp_settings.md), **Settings › Station**). Starting an activation sets POTA or SOTA ([logging.md](logging.md), **The CQ's modifier follows the activation**). An end-to-end test round-trips `CQ DX`, `CQ HI` and `CQ 123` through the encoder and the decoder.

**No free-text CQ and no free-text message.** A free-text CQ sends its text alone, with no call or grid, so it cannot be answered and does not identify the station. The engine has neither it nor a one-shot free-text entry, which nothing could enqueue. **Differs from Wei's Mini-FT8,** which has both: do not port them back. A one-shot message would return with the SOTAmat self-spotting idea (row [zdk3](../roadmap/ideas.md#zdk3)).

### Dropping an entry, and Rotate

The × on a row of the web app's queue arrives as Port A's `QUEUE_CANCEL` and drops that entry. A CQ is removed outright. A QSO moves to the inactive zone, so a late reply finds its details. What a drop does to a transmission that is armed or on the air is under **A queue cancel**.

Rotate moves the head behind the other entries of the same parity, and the same channel, at the front of the queue (`autoseq_rotate_same_parity()`, `autoseq.cpp`). Nothing on the main board or in the web app calls it.

**In the code**

| What | Where |
| --- | --- |
| Handing a slot's decodes addressed to us to autoseq | `autoseq_on_decodes()`, `components/autoseq/autoseq.cpp`, called from `decode_pipeline_apply()` |
| Queueing decodes while a transmission is on the air | `to_me_gate()`, `components/decode_pipeline/include/to_me_gate.h` |
| The three steps for one decode | `on_decode()`, `autoseq.cpp` |
| The recently-worked callback | `autoseq_set_recent_qso_callback()`, `autoseq.cpp`; the board's `decode_pipeline_recently_logged()`, `components/decode_pipeline/decode_pipeline.cpp` |
| Test: the check blocks only new QSOs | `host_mock/test_recent_qso.cpp` |
| A touch | `autoseq_on_touch()`, `autoseq.cpp`; `porta_host_queue_reply()`, `poe_p4/main/porta_host.cpp` |
| The callsign test | `tx_call_ok()`, `components/radio_control/include/tx_ready.h`; `porta_p4_station_call_ok()`, `porta_host.cpp` |
| The last guard on a slot with no callsign | `tx_start()`, `poe_p4/main/tx_scheduler.cpp` |
| The radio-ready test, and where it is asked | `tx_ready_refusal()`, `tx_ready.h`; `porta_host_cq_call()` and `porta_host_queue_reply()`, `porta_host.cpp` |
| Ending the queue when the radio is lost | `radio_lost_tick()`, `tx_scheduler.cpp` |
| The CQ's text | `generate_cq_text_into()`, `autoseq.cpp` |
| Setting the modifier, and what a modifier may be | `autoseq_set_cq_modifier()`, `autoseq.cpp`; `station_cq_mod_ok()`, `components/station/station.cpp` |
| Refusing any other modifier | `porta_host_config_set()`, `porta_host.cpp` |
| Test: CQs with a modifier through the encoder and decoder | `tests/tx_e2e/test_l1_encoder.cpp` |

## Tries

Every queue entry counts its transmissions, called tries, against a limit, so nothing the station sends by itself goes out without bound. One function, `entry_try_limit()`, works out an entry's limit: the count the operator gave that entry if there is one, and otherwise the station's default for its kind, which it caps for an opening call.

### What a try counts

An entry holds the number of tries it has sent and its limit. What the count covers depends on the kind of entry:

- **A QSO's count is per step.** Each state change starts the count over, so the limit bounds how many times each message goes out. At the limit the entry ends as the tick says (**The slot cycle**): it is parked once reports are exchanged, and evicted otherwise.
- **A CQ's count is the whole CQ.** Each CQ sent uses a try, an answer gives none back, and at its limit the CQ ends. The CQ sorts below every QSO, so an answer is worked first and the CQ then resumes with the count it had.

### The two defaults

Two Station keys hold the defaults, one for each kind of entry:

| Station key | What it bounds | Range | Default |
| --- | --- | --- | --- |
| `tries` | Each message of a QSO | 1–20 | 6 |
| `cq_tries` | The whole CQ: what a Call CQ starts with | 1–99 | 10 |

The keys are separate because they count different things: six QSO tries are six transmissions of one message, while six CQs are three minutes of calling on FT8 (maintainer, 2026-12-07).

A change to a default applies at once to every entry of its kind that has no count set on it, and never to the other kind. The main board refuses a value outside either range.

### The opening call

An opening call is the REPLYING step: our grid, sent to a station that has not answered us. Because answers to a repeated opening call fall off fast (**Measured**, below), it is capped: it takes `min(tries, 4)`. Every later step takes all of `tries`.

The cap is a constant, not a setting (maintainer, 2026-12-07). A count set on the entry overrides the cap, so an operator can still call a station more often. An opening call that starts in REPORT, with Skip TX1 on, is not capped.

### An entry's own count

The operator can set a count on a single entry, from the count on its row in the web app, which sends Port A `QUEUE_TRIES`. The ranges are those of the two defaults, and 0 returns the entry to the default.

The entry's count carries across its steps and a revival, and a change of the default leaves it alone. Only an active entry can be changed. A parked entry is not addressable, so raising a count never revives one.

### Lowering a count

Lowering a count to the tries already sent ends the entry as its last try would. Lowering the default does the same to each entry that follows it.

- An entry that is not on the air ends at once.
- The entry on the air ends at the tick after its transmission, and that try still counts.

A cancelled transmission is not on the air (**A TX cancel**), so lowering the count after a Stop ends the entry at once.

### The CQ's parity

Call CQ picks the CQ's parity, which is the period, even or odd, that the CQ goes out in. It takes the first of these that applies:

1. The parity of an active QSO on the CQ's channel, so the CQ keeps the period the station already uses there. A QSO on another channel does not decide it, because another channel's parity counts other slots.
2. The slot of the CQ's mode that is under way, if the trigger can still key it: the slot is inside the trigger's window, and is not one a cancel or a skip refused (**The slot cycle**).
3. The next slot.

The main board picks, because it holds the slot clock.

The operator can move the CQ to the other period, with Port A `QUEUE_PARITY`. That is for a strong station nearby. The same request for a QSO is refused, because a QSO's parity is set by the station it works.

### The whole QSO's bound

Because tries start over at each step, a QSO's whole life is bounded too. It makes at most 40 transmissions, every step and revival counted, and then it ends and is not parked ([radio.md](radio.md), **The TX watchdog**).

### Every message has a count

**Differs from WSJT-X,** which repeats a message, a CQ included, until the operator acts or its Tx watchdog stops it. Here every message has a count, a CQ included (operator decision, 2026-10-14), and the CQ's count has a separate key.

### Measured

How often a repeated opening call is answered, from the maintainer's WSJT-X log of mid-2026, 449 runs. The log is not kept.

| Opening call | Answered |
| --- | --- |
| The first | 9.1% |
| The fourth | 1.4% |
| The fifth or later | none of 55 |

**In the code**

| What | Where |
| --- | --- |
| An entry's tries sent, and its limit | `QsoContext::tries_sent`, `QsoContext::try_limit`, `components/autoseq/include/autoseq.h` |
| The limit of an entry | `entry_try_limit()`, `components/autoseq/autoseq.cpp` |
| Starting the count over at a state change | `set_state()`, `autoseq.cpp` |
| The defaults and the ends of their ranges | `AUTOSEQ_TRIES`, `AUTOSEQ_CQ_TRIES`, `AUTOSEQ_TRIES_MAX_QSO`, `AUTOSEQ_TRIES_MAX_CQ`, `autoseq.h` |
| Setting the defaults | `autoseq_set_tries()`, `autoseq_set_cq_tries()`, `autoseq.cpp` |
| Refusing a default outside its range | `porta_host_config_set()`, `poe_p4/main/porta_host.cpp` |
| The opening call's cap | `AUTOSEQ_OPENING_TRIES`, `autoseq.h`; applied in `entry_try_limit()` |
| A count set on one entry | `autoseq_set_entry_tries()`, `autoseq.cpp`; kept in `QsoContext::tries_custom` |
| Ending an entry whose tries are used | `retire_used_up()`, `autoseq.cpp` |
| A cancelled transmission is not on the air | `autoseq_on_tx_cancelled()`, `autoseq.cpp` |
| The parity Call CQ picks | `autoseq_cq_parity()`, `autoseq.cpp`; asked by `tx_scheduler_call_cq()`, `poe_p4/main/tx_scheduler.cpp` |
| Moving the CQ to the other period | `autoseq_set_cq_parity()`, `autoseq.cpp` |

## The slot cycle

The slot cycle turns the queue into transmissions. It ticks the entry that has just transmitted, arms the next one, and starts the armed transmission (TX) at the right moment of the right slot. It is one function, `check_slot_boundary()`, which the main board runs on every pass of its main loop.

The cycle counts slots in the armed entry's mode: FT4's 7.5 s periods for an FT4 entry, and FT8's 15 s slots otherwise. The transmission goes out in that protocol. Where an FT4 transmission lands is in [radio.md](radio.md), **TX timing on a QMX**.

Each pass does three things, in order:

1. **Tick after TX.** A transmission that has finished gets its tick.
2. **Arm.** If nothing is armed, the head of the queue is armed.
3. **Trigger.** The armed transmission starts when its slot allows.

### The tick after a transmission

A transmission has finished when the mark set at its start is still set and no transmission is active. The cycle then calls `autoseq_tick()` once.

An FT8 transmission's tones last 12.64 s and start half a second into the slot. The tick therefore lands about 13 s in, before the next boundary and not at it ([radio.md](radio.md), **TX timing on a QMX**). What the tick does to the entry is under **What the tick does**, below.

### Arming

If nothing is armed and no transmission is in flight, the cycle arms the head of the queue. Two other paths arm as well:

- The main loop arms after applying each slot's decodes, an empty slot's included, so a quiet band cannot stall the CQ.
- A change the operator makes to the queue (Call CQ, the CQ's parity, an entry's tries) re-arms at once, unless a transmission is on the air.

### The trigger

The cycle starts the armed transmission when all of these hold:

- the slot's parity matches the entry's;
- less than 4/15 of the slot has elapsed, which is 4 s for FT8 and 2 s for FT4;
- no transmission is on the air;
- no decode is running, for an entry on the station's channel;
- the previous slot's decode has been applied;
- the slot is not the one a TX cancel landed in (**A TX cancel**), and not one that was skipped (**A slot that cannot be keyed is skipped, not counted**).

The trigger also waits for an amplifier prime in flight, and for the radio to settle after its last transmission ([radio.md](radio.md), **Prime an RF-sensing amplifier on a band change**).

**The previous slot's decode** is that of the channel the entry goes out on. The channel is found by its place in the receive plan and counted in that channel's slots: for an FT4 entry it is the FT4 channel's previous period, not FT8's slot. The decode counts as applied when the channel's applied index is at least `slot_idx − 1` and no decoded slot of that channel is still waiting for the main loop. An entry on no channel of the plan is not keyed.

**A decode in progress** holds back only an entry on the station's channel, the one that steps the clock ([decode.md](decode.md), **Channels**). A reply on another channel has its channel decoded first and the station's after it, which can run past the boundary. Waiting for that decode keyed the reply seconds late (bench, 2026-12-17: 18 tones late on 20 m beside 40 m).

**The cancel and the skip** are each held as the time their slot ends, not as a slot index, so they hold whichever mode is armed next.

### The head check before the trigger

Before the trigger, the cycle checks that the armed transmission is still the head of the queue, by comparing `entry_id`s.

- **A different entry is at the head.** Any queue change that did not re-arm leaves the armed transmission behind, such as a Port A `QUEUE_CANCEL` that arrives between the decode and the slot. The cycle discards the armed transmission and re-arms from the queue.
- **The same entry is at the head.** The cycle copies the entry's text again from the buffer for the head's message, and does not trust what was armed. Changing the CQ's modifier, the `cq_mod` setting, renders a queued CQ's text again without changing its `entry_id`. A switch made after the slot armed therefore still goes out in that slot, and the stale text is not keyed.

### A slot that cannot be keyed is skipped, not counted

Starting a transmission can fail before the radio is keyed. The start then reports the slot as skipped and gives a reason. A slot is skipped when:

- the clock is unset ([time.md](time.md));
- the radio is not ready;
- the radio refuses to begin the transmission;
- the CPFSK start, which hands the radio the whole waveform, fails with anything but `ESP_ERR_NOT_SUPPORTED`, which is the answer of a radio that is keyed tone by tone;
- an SWR sweep has the radio;
- the tones fall outside 100 Hz to 10 kHz from the dial.

The tone range catches a wild offset. It is not a band table, because the frequency is the operator's. 40 m's FT4, which is below FT8's dial, is not out of range: it retunes instead.

The guards in earlier sections skip a slot in the same way: no callsign set (**Where entries come from**) and a receive-only band (**A receive-only band**). So do an amplifier prime in flight and a station stopped by SWR protection ([radio.md](radio.md), **SWR protection trips on a QMX**).

The start keys the radio before it tells autoseq that a transmission is starting. A skipped slot therefore:

- records no entry as transmitting and logs no QSO, so an RR73 that never went out is not logged;
- leaves the finished-transmission mark unset, so no tick runs and no try is charged;
- writes no `T` line, the RX/TX log's line for a transmission, and never marks a transmission active, so nothing reads "Transmitting";
- leaves the transmission armed, so the entry goes out in its next slot once the radio answers;
- is not tried again in that slot;
- writes one line, `TX slot <n> skipped, not counted: <reason>`, to the console and the sidekick's log.

The web app shows a skipped slot as Not keyed for the rest of that slot ([webapp_operate.md](webapp_operate.md), **The radio bar**).

Two cases are not skips:

- **An encode failure** keys nothing but still charges the try, so a message that can never encode cannot loop forever.
- **CAT lost partway** through a transmission that started keyed counts as sent.

### A late start

A late start skips the tones it has missed, counted from the first tone's due time ([radio.md](radio.md), **TX timing on a QMX**). Tones are timed from the slot boundary, not from the start, so a late transmission still ends on time.

### Why this ordering

Two rules keep the trigger, the transmission and the tick on the same entry:

- **A decode only arms; the boundary transmits.** If a decode started a transmission directly, a second decode could sort the queue again while the transmission was being prepared, and the tick afterwards would advance a different entry. That is the failure the DX-FT8 design avoids.
- **The trigger waits for the previous slot's decode to be applied.** Otherwise a boundary reached before capture and decode finish, about 12.6 s into an FT8 slot, could fire a transmission from the cycle before.

The `entry_id` checks are the backstop for queue changes the two rules do not cover. They are **The head check before the trigger** and the tick's lookup (**What the tick does**).

### What the tick does

The tick acts on the entry that went on the air, found by the `entry_id` recorded when the transmission started, wherever that entry now sits. It does not act on the head of the queue. A cancel can drop the entry in mid-transmission, and a touch can sort another entry ahead of it, so acting on the head would charge the try to a QSO that never transmitted. If the entry is gone, evicted or parked, the tick does nothing. Otherwise it acts by the entry's state:

| State | What the tick does |
| --- | --- |
| CALLING | Counts the try. The CQ ends at its limit (**Tries**). |
| REPLYING, REPORT, ROGER_REPORT | Counts the try, and resends while the tries sent are under the limit (**Tries**). Once they are used, REPLYING is evicted, and REPORT or ROGER_REPORT moves to the inactive zone. |
| ROGERS | Moves to the inactive zone after one RR73, once the QSO is logged. |
| SIGNOFF | Moves to the inactive zone, always, so that a late RR73 can still be answered with another 73 while the parked entry lives (**Inactive zone**). |

**Why ROGERS sends one RR73.** The QSO is logged with that RR73, and DX's 73 is optional: many stations send nothing, or go straight back to CQ. A blind resend goes to a station that already has the RR73. Resending under the tries would use every one of them, about 2.5 minutes of RR73 at the default, while holding a queue place that a new caller waits behind.

A DX who missed our RR73 resends its R+report. That revives the parked entry, which sends RR73 again in the same slot an active entry would. Only a DX who missed it, and all of whose repeats we miss until the parked entry expires, gets no second RR73.

**Unless the log write failed.** An unlogged ROGERS entry resends under its tries, as REPORT does, because each RR73 retries the write (**Logging**).

### A TX cancel

A TX cancel, Port A `TX_CANCEL`, stops the transmission and leaves autoseq untouched. The radio is unkeyed inside the cancel call itself, not on the next pass of the scheduler's tone loop, `tx_tick()`.

The cancelled transmission does not count as sent. Autoseq forgets which entry was on the air, so no tick runs and no try is used. The entry re-arms, but the trigger refuses the slot the cancel landed in, so one press stops the station for the rest of that slot. The bench check for this is in [TEST_PLAN.md](../TEST_PLAN.md), **Pending**.

The radio's SWR protection stopping a transmission is handled the same way, from that loop ([radio.md](radio.md), **SWR protection trips on a QMX**).

### A queue cancel

A queue cancel is a drop: the × on a row of the web app, sent as Port A `QUEUE_CANCEL` (**Dropping an entry, and Rotate**). What it does to a transmission depends on where the entry is:

- **Armed, but not yet on the air.** The head check before the trigger discards the armed transmission and re-arms.
- **On the air.** The cancel also stops the transmission, as a TX cancel does, so no try is spent and the rest of that slot stays quiet. The CQ row's × does this for the CQ.

A band change in the web app sends a TX cancel as well as a queue cancel for every entry.

A cancelled QSO is parked, not evicted, whatever state it is in. It goes to the inactive zone in the same way an entry that has used its tries does. A decode from the same call while the parked entry lives therefore revives it with fresh tries, and does not start cold. This is deliberate: cancel means "pause", not "give up on this station".

### TX offset

The TX offset is the audio offset a transmission goes out on. It is resolved when the transmission is armed, by one policy, `tx_offset_resolve()`, which is host-tested. The policy follows the station's offset setting:

| Setting | The offset |
| --- | --- |
| CURSOR | The operator's cursor on the web app's waterfall. |
| RX | DX's offset. A CQ, and a message to a station whose offset was not heard, are treated as under RANDOM. |
| RANDOM (the default) | A roll between 500 and 2500 Hz. |

**A QSO rolls once and holds the offset** from its first transmission to its end, through every step, a park and a revival. The held offset is kept on the QSO's entry. **An unanswered CQ rolls at every arm,** to step off a frequency that may be occupied where we cannot hear it.

**Why held.** WSJT-X decodes a QSO partner's messages with the expected bits filled in only within about 50 Hz of the partner's frequency (`napwid` in `lib/ft8/ft8b.f90`; Franke, Somerville and Taylor, QEX 2020). A station that moves between its report and its R+report therefore gives up several dB on the weak contacts that need them. This is reasoned from WSJT-X's source, not measured here.

**A fresh entry starts where its station last heard us.** When an entry is made, it takes the first of these that exists, in place of a roll:

1. The offset we last transmitted to that call on that channel, if that was within the lifetime of a parked entry (**Inactive zone**).
2. For a station calling us on the channel our CQ was called on, the offset that CQ last went out on, within the same time.

A station we call ourselves never heard our CQ, so it takes only the first. Past that time a fresh entry rolls.

The start of each transmission passes its offset to autoseq, which keeps it for each station, 16 of them with the oldest overwritten, and for the CQ. Clearing the engine, as an update's hold does, forgets them all.

Without this memory two cases lose the offset. Both were seen on the bench on 2026-11-14:

- An opening call that uses its tries is evicted, not parked, so a station answering it later gets a fresh entry and a new roll. W9KXI was called three times on 1916 Hz, and was then sent R-4 and 73 on 910 Hz.
- A station answering our CQ listens where it heard the CQ, but its QSO rolls a new offset. The CQ went out on 2185 Hz, and the report to KG9OH on 996 Hz.

**In the code**

| What | Where |
| --- | --- |
| The slot cycle | `check_slot_boundary()`, `poe_p4/main/tx_scheduler.cpp` |
| The mark that a transmission's tick is owed | `was_txing`: `decode_tx_state_get_was_txing()`, `components/decode_tx_state/include/decode_tx_state.h` |
| The tick | `autoseq_tick()`, `components/autoseq/autoseq.cpp` |
| Arming the head of the queue | `tx_scheduler_arm_from_autoseq()`, `tx_scheduler.cpp` |
| Re-arming after the operator's change | `tx_scheduler_rearm()`, `tx_scheduler.cpp` |
| The applied index of the entry's channel | `decode_tx_state_get_applied_idx()`, `decode_tx_state.h` |
| A decoded slot still waiting for the main loop | `decode_pipeline_result_pending()`, `components/decode_pipeline/decode_pipeline.cpp` |
| The slot a cancel landed in, and the slot skipped | `s_tx_cancel_until_ms`, `s_tx_skip_until_ms`, `tx_scheduler.cpp` |
| The head check | `autoseq_head_changed_or_refresh()`, against `autoseq_head_entry_id()`, `autoseq.cpp` |
| Starting a transmission, or skipping the slot | `tx_start()`, which returns `TxStart::Skipped`, `tx_scheduler.cpp` |
| The radio ready, beginning a transmission, and the CPFSK start | `radio_control_ready()`, `radio_control_begin_tx()`, `radio_control_begin_cpfsk_tx()`, `components/radio_control/radio_control.cpp` |
| The tone range, and the retune | `tx_tones_in_range()`, `tx_plan()`, `components/radio_control/include/tx_timing.h` |
| A TX cancel, and the scheduler's tone loop | `tx_scheduler_cancel()`, `tx_tick()`, `tx_scheduler.cpp` |
| The entry on the air | `autoseq_transmitting_entry_id()`, `autoseq.cpp` |
| A queue cancel removes or parks | `autoseq_drop_index()`, `autoseq.cpp` |
| Resolving the offset at arming | `resolve_tx_offset()`, `tx_scheduler.cpp` |
| The offset policy, and its host test | `tx_offset_resolve()`, `components/autoseq/include/tx_offset.h`; `host_mock/test_tx_offset.cpp` |
| A QSO's held offset | `QsoContext::tx_offset_hz`, set by `autoseq_hold_tx_offset()`, `autoseq.cpp` |
| The offset a fresh entry starts on | `autoseq_remembered_tx_offset()`, `autoseq.cpp` |
| Clearing the engine | `autoseq_clear()`, `autoseq.cpp` |

## Logging

A QSO is logged when we send RR73 or 73, and never on a received message. The one place it happens is `autoseq_on_tx_starting()`, which the scheduler's `tx_start()` calls as a transmission starts.

Logging on our closing message has three consequences:

- We log only QSOs we actually attempted to close.
- Each TX slot yields at most one log line, so stamps are unique.
- Both reports are fixed by ROGERS or SIGNOFF. From there we send only RR73 or 73, so nothing changes `snr_tx` (**`snr_tx`**).

The entry's `logged` flag stops a retry from logging twice (`QsoContext::logged`, `components/autoseq/include/autoseq.h`). A failed write leaves the entry unlogged, and the next RR73 or 73 tries again, so a ROGERS entry keeps resending RR73 until it logs or runs out of tries.

A QSO that DX closes with 73 while we are at ROGER_REPORT goes IDLE unlogged, because we never sent RR73 or 73.

### Every caller gets an entry

Every station that calls us gets an entry without a tap. A caller answering our CQ with a grid lands in REPORT, so one Call CQ can run several QSOs. What each entry transmits is bounded by its tries (**Tries**).

**Differs from WSJT-X,** which with Auto Seq on turns Enable Tx off at the end of each QSO and "will not make consecutive, fully automated QSOs" (its user guide, `doc/user_guide/en/make-qso.adoc`). Three other FT8 programs run on, as this station does: JTDX with its Auto CQ, MSHV with its multi-answer mode, and WSJT-Z.

**ARRL**, the US national association for amateur radio, counts a contact for its contests and for its awards DXCC, WAS and VUCC only with "contemporaneous direct initiation by the operator on both sides" (2019). Whether a QSO with a caller to a CQ the operator started meets that is not defined. A setting that keeps the station to one QSO per tap is an idea on the roadmap (row [bbcp](../roadmap/ideas.md#bbcp)).

### The recently-worked window

Logging also starts the recently-worked window for that call, so the station cannot start a second QSO with us until the window passes. Its closing messages still reach the QSO (**Where entries come from**, step 3).

Once the window and the parked entry's lifetime have both passed, a call from that station is a new QSO, with a fresh report, and is logged again.

## Inactive zone

The inactive zone holds QSOs that have stopped transmitting but may still hear from their station. Entries in it are called parked. One test, `has_exchanged()`, decides whether an entry that has used its tries is parked or evicted.

### The problem it solves

Our window for a message can be shorter than DX's. At the default tries, sent every other slot, it is about 3 minutes, and for ROGERS it is a single RR73.

If an entry that had already sent a report were removed when its tries ran out, a late TX3 from DX would create a fresh entry with `snr_tx = −99`. That entry would complete the QSO and log the wrong `rst_sent`. This is the **reincarnation** bug, and two scenarios pin it: `host_mock/test_report_reincarnation.json` and `host_mock/test_rogers_reincarnation.json`.

### The rules

- **Used-up tries park an entry, not remove it,** once reports have been exchanged, which is state REPORT or later. ROGERS parks after its one RR73 (**The slot cycle**). A parked entry keeps its call, grid, both reports and its `logged` flag.
- **REPLYING and CALLING are evicted.** REPLYING has sent only our grid. A fresh entry built from DX's next report takes a report measured from that answer, and the grid of a CQ we tapped comes back from the heard-grid table when the QSO logs (**Classifying what DX sent**).
- **A decode from a parked contact revives it** at the end of the active zone with fresh tries, and then applies the transitions table. A QSO the operator dropped is parked the same way.
- **An R+report from an unknown contact is refused,** because a fresh entry would answer with RR73, which takes no report, and would log `snr_tx` as −99. TX1 and TX2 from unknown contacts are accepted, since each carries what a fresh entry needs. A late signoff from an unknown contact is ignored.
- **A parked entry expires 10 minutes after it was parked.** Expiry runs first each time decodes are handed to autoseq, before any lookup. The `logged` flag plays no part.
- **When the queue is full, the oldest parked entry is evicted first,** whatever its age.
- **A touch purges** every entry for that call, parked ones included, so the operator's pick always starts clean.

### Why a parked entry expires

A parked entry exists to catch DX retrying the same QSO, and that happens within minutes. After that, a decode from the same call is a new QSO. Reviving the old entry would bring back its state, its reports and its `logged` flag:

- A parked SIGNOFF would answer a fresh grid with 73 on every call, and never log the new QSO.
- A parked REPORT would send a report measured long before.

### Why 10 minutes

The lifetime equals the recently-worked window, and a compile-time assertion keeps the two equal. For as long as the station is refused a new QSO, its parked entry still catches its retries. Once the window ends, the station gets a fresh start.

The two start at different moments: the window when the QSO is logged, and the lifetime when the entry is parked. A SIGNOFF entry parks in the same slot its 73 logs, and a ROGERS entry in the same slot as its RR73, so the two end within seconds of each other.

An entry that a late message revives parks again later, and its lifetime restarts then. Until it ends, a fresh call from that station is answered from the old entry, with RR73 or 73, and not as a new QSO.

**In the code**

| What | Where |
| --- | --- |
| Whether reports have been exchanged | `has_exchanged()`, `components/autoseq/autoseq.cpp` |
| When an entry was parked | `QsoContext::inactive_since_ms`, `components/autoseq/include/autoseq.h` |
| A parked entry's lifetime | `AUTOSEQ_INACTIVE_EXPIRY_MS`, `autoseq.h` |
| Expiring parked entries | `expire_inactive()`, at the start of `autoseq_on_decodes()`, `autoseq.cpp` |
| The recently-worked window, which is the log's duplicate window, and the assertion that the two are equal | `kAdifLoggerDedupeWindowMs`, `components/adif/include/adif.h`; `components/decode_pipeline/decode_pipeline.cpp` |

## Tests

The engine is tested on the host in two ways: scenarios that play whole QSOs and compare what is sent and logged, and asserting tests for single behaviours. The scenario runner is `host_mock/host_main.cpp`.

### Scenarios

The runner plays the JSON scenarios in `host_mock/`. Each drives decodes, touches, Call CQ and its drop, and ticks through the engine. Every period carries `expect.tx`, which is empty when nothing is sent, and `expect.log` when a QSO is logged. A mismatch fails the process.

The scenarios cover a normal QSO, the CQ's tries and its life in the queue, the tail-ended RR73 touch, reincarnation, and the two queue deadlocks. Further scenarios pin the paths those do not drive:

- CQ DX, SOTA, POTA and QRP;
- a tapped `CQ FD`;
- a QSO opened by a report, with the sent report following each one DX sends;
- `RRR` closing a QSO that never exchanged an R+report;
- a signoff or R+report from an unknown call;
- two callers, the further-along one first;
- a grid-only retry that is dropped;
- Skip TX1.

### Event rows and the simulator

The same run emits the Port A event rows that `GET /api/events` serves. They are written by the `porta_event_json_*` functions in `components/porta_proto`, which `sidekick/main/host_link.c` also calls. `test_qso.events` golden-checks that list.

`host_mock/sim_station` plays a scenario on a wall clock. It serves those rows, the config, the queue (Call CQ, an entry's tries and the CQ's parity) and the log, so `tools/serve_webapp_local.py --sim` can open Operate without a radio. Past the end of the script it keeps running empty periods, so a CQ called from the page goes out and counts.

### Asserting tests

| Test | What it pins |
| --- | --- |
| `test_unique_callsign.cpp` | Touch de-duplication, and `entry_id` |
| `test_cq_tries.cpp` | The CQ's tries, an entry's own tries, lowering a count, and Call CQ's parity |
| `test_recent_qso.cpp` | The recently-worked check blocks only new QSOs, and parked entries expire |
| `test_rogers_once.cpp` | ROGERS sends RR73 once, a resent R+report gets another, and a failed log write keeps it resending |
| `test_queue_head.cpp` | The tick advances the entry that transmitted, and a revived entry can transmit |
| `test_heard_grid.cpp` | The heard-grid table, and the log filling an empty grid from it |
| `test_decode_fields.cpp` | The field split that the heard-grid table reads |

### What no host test covers

The slot cycle, the head check before the trigger, the hand-off from the decode task, and arming are board code, and no host test covers them. USB, CAT and audio timing stay field-only.
