# Web app: the decode list

This file describes the decode list, the part of the Operate tab that scrolls: what the station heard in each slot, what it sent, and the marks that say what a decode is worth to the operator. It also covers the slot bar's picture of the band while a slot is being heard, and the line that counts an activation's progress. It is one of the six files of the web app's architecture. The hub, [webapp.md](webapp.md), has the opening for the whole app and a table of where each section is.

Three ideas organise this file:

1. **The list is one stretch of time, and the main board keeps it.** The page holds the last two minutes and scrolls back through the hours the main board recorded, so a second phone shows the same transcript.
2. **A row is the control.** A tap on a decode replies to it. Rows therefore do not move under a finger, and a redraw waits when it would get in the way of a tap.
3. **A mark is a cue, never a block.** What the log, the queue or a spot knows of a sender is marked on the row already shown, and no filter hides a message to the station.

**Terms.** The terms every doc shares (slot, decode, CQ, grid, queue, channel, dial, audio offset, WSJT-X) are defined in [system.md](system.md), **Terms**, and the app's terms (heard ring, TX HUD event, pairing, worked, dupe, reference, spot, the callsign card) in the hub's **Terms**. This file also relies on these:

- The **live list** is the last two minutes of decodes, which a poll may redraw. The **history** is everything older, read from the heard ring as the operator scrolls.
- A **sent line** is the row for one of the station's transmissions.
- The **sender** is the station that sent a decoded message; "the station" always means the operator's. A **message to the station** is a decode addressed to the station's call.
- A message is **replyable** when a tap may start a QSO from it: a CQ, or a closing **73** or **RR73**, the sign-offs that end a QSO.
- **SNR** is a decode's signal-to-noise ratio in dB, and **DT** is how far its signal's start is from where the receiver expects it ([time.md](time.md)).
- The **Decodes bar** is the row of controls at the top of the list. A **pill** is one of its buttons, and a **panel** is what a pill opens.
- The **slot bar** fills as a slot passes, the **ring** is its small form, and the **radio bar** shows the radio's state and holds its controls ([webapp_operate.md](webapp_operate.md)).
- The **passband** is the span of audio offsets the station receives.
- A slot is **muted** when the station cannot hear it because one of its transmissions overlaps it ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**).
- An **activator** is a station making an activation. **P2P** and **S2S** are QSOs between two parks or two summits, and an **n-fer** is one activation of several references.

The flow, end to end: as a slot ends, the main board sends its decodes over Port A, each with what the log knows of its sender, and the sidekick hands them to the page's next poll. The page files them by slot, newest first, orders and hides each slot's rows as the Decodes bar is set, and marks each row. A tap on a replyable row sends a reply request: the row reads **Sending…** until the main board answers, and **Queued** once the queue holds the sender. Each of the station's transmissions arrives as TX HUD events and becomes a sent line among the slots. A slot older than two minutes moves into the history, which reads further back from the heard ring as the operator scrolls. While a slot is being heard, activity events from the main board draw ticks and a count of signals on the slot bar; when a slot is not decoded, the bar says why. While the station is at a park or a summit, a line under the slot bar counts the day's QSOs toward the activation.

## Decode rows and tap to reply

The decode list is the part of Operate that scrolls: every message the station decoded, grouped by slot, newest slot first, with the station's transmissions among them (**What we sent**). This section covers what the list holds, how it reaches back in time, when it redraws, what a row shows, and how a tap on a row replies to a station.

The list is one file, `webapp/app/op_decodes.js`: its slots, the lines for what the station sent, the decode rate, the sort and filters, the rows, a tap to reply and the reply's feedback ([webapp.md](webapp.md), **Build**, The script by area, Operate's files). One function there, `renderDecodes()`, is what everything that changes the list calls. The reads of older decodes from the main board are in `webapp/app/op_poll.js`.

### The live two minutes

Operate keeps the last two minutes of decodes: every slot that ended within two minutes of the newest one, FT8 and FT4 alike (`DECODE_WINDOW_MS`; maintainer, 2026-11-28). Two minutes keep a whole QSO in view. A count of slots would not, because three slots are 45 s of FT8, or one FT8 slot between two FT4 periods. The two minutes are measured from the newest slot, not from the clock, so a band that has gone quiet still shows the last two minutes it heard.

A page that loads, or that a poll's reply says has fallen behind (`lost`), builds the two minutes from two sources:

1. It reads the sidekick's snapshot, which holds four slots (`DECODE_STATE_SLOTS`).
2. It reads the rest of the window from the main board's heard ring ([decode.md](decode.md), **The heard ring**). The read is `GET /api/heard`, a page of 24 rows at a time, until a row's slot ended before the window.

The fill from the ring adds only the slots the snapshot does not hold, and it does not touch the decode rate or the clock cue's tallies (**The clock cue**). After a sidekick restart the snapshot is empty, and the newest slots come from the ring too. A fill that is overtaken by another read of the state is dropped, and the fill for that newer read runs once the dropped one ends.

A row that came from the ring differs from a live one in three ways:

- It carries its sender's worked mark as the log has it at the time of the read (**Worked and activation cues on decodes**).
- It counts as addressed to the station when the first call in its message is the station's.
- The page gives it no decode ID, so it is never offered for a reply, even in a slot that is still open for one. The main board would answer to the row's `s`, which is its decode ID in the ring ([decode.md](decode.md), **The heard ring**), but the page does not use it here.

### Older than two minutes: the history

Below the live list, the list scrolls back through the heard ring (maintainer, 2026-11-28). This older part is the history (`#opDecodeOlder`). It is drawn once and never redrawn by a poll.

The history's last line reads "Loading older decodes…" (`#opDecodeMore`). An `IntersectionObserver` watches it, as the QSOs tab's list does with its last line, and loads more in this way:

1. When the line comes within four screens of view, the next pages of the ring load.
2. The load starts where the fill of the two minutes stopped, and continues down past what the live list holds.
3. It reads on until about three screens of older rows are in (`OLDER_ROWS_WANTED`, 72 rows), and each run of slots and sent lines is appended once.
4. It runs again while the line stays within those four screens, so a reader who keeps scrolling stays ahead of it.

The history waits for the fill of the two minutes whenever the state has been read afresh, and the fill hands it the rows it read. Run side by side, the two each read every page of the window, so every page was read twice (bench, 2026-12-05). Loading this much, this far ahead, was chosen after a steady scroll outran a load of one screen at one screen's distance (**Measured**, at this section's end).

