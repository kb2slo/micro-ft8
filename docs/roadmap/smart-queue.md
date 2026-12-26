# Smart queue ordering (epic qxy5)

Spend each transmission where it can be answered: order the queue, and hold entries back, so transmissions go where an answer is likely, without adding a station to the queue that a person did not choose. Rows: [m7kp](#m7kp) ([ROADMAP.md](../ROADMAP.md)), then [k4ag](#k4ag). How the queue works now: [autoseq.md](../architecture/autoseq.md), **The queue**.

## Goal

1. **Do not call a station that is working someone else.** Hold the entry, let the rest of the queue go ahead of it, and call the moment that station is free.
2. **Stop an opening call sooner.** Answers to repeated opening calls fall off fast (**Evidence**). Built: [autoseq.md](../architecture/autoseq.md), **Tries**.
3. **Let the operator reorder the queue** by hand: pin, up and down, Next.
4. **Choose among callers to our CQ, and among our own calls, by one rule the operator sets:** farthest, strongest, POTA or SOTA, and so on.

## Constraints

* **Order only what is already queued; never add a station on our own.** Auto-reply stays row [r2bu](ideas.md#r2bu). Picking among callers to our CQ is in scope.
* **What an entry transmits stays bounded by its tries** ([autoseq.md](../architecture/autoseq.md), **Tries**). A held entry transmits nothing.
* **WSJT-X is the on-air standard.** Nothing here changes what a message says, only when we send it and to whom first.
* **The ordering runs on the main board,** in `components/autoseq/`, and is `host_mock`-tested. The web app shows it and sends the operator's moves; it orders nothing itself.

## Decided

* **Hold a station that is working someone else,** with its tries frozen. Opening calls only (REPLYING); later stages are not held, since the evidence says little about mid-QSO repeats. **A held entry steps aside:** everything else that can transmit goes ahead of it, the CQ included.
* **No hold for a station that has gone unheard:** the opening limit covers it.
* **A pin outranks only our other unanswered calls,** never a station calling us or a QSO in progress. Manual moves are pin, up and down, and Next.
* **One ladder,** easy to reorder, set on Settings › Station and stored on the main board.
* **POTA and SOTA are rungs,** used at home too, in a later phase. Park to park ranks the same whoever initiated.
* **"Needed" (DXCC, grid, park) waits** for entity and state on the log's records: the station's own carry them only once imported from QRZ ([logging.md](../architecture/logging.md), **The store on the main board**). Awards are decode cues only.
* **A station that calls CQ over our calls** gets no special treatment beyond the opening limit.

## Evidence

What informed **Decided**, from the maintainer's own WSJT-X log (2026-05-28 to 2026-08-06: 75,525 decodes and 3,303 of our transmissions, mostly 20 and 40 m FT8). The log and the scripts that read it are not kept, so these numbers cannot be re-checked and nothing here depends on them: the decisions are the maintainer's, and a child that needs a number measures it on this station, from a recorded `/api/events` log or `host_mock`.

Our transmissions to a station, by what it was doing in the four slots before (answered = decoded within two slots):

| The station was | Our TX | Answered |
|---|---|---|
| Calling CQ | 731 | 60 (8.2%) |
| Calling us | 688 | 445 (64.7%) |
| Not heard in the four slots | 229 | 10 (4.4%) |
| **Working someone else** | **169** | **1 (0.6%)** |
| Just sent RR73, RRR or 73 to someone else | 90 | 5 (5.6%) |

* **Repeated opening calls:** of 449 runs, call 1 was answered 9.1%, call 2 3.9%, call 3 4.7%, call 4 1.4%, calls 5 and later 0 of 55.
* **After its RR73, RRR or 73 to someone else,** a station is next heard a median 2 slots later, and more often answers a station already calling it (2,414) than calls CQ (1,822): the slot right after its closing message is when to call.
* **Callers to our CQ give up fast:** callers never answered called once (37), twice (23), three times (6) or more (8); 45% of those passed over in a pileup were worked within ten minutes.
* **A caller's SNR barely predicts completion:** 60–80% reached an R-report or RR73 in every 4 dB band from −24 to +11 dB.
* **A replay simulation** (the real band timeline drives everything but our station; an operator taps CQing stations into a queue of five, 30% of slots; 25.5 hours, 20 runs each): today's ordering 66.5 QSOs for 2,297 TX; 4 opening tries **70.2** for 2,045; holding busy stations 67.1 for 2,239, and +9% with an operator who taps twice as often; also holding stations unheard for 4 slots 64.1; also setting aside a station after two CQs over our calls 54.6.
* **Limits:** the answer rates are measured on the log the simulation replays, so it compares rules and does not forecast rates; one station's rates, probably at low power; mid-QSO repeats barely covered; FT8 only.

Comparable programs (read from source 2026-10-27): WSJT-X 3.0's Wait and Call, Wait and Reply, and CQ: First / Max Dist / Max dB; JTDX's priority ladder and "halt TX if the station I called answered another"; MSHV's multi-answer queue with sorting; FT8CN's watch list; the QMX panadapter's ranked auto-answer, pileup list and grey list.

## Design

### The order

The active zone sorts by these keys, in order; the first is today's rule.

1. **Stage:** IDLE first, then further along first, the CQ last.
2. **A held entry behind every entry that can transmit, whatever its stage,** the CQ included, so `queue[0]` is one that can go and a hold never silences the station. Released, it sorts by its stage again.
3. **A one-shot Next** ahead of everything but the transmission on the air, for one transmission.
4. **Pins, within REPLYING only.** A station calling us is answered 65% of the time and leaves within a call or two; an opening call 9% at best.
5. **Manual moves** within the stage.
6. **The ladder:** the first rung that tells two entries apart decides.

`sort_and_clean()` still runs where it runs today, plus after an operator move. Every key is a field on `QsoContext`, so one comparison function stays the whole rule and `host_mock` can drive every case.

### The busy hold

* **Busy:** within the last 4 slots, the station was decoded sending a message that continues a QSO with another call (a grid, a report, an R-report, a Field Day exchange, to a call that is not ours and not CQ).
* **Free:** its newest such decode is a CQ (any modifier), an RR73, RRR or 73 to someone else, or a message to us. A caller to our CQ is free by definition.
* **A held entry transmits nothing and spends no tries;** its tries resume where they were. **Release** is the first decode that makes the station free: one from an RR73, RRR or 73 lands in the slot before ours, so the entry goes out in the next slot.
* **A held entry steps aside.** Other opening calls, a QSO in progress and the CQ all go ahead of it; the station sends nothing only when every entry is held.
* **What we transmit in the held station's own period deafens us to it** ([decode.md](../architecture/decode.md), **Deaf by overlap**): its sign-off, the release, goes unheard, and the station then reads free only once 4 slots pass with no QSO message of its heard (**Open**).
* **A hold ends after 5 minutes:** the entry ends as if its last try were used ([autoseq.md](../architecture/autoseq.md), **The slot cycle**).
* **The data:** a per-call record of the station's last activity (slot, kind of message, to whom), filled from every decode as the heard-grid table is (`components/decode_pipeline/heard_grid.h`: 128 calls, 4 hours). One table or a sibling is an implementation choice. Today the engine sees only decodes addressed to us (`decode_pipeline_apply()`), so this is new input to it. The board's heard ring ([decode.md](../architecture/decode.md), **The heard ring**) may serve as this record instead of a table of its own.
* **The operator sees** the row say it is held and why ("Working W1XYZ · waiting"), from one new `QUEUE_ENTRY` flag. The phone's own cue stays ([webapp.md](../architecture/webapp.md), **Decode rows and tap to reply**: CQ again, Working, Done with, Called by).
* **Matches WSJT-X's Wait and Call** in effect, without its three-call limit: the entry's tries bound the calls after release.
* **Mixed parity, test first:** two opening calls on opposite parities may alternate, keying every slot and missing each answer. A `host_mock` scenario checks it; if they alternate, the head's parity holds the period. `autoseq_rotate_same_parity()` has no caller today.

### Moving entries by hand

* **Pin** (a toggle): ahead of the other REPLYING entries, several in the order pinned; ends when the entry leaves REPLYING.
* **Up and down** swap with a neighbour in the same stage, kept as a manual rank the ladder does not override, cleared on a stage change; across a stage boundary refused, and not offered.
* **Next** puts the entry first for its next transmission, behind one already on the air; the one action that may outrank a QSO in progress, for one transmission.
* **Port A:** one `QUEUE_ORDER` message, `entry_id` plus the action, addressed as `QUEUE_CANCEL` and `QUEUE_TRIES` are; refusals carry a reason.
* **Web app:** the actions go in the sheet a row's tries count opens (`#opTriesEdit`), which becomes the entry's sheet; Operate shows about two queue rows, rebuilt every poll. A pinned row shows a pin mark.

### The ladder

* **A Station key, `queue_order`:** an ordered list of rung names, for example `far,tries,first`, on the main board like `tries`, applied at the next sort.
* **Rungs:** **Farthest** (Station grid to the station's grid, from the QSO or the heard-grid table; no grid last), **Strongest** (newest decode's SNR), **Fewest tries** (today's rule 4), **First heard** (creation order, always the final tie-break). Later, **POTA activator** and **SOTA activator**, from a heard-activation record per call (`CQ POTA`/`CQ SOTA`, kept for hours), and park to park while we activate (epic [I18](activator-mode.md)).
* **Default:** Farthest, Fewest tries, First heard. Not Strongest: SNR barely predicts completion.
* **Callers to our CQ** that answered in the same slot are at one stage with no tries sent, so the ladder alone picks who gets the first report: WSJT-X's CQ: First, Max Dist and Max dB as rungs.
* **Web app:** a Queue order list on Settings › Station with drag handles, one row per rung.

## Children

In order. Only the next is a row in the index.

* <a id="m7kp"></a>**m7kp: bring a queued station to the top from its row.** A control on each queue row but the first moves that entry to the front as a tap does (`promote_touched()`, `components/autoseq/autoseq.cpp`), or second while a transmission is on the air, keeping its progress and its tries. No ordering rule changes: today the only way to move a queued station up is to tap its decode again, and a touch removes the entry and starts a fresh one ([autoseq.md](../architecture/autoseq.md), **Where entries come from**). The first of **Moving entries by hand**; pin, up and down, and Next stay in **Q3**. Not known: whether the moved entry holds the top past the sort that follows a slot's decodes; the first scenario pins it, and the row promises the next transmission only. The control is an up arrow on the row. Needed by 1.0 ([release-1-0.md](release-1-0.md)). **Done-when:** `host_mock` scenarios show the moved entry sending next, mid-QSO progress kept, and the transmission on the air not displaced; a browser test moves a row and sees the order change; the row fits its controls at 320 px; on the air a moved station is called in the next slot (field). **Lands in:** [autoseq.md](../architecture/autoseq.md) (**The queue**); [webapp.md](../architecture/webapp.md) (the queue's rows); TEST_PLAN Pending.
* <a id="k4ag"></a>**k4ag: a held call steps aside** (**The busy hold**). An opening call to a station decoded working another call keys anyway: on the air, 2026-12-25, three of an evening's calls went out over a QSO in progress while the queue row itself read "Working AC8TO", and one of them used all its tries before the station was free. The entry is held, the rest of the queue goes ahead of it, and it goes out the slot after its station's RR73, 73 or CQ. After [m7kp](#m7kp), whose move is what an operator does about a held entry by hand. **Done-when:** `host_mock` scenarios hold an entry while its station works another call and, with it held, keep the CQ and a second opening call transmitting; release it on RR73 and transmit in the next slot, ahead of the CQ; end a hold at 5 minutes; never charge a try while held; settle mixed parity; on Operate a held row says it is waiting while the CQ keeps calling, and goes out after its station's RR73 (field). **Lands in:** [autoseq.md](../architecture/autoseq.md) (**The queue**: the hold, its release and its limit); [webapp.md](../architecture/webapp.md) (the held row's text); TEST_PLAN Pending.

### Later

* **Q4, the ladder and callers to our CQ** (**The ladder**). Done-when: host tests order two simultaneous callers by each rung; the order set on Settings › Station survives a reload and applies to the next sort.
* **Q3, manual order** (**Moving entries by hand**), past [m7kp](#m7kp). Done-when: host tests for pin, up, down and Next, refusals across stages included; on the phone each action moves the row and changes what transmits next (field).
* **Q5, POTA and SOTA rungs** and park to park. Done-when: host tests mark a call from `CQ POTA` and order by the rungs, and P2P ranks the same whoever called. Whether the ladder follows the CQ type, as Field Day does, is settled then.
* **Live spots** as a second source for the activation rungs, once there is a path from the sidekick to the main board.
* **"Needed" rungs,** and "needed" cues on decodes, from the entity, state and confirmation the QRZ import brings.
* **Do not deafen a waiting reply.** An FT4 transmission falls inside an FT8 slot (epic [u8mc](several-channels.md), **Deaf by overlap**), so FT4 entries transmit over an FT8 QSO's reply slots. On 20 m (2026-11-10), FT4 calls at 21:43:00, :15 and :30Z skipped the two FT8 slots where D2UY could have sent RR73. A hold: an entry does not transmit in a slot that deafens another entry's awaited reply.
* **A tap on a parked QSO resumes it,** rather than calling again from our grid (KF0KBL, 2026-11-10: reports exchanged, parked, then tapped and called from the start).

## Open

* **A tap outranks a QSO in progress.** A new entry goes to the front ([autoseq.md](../architecture/autoseq.md), **The queue**), so every tap acts as **Next**, which **Decided** keeps as the one deliberate way past a QSO in progress. On 20 m FT4 (2026-11-10), a station tapped after KB3UJT had answered us took the next four periods while KB3UJT waited 75 s for our second R-report, and AA8TJ and WA2DX waited 8 and 5 minutes behind later taps. Does a tap join within its stage, leaving Next as the way to the front? Settle for **Q3**.
* **A transmission in a held station's own period** (**The busy hold**): the CQ, or another entry, on the period that station sends in. Does it go anyway, the hold then ending when the station has gone 4 slots unheard and the call going out to a station that may still be busy, or does it wait for the release? Settle for [k4ag](#k4ag).
* **Entries at one stage that do not take turns.** Fewer tries sent goes first within a stage ([autoseq.md](../architecture/autoseq.md), **The queue**), yet on 40 m (2026-12-25) one opening call went out three slots running while two others queued before it sat at none. The sort runs after decodes and a touch, not after a tick, and a tap goes to the front: which of the two held the order is not known. A `host_mock` scenario of three opening calls says, for [k4ag](#k4ag), whose hold depends on the rest of the queue taking the slots.

## Why not

* **A held entry that keeps its stage's place:** last only within its stage, it still outranked the CQ, so a held head sent nothing and the CQ behind it waited, for up to five minutes. Built and taken out (#121, #138).
* **Holding a station not heard for some slots:** 10–30% fewer transmissions for about 5% fewer QSOs; 4 opening tries already bound calls to a station that has gone.
* **Setting a station aside after two CQs over our calls** (the panadapter's grey list, JTDX's counter): cut QSOs from 66.2 to 58.7 in the simulation. It exists for programs that choose stations on their own; here every opening call is a tap.
* **A pin above every entry:** trades a station calling us for one that has not answered; Next covers "this one now".
* **Strongest first by default,** and **a separate opening-tries setting** (one Tries setting, 2026-10-14; a constant does the job).
* **The ladder on the queue:** Operate shows two rows; the ladder is a station preference.
* **Several QSOs at once** (Fox, MSHV multi-answer): needs multi-tone TX and another on-air protocol.
* **Moving our TX offset after a CQ over us:** an idea only; the log held its offset, so nothing here can test it, and it has to fit the offset a QSO holds ([autoseq.md](../architecture/autoseq.md), **TX offset**).