At the ring's start the last line reads "The station's history starts at HH:MM:SSz".

**How the history stays in step with the live list.**

- A slot that leaves the two minutes moves to the top of the history, with the sent lines beside it, but only once the history has begun. A page left open and never scrolled back therefore holds the two minutes alone.
- A slot is in the live list or the history, never both, and in the history once. The history keeps only slots older than the live list's oldest. When a slot ages out into a history that already holds it, the live copy takes that place, because the live copy carries the decode IDs.
- A change of filter, sort, or a setting the rows show redraws the history whole. That redraw is the operator's own tap, not a poll.
- A fresh read of the state (a load, or `lost`) clears the history, and it loads again if its last line is still in view.
- The history's slots carry the marks the main board put on them, and offer no reply.

**How far back it goes.** Nothing caps the history but the ring: what has been read is kept in memory while the page is open. Each slot that is off screen skips layout (`content-visibility: auto` on `#opDecodeOlder .dslot`). A busy hour is 3,000 to 7,000 rows, which a phone has to show (2026-11-28).

### When the list redraws

The list redraws only when what it shows changes. Three kinds of event change it: a decode, a queue entry, and a TX HUD event. It also redraws on the tick when a slot's reply window closes. Band activity and the slot state arrive every second and do not redraw it, because a redraw of two minutes of slots every second held up the slot bar's 250 ms ticks (**Measured**, at this section's end). A redraw covers the live two minutes alone, and happens about once a slot.

**The list is redrawn at most once a frame, after the frame is drawn.** About 20 places ask for a redraw and a poll can ask several times. Each granted redraw draws the live list and, when the view changed, the history. Two kinds of request are treated differently:

- A redraw that must show at once asks with `force`: a reply's **Sending…**, and the page coming back into view.
- A control that is tapped in bursts asks with a settle time, so one redraw follows the last tap (Rows, in **Decode sort and filter**).

**Rows never move under a finger** (operator request 2026-10-25). A new slot arrives at the top, and a tap that landed as the list shifted would reply to a different station. A redraw therefore waits in three cases, then runs once:

- while a finger is on the list;
- for 600 ms after the finger lifts, because the tap's click comes after the lift;
- while the list still coasts from a flick.

A redraw that the operator's own reply asks for (**Sending…**) runs at once.

**No redraw starts while a panel is open over the list.** This applies to the panels of Sort, Filter, Call CQ and Tune, so a tap on Apply or Cancel is not kept waiting behind a redraw. What waited is drawn when the panel closes. Rows is the exception, because its switches show in the list as they are touched.

**A panel over the list closes before the list is drawn** (maintainer, 2026-12-18). When Apply's redraw ran inside the tap, the panel stayed up for as long as the draw took on a busy two-band list, and looked frozen. The panel closes first, and the list is drawn after that frame. Meanwhile the list is dimmed (`#opDecodes.applying`).

### What a row shows

Each decode row is two lines, about 51 pt tall:

- **The first line** is the message at 1.05rem, with the → ME badge kept whole, and the SNR in bold monospace, right-justified at the line's end.
- **The second line** is one monospace line: the DT, the place, and the distance at the right. The place is a link to the map at the sender's grid, and is cut short with … when long.

The grid itself is on the sender's callsign card, and so is the bearing. The **Bearing** switch in the Decodes bar's Rows panel adds the bearing to the row (`show_bearing`, **Decode sort and filter**). The DT has the row's space because it is acted on more than the grid (operator requests 2026-10-25 and 26).

Nothing shares the message's line but the SNR, so the message does not wrap (**Measured**, at this section's end). Two cases do wrap, and their badges go to the next line: a compound call to the station (`KB2SLO <PJ4/K1ABC> RR73 → ME`), and a long message that carries both activation badges.

A decode's audio offset is not on the row. It is a detail of one station, and the card is where a station's details are (decided 2026-10-25). The card has it in the tooltip of each heard decode, not on the card's row either, so that a long message fits on one line there (2026-11-28; [webapp.md](webapp.md), **The callsign card's heard section**).

The slot header is one line: the band and frequency, then the slot's span without the date, and its age, as in "14:02:30–45z · 6s ago". The header sticks under the Decodes bar while its slot is on screen, so the slot being read keeps its time in view. Each slot is a separate box (`.dslot`), so the header lets go when the slot ends.

### Tap a row to reply

There is no Reply button: a tap on a row replies. A row is a tap target when all three of these hold:

1. Its message is replyable: a CQ, or a closing 73 or RR73.
2. Its slot is still open for a reply. A slot is open until two slot lengths after it ended, which covers the current slot and the one before it.
3. No reply from that row is being sent or is queued.

**A message to the station from a station the queue holds no entry for replies too, whatever it says** (maintainer, 2026-12-25). The station answers such a message by itself ([autoseq.md](autoseq.md), **Where entries come from**). When it has not, because the queue is full or the message is one it starts no QSO from, the operator can pick the QSO up from the row. With the sender already in the queue the row is not a tap target.

A row that replies ends in a blue ›, and is a button for assistive technology, labelled "Reply to <call>: <message>". The row's callsign and grid links keep their own taps, with hit areas padded without moving the text. A row that does not reply has quieter text and no ›, except that a message to the station keeps its colour and badge.

One listener on `#opDecodeRows` serves every row, so a row rebuilt by a poll keeps its tap. A tap is refused for a slot that has aged out, and for a decode heard on another frequency ([webapp_operate.md](webapp_operate.md), **Band and frequency**).

### Feedback on a reply

The row says **Sending…** at once. The sidekick holds the request, `POST /api/queue/reply`, until the main board accepts or refuses it, which takes about a second.

- **Accepted.** The row is tinted, and a **Queued** badge after the message takes the place of the ›. A dashed placeholder for the sender's call stands in the queue until a `QUEUE_ENTRY` for the same call arrives. The two are matched on the call, so the protocol needs no change. A call that was already queued is highlighted instead.
- **Refused, or no entry within 10 s.** The placeholder is removed, and the reason shows under the row with **Retry**.

The row is a tap target again once the queue entry goes away. The state of each reply is kept in `replyState`, and is reconciled with the queue on each queue render and once a second.

### Undo

An accepted reply to a call that was not already queued shows a toast for 5 s: "Queued K4XYZ · Undo". **Undo** cancels that entry with `POST /api/queue/cancel`. If the entry is not in the queue yet, it is cancelled when it arrives, or forgotten if none comes within 10 s.

A call that was already queued gets no Undo, because cancelling would end the QSO that was there.

### The queue in the decodes

A decode that names a station in the queue says what it means for that QSO (operator request 2026-10-26). The station's own CQ entry never counts as a queued station. The phrase is one of four:

| Phrase | What the queued station is doing |
| --- | --- |
| **CQ again** | calling CQ |
| **Working** someone else | in an exchange with another station |
| **Done with** someone else | ending an exchange with another station, with 73 or RR73 |
| **Called by** someone else | being called by another station |

Such a row gets an accent bar at its left edge and the queued station's call in bold. The phrase goes on the row's second line, before the sender's place, so the place is what a narrow row cuts short. No filter hides the row, and it sorts right after the messages to the station. A message to the station from a queued station is already red with → ME, and gets nothing more.

Each queue row repeats the newest such phrase with its age, as in "Working W1XYZ · 6s", or "→ you" for a message to the station. It shows while that slot is under two slot lengths old. Within a slot, what the queued station sent outranks someone else calling it.

WSJT-X gives this information a separate pane. On a phone it is a mark on rows already shown.

Rows' **Queue marks** switch (`queue_marks`, **Decode sort and filter**) turns all of it off: the marks, the pass through the filters, the place in the order, and the cue on the queue rows.

### Measured

| What | When and how | Result |
| --- | --- | --- |
| A redraw of the two minutes every second | bench, 2026-11-28, at a phone's CPU speed | 168 ms a redraw of 23 slots, against 19 ms for three slots. The slot bar ticked where it had moved smoothly |
| Apply's redraw run inside the tap | 2026-12-18, at a phone's CPU speed | 0.3 s for 304 rows, a busy two-band list |
| An hour of history drawn, 240 slots | 2026-11-28, at a 6× CPU slowdown | a live redraw took 5 ms, and scrolling held 60 frames a second |
| The history loading one screen when one screen ahead | maintainer, 2026-11-28 | a steady scroll waited twice in 40 s, 3.9 s in all |
| The message's line with only the SNR beside it | at 402 pt wide, "-24 dB" on every row | every FT8 message shape tried fits. Beside a fixed 172 px number column, 13 of the same 16 wrapped |

**In the code**

| What | Where |
| --- | --- |
| The two-minute window | `DECODE_WINDOW_MS`, `trimDecodeSlots()`, `webapp/app/op_decodes.js` |
| The slots asked of the sidekick's snapshot | `DECODE_STATE_SLOTS`, `op_decodes.js` |
| Filling the window from the heard ring | `fillDecodeHistory()`, `webapp/app/op_poll.js` |
| Loading the history | `loadOlderDecodes()`, `OLDER_ROWS_WANTED`, `op_poll.js` |
| Appending a run to the history | `appendOlder()`, `op_poll.js` |
| A slot aging out of the two minutes into the history | `ageIntoOlder()`, `op_poll.js` |
| Redrawing the history whole when the view changes | `renderOlderDecodes()`, `decodeViewKey()`, `op_poll.js` |
| The events that redraw the list | `decodeListEvent()`, `op_decodes.js` |
| The redraw when a slot's reply window closes | `expireReplyRows()`, `op_decodes.js` |
| One redraw a frame, `force`, and the settle time | `renderDecodes()`, `op_decodes.js` |
| Holding a redraw for a finger, a flick or an open panel | `decodeRedrawHeld()`, `op_decodes.js` |
| Closing a panel before the list is drawn | `closeDvPanel()`, `op_decodes.js` |
| The slot header's time and age | `fmtSlotTime()`, `op_decodes.js` |
| A replyable message | `isReplyableDecode()`, `op_decodes.js` |
| A slot still open for a reply | `slotReplyOpen()`, `op_decodes.js` |
| Whether a row is a tap target | `decodeRowReplyable()`, `op_decodes.js` |
| A message to the station from a station not in the queue | `toMeUnanswered()`, `op_decodes.js` |
| A tap on a link against a tap on the row | `decodeTapAction()`, `op_decodes.js` |
| Sending a reply, and its feedback | `sendReply()`, `replyState`, `reconcileReplies()`, `op_decodes.js` |
| The queued calls, without the CQ entry | `queuedCalls()`, `webapp/app/op_cues.js` |
| What a decode means for a queued station | `queueInvolvement()`, `op_cues.js` |
| The order of rows about queued stations | the `involves` argument of `decodeViewOf()`, `op_decodes.js` |
| A queue row's cue | `queueLastHeard()`, `op_cues.js` |
| Host tests of the window and its fill | `webapp/tests/test_decode_history.js`, `webapp/tests/test_decode_batching.js` |
| Browser test of the window's fill | `webapp/tests/browser/test_decode_history.js` |
| Browser test of the history: an hour of ring read to its start, every slot once, every transmission a line, a filter redrawing it | `webapp/tests/browser/test_decode_scrollback.js` |
| Host test of the tap | `webapp/tests/test_decode_tap.js` |
| Host tests of the queue's marks | `webapp/tests/test_queue_cues.js`, `webapp/tests/test_decode_view.js` |
| Browser test holding the phrase, place and distance on one row, at 320 px too | `webapp/tests/browser/test_queue_mark_place.js` |

## What we sent

Each of the station's transmissions is a line in the decode list, placed among the decode slots by its slot's time, newest first as they are. This section covers what a line says, how a transmission is matched to a slot, which lines show, and where they are kept. One function, `noteSentTx()`, turns the main board's reports of a transmission into lines.

A line is a row filled in WSJT-X's Tx yellow (`--tx-fill`, with dark text in both themes). It holds a label, the message as sent, the start of its slot in UTC, and its age. The age is counted from the slot's end, as a decode slot's header counts it, and keeps counting while the line is on screen:

`Sent  K1ABC KB2SLO R-05  14:02:45z · 12s ago`

Every transmission of a message gets a line, a CQ included. Tune does not.

The lines exist because, without them, nothing on the page said what the station had sent once the radio bar's **Sending** line came down, and a skipped slot's "Not counted" went with it. WSJT-X keeps its transmissions in its Rx Frequency pane as a transcript of the QSO, and on a phone the decode list is that pane, in the same way that **The queue in the decodes** puts its marks on rows already shown.

The colour is WSJT-X's default for a transmitted message. It stays bright yellow in red-green colour blindness, where red turns the olive of the red text of a message to the station. Red stays the radio bar's colour for being on the air at this moment (maintainer, 2026-11-25).

### The label

The label says how the transmission ended.

| Label | When | What else the line shows |
| --- | --- | --- |
| **Sending** | while on the air | the fill (**A Sending line fills with its slot**) |
| **Sent** | once it ends whole | |
| **Stopped** | when it ended early | a note under it: the main board's reason, such as "SWR protection", or how far in it ended, such as "Ended 6 s in" |
| **Not sent** | for a slot the main board did not key | "Not counted: " and the reason |

A **Not sent** line is an empty box with a dashed amber edge, not a filled row. It therefore differs from a line that went out by its fill, and not by hue alone.

While both modes are listened to, the label names the mode, as in "Sent FT4".

An operator's Stop ends the TX HUD event with no reason, so a transmission that ends early in its slot reads **Stopped** whatever ended it. Early means that the falling edge comes less than `SENT_FULL_MS` into the slot: 11 s for FT8, whose tones end past 12.6 s, and 3.5 s for FT4, whose tones end at about 5 s. The station's time on the event is in whole seconds.

### A Sending line fills with its slot

Over a paler yellow, the fill crosses the line from the left and reaches the right as the slot ends, when the line turns to **Sent** (maintainer, 2026-12-09). The fill follows the slot, 15 s or FT4's 7.5 s, not the shorter time the transmitter is keyed.

The fill is a CSS animation as long as the slot. It is started with a negative delay, worked out as the line is drawn, that puts it where the slot is. A line drawn or redrawn part way through the slot is therefore part way filled, in step with the slot bar, and no script runs per frame. A phone that asks for less motion shows the line whole.

### A line is its slot

A transmission is placed in a slot by two things: the station time `t` on its first TX HUD event plus half a second, and its mode. The mode is that of the channel the TX HUD names. When the TX HUD names none, it is the armed mode in `SLOT_STATE`, the main board's report of the slot it will transmit in next.

The half second is needed because `t` is in whole seconds, rounded down. An FT4 period that starts on the half second therefore has a first event that reads as the period before, and every such transmission drew a second line there (bench, 2026-11-23). Adding half a second is safe because a transmission never starts before its period does.

Later events with the same text, up to a second past the period's end, are the same transmission. These are the repeats every 500 ms while keyed, an abort or a skip that is shown to the period's end, and the event that `/api/state` replays.

Four cases need more care:

- **A CQ just called can key before its queue entry reaches the page.** Its mode is then read from the slot state, which may be the other mode's. Each event therefore asks for the mode again, and the line moves to the period of its mode. Read once, from the slot state, an FT4 CQ taken for FT8 is shown as **Stopped** 5 s into a whole transmission (bench, 2026-11-23).
- **A lost falling edge counts as sent.** The line is closed at the next transmission, or when the TX HUD goes stale.
- **A TX HUD can go stale only because the page's polls were held up for 3 s.** A read of the log does this, as the station's 73 logs the QSO ([sidekick.md](sidekick.md), **Tasks and cores**). The transmission's next event reopens the line, so its real falling edge decides the label.
- **With the clock unset** (`t` is 0), the rising edge starts a line, at the page's time.

### Which lines show

The lines shown are those of the last two minutes, the same window as the decodes (`SENT_RECENT_MS`; **Decode rows and tap to reply**), together with any as recent as the oldest decode slot kept. The list therefore stays one stretch of time. For example, three CQs sent every other FT8 slot with nobody answering span 90 s, and all three show.

A line older than that goes on the next tick, with no event needed. If the newest lines showed whatever their age, a phone back from sleep, or a station left idle, would show transmissions from long before with no decodes around them (maintainer, 2026-11-23).

No filter hides a line, a line takes no tap, and it does not count in the Decodes bar's tally.

Rows' **What you sent** switch (`show_sent`, **Decode sort and filter**; maintainer, 2026-11-28) hides the lines, in the live list and in the history. It does not hide a **Not sent** line, because that line is the one place that says why a slot was not counted once the slot has passed.

### Where the lines are kept

The page keeps the lines it saw: the newest sixteen, built from the TX HUD while the page is open, and saved in the state cache across a reload. Sixteen is more than two minutes can hold: an FT4 call sent every other period is eight transmissions in two minutes.

**The main board keeps every transmission in its heard ring** as it ends ([decode.md](decode.md), **The heard ring**). A page opened later, or a second phone, therefore shows the same transcript. The fill of the two minutes adds the ring's transmissions for slots the page has no line for, and the history shows them among its slots.

A line from the ring reads **Sent**, **Stopped** or **Not sent** without a reason, because only the live TX HUD carries the reason. Where the page also has a line for that slot, with its reason, the page's line is the one kept.

**In the code**

| What | Where |
| --- | --- |
| Folding a TX HUD event into the lines | `noteSentTx()`, `webapp/app/op_decodes.js` |
| The mode of a transmission | `txModeOf()`, `webapp/app/op_clock.js` |
| Slots and lines in one order | `decodeListOrder()`, `op_decodes.js` |
| A line's markup | `sentLineHtml()`, `op_decodes.js` |
| Keeping the ages counting | `refreshVisibleAgo()`, `webapp/app/app.html` |
| The label and its note | `sentLineModel()`, `op_decodes.js` |
| How far into a slot a whole transmission lasts | `SENT_FULL_MS`, `op_decodes.js` |
| Where the fill starts | `sentFill()`, `op_decodes.js` |
| Which lines show | `sentShown()`, `SENT_RECENT_MS`, `op_decodes.js` |
| Removing a line that has aged out | `expireSentLines()`, `op_decodes.js` |
| What the **What you sent** switch leaves | `sentKept()`, `op_decodes.js` |
| The lines the page keeps | `sentTx`, `op_decodes.js` |
| Adding the ring's transmissions | `mergeRingSent()`, `webapp/app/op_poll.js` |
| Host test | `webapp/tests/test_sent_lines.js` |
| Browser test, in headless Chrome against the simulator | `webapp/tests/browser/test_sent_lines.js` |

## Decode sort and filter

The Decodes bar is the row of controls at the top of the decode list. Its three controls, **Sort**, **Filter** and **Rows**, each open a panel: one orders the decodes in a slot, one hides decodes, and one chooses what a row shows. The sort and filters are applied by one function, `decodeViewOf()`, as each slot is drawn, so a change re-sorts what is on screen.

### The Decodes bar

The bar (`#dvBar`) is sticky at the top of the list. It is one row of pills of the same shape that does not wrap, and a pill is filled when it is active. The bar has no label, because it sits on the decodes it sorts; a screen reader hears "Decodes". While any decodes are on screen, a count "N/M", the decodes shown out of all of them, sits right-aligned in the row.

The bar shows once any decode is listed, and rows that a filter hides count as listed. If the bar showed only while rows were visible, a filter that hid them all would take away the control that turns it off. The page never empties its list, so once the bar shows it stays until a reload.

**The bar fits at 320 px wide and up.** This was measured in Chromium on 2026-11-28 with Farthest, "Filters · 2", Rows and a "128/140" count, the count's right edge at the bar's padding. If a pill is added and the bar does not fit, the controls keep their size and something on the bar gives way. The app is not scaled down instead, because text in a field under 16 px makes iOS zoom into it.

### How the panels behave

Each of the three opens a panel that drops from under the bar, with a caret pointing at its pill, and the pill is ringed while the panel is open. What opened the panel therefore stays in view. The panel is placed when it opens and again on a resize, because the bar's position moves with the slot bar and the activation line. These are the only panels in the app that are anchored to their control, because these are the only controls in a top bar that open one. Each choice in a panel is a row with a one-line explanation.

The rule for closing: a panel with buttons waits for one, and a panel without buttons is a menu.

| Panel | Kind | A choice takes effect | A tap outside |
| --- | --- | --- | --- |
| **Sort** | a menu | on the tap, which also closes the panel | closes it unchanged, as Escape does |
| **Filter** | waits for a button | on **Apply**. **Cancel** or Escape closes it unchanged | does nothing |
| **Rows** | switches | when the switch is touched | closes it |

The reasons differ with what each panel holds:

- Sort is a menu because a pick-one choice is the whole decision, and a wrong pick only reorders the list.
- Filter waits so that several ticks are never lost or applied by accident.
- Rows holds station settings, and a control on Operate acts when touched, with no Save button ([webapp_operate.md](webapp_operate.md), **Why not, on Operate**).

A tap on the pill of the open panel closes it unchanged, whichever panel it is (maintainer, 2026-11-28). For Filter the ticks are then discarded, as **Cancel** discards them. The pill sits under the panel's clear layer, so the tap is recognised by where the pill is drawn.

### Sort

Sort's rows are circles, filled when chosen, and the pill reads the choice, or "Sort" for Default.

| Choice | Order within a slot |
| --- | --- |
| Default | the order the slot was stored in: decodes to the station, then replyable lines with CQs strongest first, then the rest, then recent partners |
| Strongest | by SNR |
| Nearest, Farthest | by distance from the Station grid, for DX. A decode with no known grid sorts last under both |

Because replies go to the newest slot, and so that the 15 s rhythm stays readable, the sort applies within each slot and slots stay newest first.

Whatever the sort, a message to the station stays on top, and a decode that names a station in the queue comes next (**The queue in the decodes**).

### Filter

One pill holds all the filters, because a pill for each overran the bar on a phone. The pill reads "Filter", or the one filter that is on, or "Filters · N", and is filled when any filter is on.

The first two filters are pick-any, each a checkbox. The checkbox is a rounded square, because a circle reads as pick-one, and it is filled with a tick when on. **Apply** sets exactly what is ticked.

- **Replyable** keeps the rows whose message is replyable (**Tap a row to reply**). It goes by the message alone, whatever the clock says about the slot.
- **POTA/SOTA** keeps `CQ POTA` and `CQ SOTA`.

Under them is one choice on the worked marks (`#dvFilterNeed`; maintainer, 2026-11-27). It is modelled on GridTracker's call roster, which picks New, New + Unconfirmed or All Traffic.

| Choice | Hides |
| --- | --- |
| **All** | nothing |
| **No dupes** | a Dupe |
| **Needed** | a Dupe and a Worked, leaving New and New on band |
| **New only** | a Dupe, a Worked and a New on band, keeping New alone |

Each choice hides what the one before it hid. It is therefore one row of four, not ticks that could contradict each other, and the line under the row says what the picked choice hides. The pill names the choice, as in "Needed". A decode whose mark is not known is never hidden by it (**Worked and activation cues on decodes**).

The filters combine. Two kinds of decode are never filtered: a message to the station, and a decode that names a station in the queue (**Decode rows and tap to reply**).

There is no distance filter. Nearest and Farthest already order by distance, and a distance filter hid every decode with no known grid.

The sort and filters are kept per browser, in `localStorage`, as a convenience for each viewer.

### The mode filter

The mode filter is one row of three segments under the other filters in the Filter panel: **Both**, **FT8** or **FT4**, pick one (`#dvFilterMode`; maintainer, 2026-11-21). It is one row, not three, so the panel stays short.

It is shown and in force only while both modes are listened to, on any band. With one mode it is set aside and filters nothing. What the station listens to is chosen in the radio bar's drawer ([webapp_operate.md](webapp_operate.md), **Band and frequency**).

The filter hides the other mode's batches of decodes. Like every filter, it never hides a message to the station or a decode about a station in the queue, so a QSO on the hidden mode stays in view. That is the reason an earlier mode chip on the bar was taken away on 2026-11-13: with a mode hidden, its queue was hidden too, and nothing showed why slots went deaf (20 m, 2026-11-10).

The pill names the filter, as in "FT4 only", or counts it, as in "Filters · 2". It is saved with the rest of the view.

The mode filter lives in the panel and not on the bar, because a fourth pill overran the bar on a phone. Letting the operator pin one filter to the bar is an idea, not a plan (idea [s2dj](../roadmap/ideas.md#s2dj)).

### Rows

The Rows panel holds what the decode list shows, a switch for each (`#dvRows`, the pill after Filter; maintainer, 2026-11-28).

| Switch | Key | Default | What it shows |
| --- | --- | --- | --- |
| **Bearing** | `show_bearing` | off | the bearing on a row (**Decode rows and tap to reply**) |
| **Queue marks** | `queue_marks` | on | **The queue in the decodes** |
| **Worked marks** | `worked_marks` | on | **Worked and activation cues on decodes** |
| **Heard you** | `heard_marks` | on | [webapp_tools.md](webapp_tools.md), **Who hears me** |
| **What you sent** | `show_sent` | on | **What we sent** |
| **Slot bars** | `showSlotBars`, in this browser's storage | on | the slot bars (**Slot bars, and the ring that stands in for them**) |

The first five are settings of the station ([webapp_settings.md](webapp_settings.md), **Settings that live on the station**), so a switch changes every phone, and the panel says so. A browser that is not paired is refused with a toast, and the switch goes back.

They sit here, not in Settings, because they change only these rows, and they sit beside the sort and filters that change the rows too. All of them are here, so they have one home, and Settings › Display says where they are.

The pill reads Rows, and is filled while any switch is off its default.

A switch moves in the frame its tap is drawn in. The list and its history are redrawn once, 300 ms after the last of a burst of taps (`ROWS_SETTLE_MS`; **Decode rows and tap to reply**). A tap waits while a redraw runs, and a redraw took 146 ms for 285 rows at a 4× CPU slowdown (2026-11-28), so a redraw for each tap held up the next tap.

### Slot bars, and the ring that stands in for them

One Rows switch, **Slot bars**, belongs to this browser and not to the station (maintainer, 2026-12-20). It is kept in the browser's storage, and sits under the panel's second note, "Saved on this device only". A phone wants the room for decodes where a desk's screen does not, and a station setting would make every browser the same. Like any other switch off its default, it fills the Rows pill when off.

With the switch off, the slot bars are hidden (`body.nobars`): the top row and each channel's row alike. The list takes their room. The activation line stays.

**A ring beside Rows stands in for them** (`#dvRing`; maintainer, 2026-12-21). There is a ring for each mode listened to, FT8's outside and FT4's inside, and each sweeps over the slot of its mode.

- The ring of the mode on the air is red, or amber when the transmission is halted or sends no RF.
- The transmit readout sits beside it, cut to what fits: "4.9 W · 1.30" for "4.9 W · SWR 1.30", and "Sweep" for a sweep. A screen reader is read the whole readout.
- The other mode's ring is empty while its slot is muted.
- While the station receives there is no text.

With the ring, a transmission moves nothing on Operate. Before the ring, the bars came back for each transmission, four rows on two bands, and the list moved down and up every 15 s of a QSO.

**The bars come back** in two cases, even with the switch off:

- for a receive cue (**The slot bar's receive cues**), because the ring has no room for the cue's text;
- for a transmission, Tune, a sweep or a muted slot when there is no ring. That is before any decode is listed, when the Decodes bar is not yet shown.

The switch is Operate's alone. Every other tab has the ring's row either way ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**).

**In the code**

| What | Where |
| --- | --- |
| Sorting and filtering a slot as it is drawn | `decodeViewOf()`, `webapp/app/op_decodes.js` |
| Whether the bar shows | `decodeBarShown()`, `op_decodes.js` |
| Opening and placing a panel | `openDvPanel()`, `placeDvPanel()`, `op_decodes.js` |
| A tap on the open panel's pill | `dvTapOnPill()`, `op_decodes.js` |
| The Default order, stored with the slot | `decodeSortCmp()`, `op_decodes.js` |
| Applying the ticked filters | `decodeViewWithFilters()`, `op_decodes.js` |
| The Filter pill's text | `decodeFilterLabel()`, `op_decodes.js` |
| What each choice on the marks hides | `DV_NEED_HIDES`, `op_decodes.js` |
| Whether the mode filter is offered | `decodeModeFilterOn()`, `op_decodes.js` |
| The view in force, with the mode filter or the marks filter set aside | `decodeViewInForce()`, `op_decodes.js` |
| The Rows switches and their defaults | `DV_ROW_PREFS`, `webapp/app/page.js` |
| A Rows switch touched | `setRowPref()`, `page.js` |
| Whether the Rows pill is filled | `decodeRowsChanged()`, `page.js` |
| The Slot bars switch | `showSlotBars`, `page.js` |
| The ring | `slotRingModel()`, `webapp/app/op_clock.js` |
| Whether the slot bars show | `slotBarsShown()`, `op_clock.js` |
| Host test of the sort and filters | `webapp/tests/test_decode_view.js` |
| Host test of the ring, and of when the bars show | `webapp/tests/test_band_columns.js` |
| Browser test that the list does not move | `webapp/tests/browser/test_band_columns.js` |

## Worked and activation cues on decodes

A decode row says what the station's log knows of its sender, and at an activation whether the sender is an activator too. This section covers the worked marks, the switch that turns them off, and the activator badges. The cues on decodes, the activation line and Operate's read of today's QSOs are one file, `webapp/app/op_cues.js` ([webapp.md](webapp.md), **Build**, The script by area, Operate's files).

### The worked marks

**What the log knows of a decode's sender is the main board's.** As each decode goes to the sidekick, the main board looks the sender up in the whole log, imported QSOs included ([logging.md](logging.md), **The store on the main board**). It sends the answer as three bits on the `DECODE` message, in the field `wk`:

| Bit | Meaning |
| --- | --- |
| 1 | a dupe: worked today on this band, and at an activation, at the station's references |
| 2 | worked on this band, on any day |
| 4 | worked on any band |

The marks therefore need no read of the log in the browser.

**FT8 and FT4 count as one mode** (maintainer, 2026-11-27). POTA counts every digital mode as DATA, and ARRL's awards count the two together.

Each decode row carries one mark, the first of these that holds. One function, `workedMark()`, picks it:

| Mark | Look | Meaning |
| --- | --- | --- |
| **Dupe** | grey | another QSO would not count |
| **Worked** | outlined | in the log on this band |
| **New on band** | accent | worked, but never on this band |
| **New** | accent | never worked |

A row has no mark when the event carries no bits. The order follows WSJT-X, which ranks a new call before a new call on the band. The dupe is GridTracker's "worked today, at that park, on that band", and WSJT-X 3.0 likewise sets a station worked today or yesterday apart from one worked before.

A mark is a cue, never a block: a tap still replies.

The callsign card says when the sender was last worked today, with "· worked today" in its summary, which explains why one of its decodes reads Dupe.

### Turning the marks off

Rows' **Worked marks** switch (`worked_marks`, **Decode sort and filter**) takes the marks off the rows. It also sets aside the Decodes filter on the marks: the Filter pill does not name that choice, and the panel hides its row. The choice picked there comes back when the marks do. The main board sends the bits either way.

### Activator badges

While the station has references (`act_refs`; [webapp_settings.md](webapp_settings.md), **Settings › Station**), Operate reads today's QSOs for the progress line (**Activation progress**). It reads them only then. The same read primes the activator-spot cache in `webapp/app/callinfo.js`.

A decode whose sender is a spotted FT8 activator gets a badge with the sender's reference. This works online only.

| The spot | The station | Badge |
| --- | --- | --- |
| POTA | at a park | **P2P** |
| SOTA | at a summit | **S2S** |
| either | otherwise | the plain programme, POTA or SOTA |

A decode's mode comes from the length of its slot.

**In the code**

| What | Where |
| --- | --- |
| The lookup in the log, on the main board | `qso_log_store_worked()`, `components/qso_log/qso_log_store.cpp` |
| The mark for a row | `workedMark()`, `webapp/app/op_decodes.js` |
| Setting the marks filter aside | the `workedOn` argument of `decodeViewInForce()`, `op_decodes.js` |
| Operate's read of today's QSOs, and priming the spot cache | `refreshOpLog()`, `webapp/app/op_cues.js` |
| A spotted activator | `CallInfo.activeSpotFor()`, `webapp/app/callinfo.js` |
| The card's "· worked today" | `callSummaryText()`, `callinfo.js` |
| Host test | `webapp/tests/test_activation_cues.js` |

## The slot bar's activity trace

FT8 decodes arrive only at a slot's end, so the slot bar is the first word on whether anything is on the band and how busy it is. While the station receives, the bar draws where the signals are across the passband, and says about how many there are. This section covers the records the bar keeps, the strip of ticks, the count, the clock cue, and the event that feeds them. One function, `noteBandEvent()`, folds each event from the main board into those records.

The main board measures the activity ([decode.md](decode.md), **Band activity**). The page only draws it.

### The records

**Each channel's activity has a separate record**, because FT8 and FT4 number their slots differently. An FT4 period's index counts 7.5 s periods, and is about twice an FT8 slot's index. The page keeps three sets of records:

- `band.act` for FT8 and `band.act4` for FT4, chosen by the event's `md`. These two feed the top bars.
- `band.byCh`, one record for every channel by its place in the channel list. A band's own row of bars draws from it ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**, A row of bars per band).

With one record for both modes, every FT8 event after a stretch of FT4 alone read as older than the record held, and the strip stayed blank until a reload (bench, 2026-11-21). For the same reason, a place in the list whose mode changes starts its record again: a place that was an FT4 channel and became an FT8 one drew an empty bar until a reload (bench, 2026-12-20).

**The top bars' two records belong to two channels alone:** the first FT4 channel in the list, and one FT8 channel. The FT8 channel is the one on the band's standard dial where the station listens to it, and the first FT8 channel otherwise. With two bands, the second band's activity and decodes are not the first band's signals decoded, so they are kept out of these records and out of the clock cue's tally.

### The strip of ticks

While the station receives, white ticks rise from the slot bar's floor where stations are. The bar's width is the passband, 200 to 3000 Hz. That is the same axis as the transmit cursor, which is cyan so that the two are not confused. The strip therefore shows where the stations are, and whether the station's transmit offset sits among them or in a gap.

Each tick is one of the main board's frequency cells, 28 Hz wide ([decode.md](decode.md), **Band activity**). Its height is a share: of the part of the slot heard so far in which signals are on the air, the fraction in which the cell, or a cell beside it, held a signal. A station that is on for the whole slot therefore stands full height, about 85 Hz wide, and a fading one stands shorter. A cell that held a signal for less than 20% of that span (`ACTIVITY_STRIP_MIN`) is noise and is not drawn.

**Why the neighbours count.** An FT8 signal hops among 8 tones over 50 Hz, so one cell holds it about half the time, and a steady station drew as two or three ticks of half height. Counting the neighbours fixed that (**Measured**, at this section's end).

**Why frequency runs across, not time.** Every FT8 station transmits for the whole slot. On a real band a level for each block is therefore flat from 0.5 s to the slot's end (2026-10-27), and time across the bar carried nothing that the bar's fill does not.

The strip is drawn only when the record's slot is the one the bar shows, by the phone's clock, as the bar's fill is ([time.md](time.md)). Nothing is drawn while the station transmits.

### The count

Inside the bar, where the transmit readout goes while the station transmits, the text reads "≈N at ≥ -16 dB".

- **N is a median.** It is the median level of the blocks heard so far between 0.8 s and 70% of the slot. That span is inside every signal in both modes, so a gap between stations, or one burst, does not move the count.
- **Quiet** is shown for a count of 2 or less. With the antenna off, the QMX's own noise reads 1 or 2 (2026-10-27).
- **"≈30+ at ≥ -16 dB"** is shown from `ACTIVITY_COUNT_CAP` up, where the count flattens.
- **It is not the decode count.** It counts signals heard, decodable or not, so it is written with "≈".

**The floor is said on the label** (`ACTIVITY_MIN_SNR_DB`; maintainer, 2026-11-20). A frequency bin counts when it is 10 dB over its block's median, which is about -16 dB in the 2500 Hz bandwidth that the decode rows' SNR uses ([decode.md](decode.md), **Band activity**). Decodes weaker than that are not counted. The floor went on the label after a weak band's count read as broken (**Measured**, at this section's end).

### The clock cue

Signals heard and nothing decoded is what a clock too far off looks like. An empty band, a dead antenna and no audio do not look like it, because they hear nothing.

When the last two received slots each heard 8 signals or more (`CLOCK_CUE_MIN_SIGNALS`) and decoded a quarter of them or fewer, the bar's text turns amber and reads "Clock? N decoded of ≈M signals". The cue never touches the clock.

The tally behind the cue is kept as events arrive, by these rules:

- **Only FT8 counts.** The tally is FT8's decodes for each slot, because the activity it is compared with is FT8's. An FT4 decode (`sl` 75) counts toward no slot.
- **Only one channel counts.** With several FT8 channels on a band, the tally counts the one on the standard dial, else the first, and only decodes on that channel's dial. That is the channel the main board steps its clock by ([decode.md](decode.md), **Channels**), so a quiet second frequency neither raises the cue nor hides it.
- **A slot is closed a slot late**, when the activity of the slot after the next one arrives. A slot's decodes come after the next slot's activity has begun, up to 3 s into it on an HL2 listening to four channels. Closed at the next slot's first activity, every slot there counted 0 decodes, and a busy 40 m cued "Clock? 0 decoded of ≈25 signals" (2026-12-20). The cue therefore shows a slot later than the fault.
- **A slot the station sent in has no count and is skipped**, so the two slots need not be adjacent.
- **A slot the main board did not decode breaks the run.** The page reads this from the slot's `UNDECODED` event, served as `"d":9`, which the main board sends when it was transmitting, the decoder was busy, or decoding was paused ([decode.md](decode.md), **Slot lines**).

The last rule exists for a slot made deaf by overlap. A slot that an FT4 transmission fell in still hears signals. Counted as a failed decode, it cued "Clock?" in every slot of an FT4 QSO (2026-11-08). A slot the decoder was too busy for is the same.

### The activity event

The sidekick serves each `ACTIVITY` event from the main board in `/api/events` as `"d":8`, with these fields:

| Field | Meaning |
| --- | --- |
| `ch` | the channel, by its place in the channels the main board listens to. This is how the page tells one band's activity from another's |
| `md` | the channel's mode |
| `si` | the slot |
| `bm` | the length of a block, in ms |
| `b` | the first block in this event |
| `lo`, `hi` | the span the cells cover, in Hz |
| `v` | the levels, one for each block |
| `m` | each block's cell mask, in hex in wire byte order, with cell 0 in bit 0 of the first byte |

A record holds one slot: an event from a later slot starts the record over, and one from an earlier slot is dropped.

Activity is not state. A reload draws from the next event, so the slot it reloads in is partial.

The bar stays 18 px tall ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**). A waterfall of time and frequency would need more height; the masks are what one would be drawn from ([webapp_operate.md](webapp_operate.md), **Decisions a reference app would make differently**, Why no waterfall panel).

The station simulator sends made-up activity, so `tools/serve_webapp_local.py --sim` draws the strip and the count.

### Measured

| What | When and where | Result |
| --- | --- | --- |
| Decodes standing under a tick of half height or more, before and after the neighbours counted | 2026-10-27, 40 m | 18 of 29 before, 27 of 29 after, and 54 of 57 over the next six slots |
| The count against the decode count, busy bands | 2026-10-27 | within about 4 on busy 20 m (22 to 28 decodes), and within about 2 on 40 m (6 to 11 decodes) |
| The count against the decode count, a weak band | 2026-11-20, daytime 20 m, median decode at -17 dB | 8 to 11 against 13 to 23 decodes a slot: the stronger 40%. A label of "≈9 signals" read as broken |
| A clock about 1.6 s off for ten slots, after a reflash | 2026-10-27 | about 20 signals in each slot, 0 to 2 decodes, and the decodes' DT at −1.5 to −1.6 s |
| A real band with the clock right | 2026-10-27 | decoded 0.6 to 1.2 of its signals |

In the clock-off session, auto-sync could not recover the clock, because it steps the clock only from a slot with four decodes. The host test replays that session from a fixture that holds its slots, decode counts and levels only, and checks that the cue is on for exactly those ten slots.

**In the code**

| What | Where |
| --- | --- |
| Folding an event into the records and the tally | `noteBandEvent()`, `webapp/app/op_clock.js` |
| The channels the top bars draw and the tally counts | `barChannels()`, `op_clock.js` |
| Keeping one slot of activity | `noteActivity()`, `op_clock.js` |
| The strip, and the share under which a cell is noise | `activityStrip()`, `ACTIVITY_STRIP_MIN`, `op_clock.js` |
| The count | `activityCount()`, `op_clock.js` |
| The label, its cap and its floor | `activityLabel()`, `ACTIVITY_COUNT_CAP`, `ACTIVITY_MIN_SNR_DB`, `op_clock.js` |
| The clock cue | `clockCue()`, `CLOCK_CUE_MIN_SIGNALS`, `op_clock.js` |
| Host test of the strip, the count and the cue; it also holds the label's floor to the main board's threshold | `webapp/tests/test_band_activity.js` |
| The clock-off session's fixture | `webapp/tests/fixtures/clock_off_2026-10-27.jsonl` |

## The slot bar's receive cues

When a slot is not being decoded, the slot bar says why. On the other tabs the ring's row says it. The text is in the clock cue's amber, and the first cue that matches wins, in this order:

| Order | Cue | When |
| --- | --- | --- |
| 1 | **No audio** and why | no audio reaches the decoder |
| 2 | **Not decoding · decoder could not start** | the decoder failed to start |
| 3 | **Overload · ADC clipping** | an HL2 clipped with its LNA already at its floor, within the last 15 s |
| 4 | the clock cue | **The clock cue** |

The reason after **No audio** comes from the radio's state:

| Radio | Reasons |
| --- | --- |
| HL2, from its transport state | "HL2 starting", "no Ethernet link", "HL2 not answering", "HL2 busy, another program has it", "HL2 found, starting", "stream lost", "Listen has the radio" |
| QMX | "QMX not connected", "QMX connecting", "QMX audio down" |

A QMX reads "connecting" only once the main board has said a device is on the USB port. The main board reports the port when it changes, so a sidekick that has restarted has no word of it. With no CAT and no audio, that case reads "not connected", as the radio bar's **No radio** state does.

The two say different things: the radio bar's chip says what state the radio is in, and the slot bar says what that means for the slot. With no audio, the bar counts the slot by the phone's clock, and draws no activity.

The first three cues come from one function, `rxCue()`, and the clock cue from `clockCue()`; both are in `webapp/app/op_clock.js`. The host test `webapp/tests/test_rx_cue.js` holds the cues and the HL2's chip states.

## Activation progress

While the station has references, a line under the slot bar counts the day's progress toward each activation. It shows only then. One function, `activationCounts()`, does the counting, and `renderActLine()` draws the line.

For each reference the line shows its count of today's QSOs against its target, with a ✓ once the target is reached. The QSOs are the ones Operate reads for the cues on decodes (`opLog.rows`; **Worked and activation cues on decodes**).

- A QSO counts for every reference on its record, so a QSO of an n-fer counts for each of its references.
- A park counts calls that are unique by band, FT8 and FT4 being one mode (**The worked marks**). Its target is 10.
- A summit counts different calls. Its target is 4, which is SOTA's "four different stations".

The countdown to 0000Z is on the radio bar's Ready line ([webapp_operate.md](webapp_operate.md), **The radio bar**).

Both functions are in `webapp/app/op_cues.js`, and `webapp/tests/test_activation_cues.js` is the host test.
