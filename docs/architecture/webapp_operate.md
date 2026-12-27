# Web app: Operate

This file describes Operate, the web app's operating screen: the CQ row and the tries stepper, the regions pinned above and below the decodes, the panes of a wide screen, the polls that keep the page current, the radio bar with its drawer, and the band and frequency controls. It closes with the decisions other FT8 apps make differently. It is one of six files on the web app and the site. The hub, [webapp.md](webapp.md), has the opening for the whole app and a table of where each section is. Operate's decode list is in [webapp_decodes.md](webapp_decodes.md).

Three ideas organise this file:

1. **Only the decode list scrolls.** Status is pinned above it, and every control touched in the middle of a QSO is pinned below it, in thumb reach.
2. **The station decides, and the page asks.** The page holds no rule about what the radio can carry. It writes what the operator asked for, and shows the station's answer, or its refusal in the station's words.
3. **A control takes effect when touched.** Operate has no Save button and stores no mode: every call names its channel, and a change asks first only when it ends something.

**Terms.** The shared terms (main board, the P4, sidekick, Port A, slot, band, dial, channel, TX offset, queue, autoseq, QMX, HL2, CAT, SWR) are defined in [system.md](system.md), **Terms**. The app-wide ones (decode, heard ring, tries, TX HUD, config reply, pairing, Tune) are in the hub's Terms. This file also relies on these:

- A channel is **listened to** while the station receives and decodes it. A band **transmits** unless the operator has made it **receive only**. The **radio's band** is the band of the first channel listened to.
- **Parity** is which of the two alternating slots a station transmits in, even or odd. A **period** is one slot of a mode.
- A transmission is **armed** when it is set to go out at the next slot, **keyed** while the radio transmits it, and **halted** when the main board stops it.
- A **trip** is a radio's SWR protection stopping a transmission, and an HL2's **latch** is its form of one ([radio.md](radio.md), [hl2.md](hl2.md)).
- The **VFO** is the frequency the radio is tuned to, as the radio reports it. A band's **standard dials** are its usual FT8 and FT4 frequencies.
- The **slot bar** fills over the current slot, and the **ring** is its compact form. The **Decodes bar** sits over the decode list ([webapp_decodes.md](webapp_decodes.md), **Decode sort and filter**).
- The **dock** is the pinned bottom region. The **radio bar** is its bottom row, and the **drawer** opens from that bar.
- A **chip** is a toggle button, **lit** while what it names is on. A **sheet** is a card that opens over the page.

The flow, end to end: the page polls the sidekick once a second for events and every 5 s for the config reply, and redraws from them. The top region shows a slot bar for each mode or channel listened to, and the decode list scrolls under it. To call, the operator taps a button on the CQ row. The page posts the channel to `POST /api/cq`, the main board queues the CQ with a parity and a tries count, and the row draws the queued entry. When its slot comes, the TX HUD event turns that channel's slot bar red with power and SWR, and the radio bar names the channel on the air beside Stop. A stop, a trip or a lost link shows on the radio bar until it clears. To change band or frequency, the operator opens the drawer and taps a chip. The page cancels what the change ends and writes the whole channel list, which the station takes or refuses with a reason. On a wide screen the same parts sit in panes: columns of decodes, the QSOs and the map.

## The CQ row

The CQ row is the last row of Operate's queue and is always present. It shows the queued CQ, or the controls that call one, and one function, `renderCqRow()`, draws it. The row's code is in `op_queue.js`, together with the tries stepper, the TX HUD's state and the queue ([webapp.md](webapp.md), **Build**, The script by area).

A queued CQ is an ordinary queue entry with a tries count ([autoseq.md](autoseq.md), **Tries**), drawn here instead of among the QSO rows. The page keeps one `queue` object, filled from the `QUEUE_ENTRY` event stream. The QSO rows and the CQ row both read it, and the CQ is the entry whose call is `CQ`.

The row sits above the radio bar and below the scrolling QSO rows, not inside them, so a long queue neither hides it nor loses rows to it. It is static markup, `#opCqRow` in `app.html`, because the QSO rows are rebuilt on every poll. The Sends text sits over the status line on the left, and the controls are on the right.

### Calling CQ: a button per mode, or one drop-down

While no CQ is queued, the right of the row holds the controls that call one. Which controls show depends on the channels the station may transmit on.

**CQ FT8** and **CQ FT4** show while every channel that transmits is on one band, as on a QMX always. There is a button for each mode on that band: one button with one mode, two with both. Each keys the transmitter in one tap, as Reply does, and its label is the mode it calls in.

**Call CQ ▴** takes their place once the channels that transmit span more than one band, as an HL2's may, or once a mode has two of them. Two **CQ FT8** buttons would not say which channel each calls on (maintainer, 2026-12-17). The one button opens a drop-down hung from it, placed the way the Sends text's menu is (**The Sends text**):

- The drop-down has a row for each channel on a band that is not receive only. A row gives the channel's band, mode and frequency: **20m FT4 14.080**.
- A tap on a row keys the transmitter on that channel. A tap outside closes the drop-down and sends nothing.
- A receive-only band's channels are left out, and a line names those bands: "40m is receive only."

The list of transmit channels decides between the two, not the kind of radio (maintainer, 2026-12-17). An HL2 on one band has the buttons, and a QMX, which listens to one band, never sees the drop-down. A button per channel would not fit the row past two, and a drop-down for one band would cost every QMX call a tap.

Two cases have no transmit channel to offer. When every band is receive only, the buttons are the modes of the radio's band, and the main board refuses the call with its reason. Before the first config arrives, **CQ FT8** stands alone, and a tap on it answers "No band yet" in a toast.

Both controls send `POST /api/cq`. The body names the channel to call on by its mode and its dial in Hz, for example `FT4 14080000` ([autoseq.md](autoseq.md), **The queue**). The main board refuses a channel it does not listen to. It picks the parity and the tries, and both show on the row once the CQ is queued. With no radio ready the main board refuses the call, as it refuses a reply, and the toast says why: "Calling CQ failed: No radio" ([autoseq.md](autoseq.md), **Where entries come from**).

### A call names its channel, and nothing about the CQ is stored

The buttons and the drop-down store nothing: every call carries its channel (maintainer, 2026-12-07 and 2026-12-17). An earlier row had one **Call CQ** button, and before it a button that set the mode it called in, a state kept on the station. That design cost two taps to call in the other mode, and a call went out in whichever mode the button was last left on, from any phone.

The call controls are hidden once a CQ is queued. A queued CQ keeps its channel, and changing it is × and a call again (maintainer, 2026-11-20).

The row has no gear to Settings. The chooser on the Sends text does what a gear was for, and the rest of the Station page is a tap away in the radio drawer ([webapp_settings.md](webapp_settings.md), **Settings › Station**). The call controls use that width, so the row fits a 320 px phone with two buttons or with **Call CQ**, the Sends text cut short with an ellipsis.

### Once a CQ is queued

Three controls take the place of the call controls:

- **The parity**, **Even ⇄** or **Odd ⇄**, says which of the two alternating periods the CQ goes out in. A tap moves the CQ to the other period (`POST /api/queue/parity`), for a strong station nearby.
- **The count** of tries opens the tries stepper (**Tries on a queue row**).
- **×** ends the CQ (`POST /api/queue/cancel`). It stops a CQ that is on the air in the same press, because the main board stops a cancelled entry that is transmitting ([autoseq.md](autoseq.md), **The slot cycle**).

### The Sends text

The Sends text shows what a CQ transmission carries: `CQ`, the modifier if there is one, the call, and the first four characters of the grid. It mirrors autoseq's `generate_cq_text_into()`, so the preview matches the transmission.

The text is also the button that opens the chooser for what the CQ sends, and it carries the mark of a menu. The chooser is a menu that rises from the row. It is one of the Decodes bar's panels, placed above its bar instead of under it ([webapp_decodes.md](webapp_decodes.md), **Decode sort and filter**), so a tap on a choice sets it and a tap anywhere else closes the menu unchanged.

The menu's rows are a plain CQ, the modifiers that **Type** in Settings › Station offers by name, and a last row for any other modifier. A choice writes the Station key `cq_mod`, the key that Type writes. The setting therefore has one home and two controls, and every phone shows it.

**The last row, Other…, is typed in the menu** (maintainer, 2026-12-08). On first use on a phone, a trip to Settings for one word was a detour. A tap on the row shows a box under it, holding the word in use if there is one, and **Set**. The menu stays open. Set or Enter writes a word that passes Settings › Station's check and closes the menu. Any other word is refused in a toast, and the box is kept. Once a word is set, the row reads it: "CQ HI".

**The menu lifts over the on-screen keyboard.** A panel that rises from the foot of the screen would sit under the keyboard. While the keyboard covers the panel's bar, the panel's foot is therefore the keyboard's top, and its height is the room left in view. The page reads both from `window.visualViewport`, and places the panel again whenever that resizes or scrolls.

### The park or summit reference

**CQ POTA** and **CQ SOTA** each carry a link to where the reference is set. With no reference of that programme set, the link reads "Add a park reference ›" or "Add a summit reference ›". Otherwise it reads the first reference and how many more there are: "US-1234 +1 ›".

The link closes the menu and opens the references sheet over Operate (maintainer, 2026-12-09). The sheet holds Settings › Station's list, each reference with its ×, and its Add, all drawn by the same code as on that page. It also has a box whose example is a park or a summit, by the link tapped, and **Done**. Each add and each remove is written as it is made, and the sheet stays open for another. Done, Escape or a tap outside closes it. The sheet's card sits at the top of the screen, clear of the keyboard its box brings up.

Adding the first reference makes the CQ a CQ POTA or a CQ SOTA, as it does from Settings › Station ([webapp_settings.md](webapp_settings.md), **Settings › Station**, Activation), which is what the link is for.

Three choices shaped this:

- The link first went to Settings › Station. That took the operator off Operate in the middle of choosing a CQ, and left the way back to them.
- A list of references does not go in the menu itself, because it would turn a choice of what the CQ sends into a form.
- The link never gates the choice: CQ POTA can be picked with no park set.

**Not yet built** (epic [I18](../roadmap/activator-mode.md), A3): the add screen with search and a nearby list.

### The grid the CQ carries

Under the menu's rows is the grid the CQ carries. It is there because the grid is one of the three things the CQ sends, and the setting a portable operator changes most (maintainer, 2026-12-08).

A box holds the grid, with **Set** beside it. Set writes the Station key `grid` through the check and the write that Settings › Station uses, and closes the menu. A value that is not a grid is refused in a toast, and the box is kept. The grid is a box and not a link, unlike the references, because it is one short value, as Other's word is.

**Set from GPS ›** is the hand-off that the Grid field in Settings makes ([webapp.md](webapp.md), **A non-secure origin**), with one difference: the phone comes back to Operate, where it was asked for, not to Settings (maintainer, 2026-12-09). The return address is the `#operate` hash route. Because the menu has closed by then, the hand-off's progress and a refusal show as toasts. The question about the grid is asked on whichever page the phone comes back to.

### The status line

The status line reads "Not calling", or the queued CQ's channel, what it is doing, and its parity:

- "FT8 14.074 · Calling · even" when the queue holds no other station.
- "FT4 14.080 · Waits for the queue · odd" once a real QSO is active, because every live QSO outranks a CQ ([autoseq.md](autoseq.md)).

The channel comes first, as mode and dial (maintainer, 2026-12-08). Once a CQ is queued its call buttons are gone, so nothing else on the row says which channel it is on. With several bands the mode alone would not say either; the frequency says the band.

A narrow phone cuts the end of the line, which is the parity, and the parity is on its button too. The mode once sat at the end, and was dropped for being cut off (bench, 2026-11-21).

### Stop, during the station's CQ, ends the CQ too

The radio bar's Stop reads **Stop CQ** while the CQ is what is on the air. It posts `/api/tx/cancel` and then the CQ's `/api/queue/cancel`. During a QSO message it reads **Stop TX** and cancels only that transmission. Without the second post, the CQ stayed queued and the next one went out a cycle later, whatever the operator had tapped.

Which of the two it is comes from the text on the air, which starts with `CQ ` for a CQ, and never from the queue. The CQ stays queued behind a QSO that answers it, so the queue can hold a CQ while the station's report is what transmits.

### The CQ decode color

The color of a CQ decode's text (`--good-hot`, used by `.c-cq`, in `app.html`) is `#007a00` in light mode and `#4ade80` in dark mode. The light value was once `#00c800`, which at about 2.3:1 on white fails WCAG's 4.5:1 minimum contrast for text.

### Tests

- `webapp/tests/test_cq_row.js` is the host test of the call buttons, the chooser's rows and the status line.
- `webapp/tests/test_channels.js` is the host test of the drop-down's rows.
- `webapp/tests/browser/test_cq_row.js` runs a browser 320 px wide: a button per mode, each posting its channel, then **Call CQ** with four channels on two bands and the drop-down inside the screen.
- `webapp/tests/browser/test_band_chips.js` runs the buttons with one band.
- `webapp/tests/browser/test_several_bands.js` runs the drop-down with two bands, and the buttons again once one band is receive only.

**In the code**

| What | Where |
| --- | --- |
| Drawing the row; the CQ among the queue's entries | `renderCqRow()`, `op_queue.js`; `#opCqRow`, `app.html` |
| Which call controls show | `cqCallModel()`, `cqCallShown()`, `op_queue.js`; `#cqCallFt8`, `#cqCallFt4`, `#cqCallBtn` |
| The channels the station may transmit on | `transmitChannels()`, `op_band.js` |
| The body of `POST /api/cq` | `cqCallBody()`, `op_queue.js` |
| The drop-down's rows | `cqMenuModel()`, `op_queue.js`; `#cqCallSheet`, `DV_PANELS.cqCallBtn` |
| The line naming receive-only bands | `rxOnlyBandsLine()`, `op_band.js` |
| The Sends text | `cqSendsText()`, `op_queue.js`; `generate_cq_text_into()`, `components/autoseq/autoseq.cpp` |
| The chooser, and placing a panel above its bar | `#cqSendsBtn`, `#cqSendsSheet`, `DV_PANELS.cqSendsBtn`; `placeDvPanel()`, `op_decodes.js` |
| The chooser's rows | `cqSendsChoices()`, `op_queue.js` |
| Writing `cq_mod` | `SettingsUi.setCqMod()`, `settings_ui.js` |
| Other's box and its check | `#cqOtherInput`; `cqModOk()`, `settings_ui.js` |
| Lifting a panel over the keyboard | `dvPanelLift()`, `op_decodes.js` |
| The reference link's text | `cqRefLinkText()`, `op_queue.js`; `.dvflink` |
| The references sheet | `#refsSheet`; `SettingsUi.openRefsSheet()`, `renderActRefs()`, `addActRef()`, `settings_ui.js` |
| The grid's box, check and write | `#cqGridInput`; `SettingsUi.gridFormatOk()`, `setGrid()`, `settings_ui.js` |
| Set from GPS, and the return to Operate | `SettingsUi.locateGrid()`, `settings_ui.js`; `applyHashRoute()`, `app.html` |
| Asking about the grid on return | `handleGeoReturn()`, `settings_ui.js` |
| The status line | `cqStatusText()`, `op_queue.js` |
| Whether the transmission on the air is the station's CQ | `txIsOurCq()`, `op_queue.js` |

## Tries on a queue row

Every queue row's count is a button that opens the tries stepper, where the operator changes how many tries one entry gets. The stepper is `#opTriesEdit` in `app.html`.

The count reads `2/6 tries`: the tries sent, of the limit ([autoseq.md](autoseq.md), **Tries**). It reads `· custom` after that when the count was set on the entry itself. The stepper is static markup under the CQ row, for the reason the CQ row is static (**The CQ row**).

### The stepper

The stepper is `[−] n [+]`. It names the entry and what its count bounds, with the tries already sent: "K9ABC · tries at each step", "CQ · tries in all". It steps from 1 to 20 for a QSO and from 1 to 99 for the CQ.

- **− and +** repeat while held: after 450 ms, every 100 ms. The count is not typed (operator decision 2026-10-14).
- Buttons carry `touch-action: manipulation`, so quick taps do not zoom the page on iOS.
- **A change applies without a Save**, about a second after the last tap, because an Operate control takes effect when touched (**Why not, on Operate**). It is sent as `POST /api/queue/tries` with the body "`<entry_id> <tries>`".
- **Use default** sends 0, and the entry follows the Tries setting in Settings › Station again.
- **Done** closes the stepper, and so does the entry ending.

### A count that would end the entry

A count at or below the tries already sent ends the entry, so the stepper does not send it without being asked. It says so, "2 already sent: this ends this step, after the try on the air if there is one.", and waits for **End it**.

**In the code**

| What | Where |
| --- | --- |
| The stepper's markup | `#opTriesEdit`, `app.html` |
| Repeating while a button is held | `holdRepeat()`, `page.js` |
| The ranges | `TRIES_MAX_QSO`, `TRIES_MAX_CQ`, `op_queue.js` |

## Operate's pinned regions

Operate keeps its status on top and its controls at the bottom, and only the decode list scrolls. Decodes are the scarce resource on a phone, and every control touched mid-QSO stays in thumb reach however long the list grows on a busy band (operator, 2026-10-24). One function, `layoutDock()`, measures the two pinned regions so that the panels fit between them.

### Why the regions sit outside the Operate panel

Each tab is a separate scrollport (`#viewTrack > section`), and the tabs sit on a track that a CSS transform moves. Neither a sticky nor a fixed element inside a panel therefore stays on screen, so both regions are outside the track:

- **The top region**, `#opTop`, sits at the top of `#viewport` and shows on every tab. "Am I on the air, and is RF going out" matters on QSOs and Tools too, and a row that stays put keeps the tabs from jumping (operator decision 2026-10-26). Every panel starts below it (`--optop-h`).
- **The bottom region**, `#opDock`, is a fixed sibling of the tab bar, hidden off Operate (`body.on-operate`). Only `#view-operate` ends above it (`--dock-h`).

`layoutDock()` measures both regions and the tab bar. A hidden region reports a height of 0, and the last height is then kept, so leaving Operate does not resize the panel and clamp its scroll. The SWR sweep page is a separate page and has neither region.

### Top, on every tab but Operate: the ring

On every tab but Operate, the top region is a slim row holding the ring (`#opRingRow`; maintainer, 2026-12-22). This is the ring that stands in for the slot bars beside Rows ([webapp_decodes.md](webapp_decodes.md), **Decode sort and filter**). FT8's slot is the outer ring and FT4's the inner, whatever bands are listened to and whatever the **Slot bars** switch in Rows says.

- While the station receives, the row holds the ring alone.
- While the station transmits, tunes or sweeps, the whole row turns red and shows the readout. It is amber when the transmission is halted or sends no RF. "Am I on the air" is thus read at a glance from any tab.
- A receive cue ([webapp_decodes.md](webapp_decodes.md), **The slot bar's receive cues**) is amber text beside the ring.

The row is one height whatever it says, so the page under it never moves. A tap goes to Operate, where Stop is. The row is a button to a keyboard and to a screen reader, which reads out each mode's parity.

Two slot bars on this row were turned down. They spent a phone's height on band activity, which is only of use beside the decodes, and with several bands they were blank.

### Top, on Operate: the slot bar

On Operate with one band listened to, the top region is the slot bar: a bar that fills over the current slot, with a tag at its left for that slot's parity, **E** or **O**. With more than one band, a row of bars per band takes its place (**A row of bars per band**).

- **A tap on the row** scrolls the decodes back to the newest slot. The row is a button to a keyboard and to a screen reader.
- **The bar is 18 px high** whether or not the station transmits, so the row never changes height.
- **The countdown runs while audio arrives**, CAT or not, because the HL2 has no CAT. With no audio the bar still counts the slot and says why ([webapp_decodes.md](webapp_decodes.md), **The slot bar's receive cues**). It is blank only with no word from the main board.

At an activation, one line sits under the bar ([webapp_decodes.md](webapp_decodes.md), **Activation progress**). The decode count and the CAT, Audio and Link checks are not here: they are in the drawer's status line. The Decodes bar (`#dvBar`) is not pinned either: it is sticky at the top of the scrolling list.

### A bar per mode listened to

There is a bar for each mode listened to, on any band (maintainer, 2026-11-21, option C of three mocked up).

- With FT8 and FT4 both on, there are two bars, FT8's with FT4's under it, each across the row.
- With one mode, there is one bar across the row. It runs on FT4's timing when FT4 is heard alone.
- FT8 on two bands is one bar, because the two share FT8's slots.

Each bar fills over the slot of its mode, 15 s for FT8 and 7.5 s for FT4, with an E or O tag, and draws the activity and the count of its channel.

The bar whose mode the next transmission is in (`md` in the `SLOT_STATE` event) carries a cyan cursor at the transmit offset, and turns red with the readout while that transmission is keyed. Tune and a sweep have no mode: they use the bar of an armed transmission, or the first bar when nothing is armed. A receive cue shows on the first bar.

Three other layouts were tried or turned down:

- **Side by side.** Each half's strip had half the width to draw the passband in, and its text was crowded (maintainer, 2026-12-20).
- **Two lanes inside the one bar.** There was no room for the readout.
- **A main bar with a thin lane under it.** FT4 would have had no activity.

One bar for both modes is what the two replaced. With both on, an armed FT4 call turned the one bar to FT4's timing and hid FT8's activity while showing FT8's count (bench, 2026-11-21).

### RX muted

While one bar is red, the other is **RX muted**, and stays so to the end of each of its slots that the transmission touched. The radio is half-duplex, so that channel hears nothing while another transmits, and the decoder skips each slot a transmission overlaps ([decode.md](decode.md), **Deaf by overlap**). An FT4 transmission therefore costs the whole FT8 slot it falls in.

A muted bar shows static grey diagonal stripes, no fill and no activity. It keeps its E or O, and its text is "RX muted". The label is there because the bar went quiet with nothing saying why (maintainer, 2026-11-21).

One consequence: while an FT4 CQ calls with both modes on, FT8 decodes nothing, because a call every 15 s falls in every FT8 slot (bench, 2026-11-21).

The word is "muted" because that is the rig term for a receiver cut while keying. "Deaf" also means a receiver with poor sensitivity.

### What a bar draws

| State | The bar |
| --- | --- |
| Receiving | Blue fill at full height, with a strip of where the stations are, on the frequency axis the cursor uses, and an approximate signal count. Each bar draws its channel's strip and count, or the clock cue ([webapp_decodes.md](webapp_decodes.md), **The slot bar's activity trace**). |
| Transmitting | Red, with the readout inside: "4.9 W · SWR 1.30" from the TX HUD event, "Tune · …", "— W" before the first reading, or "Write blocked". |
| Transmission halted | Amber. |
| Keyed with no RF | Amber, reading "0.0 W · no RF". |

The fill is full height while receiving because the station strip's white ticks read over the blue fill (operator decision 2026-10-27, after trying the fill as a thin line along the top).

"No RF" shows when a keyed transmission still reads 0 W 1.5 s in, which is past its first tone and its first meter reply. The radio is then keyed and sending nothing, and the SWR it reports means nothing (operator decision 2026-10-26).

### A row of bars per band

With more than one band listened to, each channel has a row to itself, grouped by band (maintainer, 2026-12-18). The rows are sticky under the Decodes bar. A channel has its row, not a share of its band's row, so that its bar is the row's width (maintainer, 2026-12-20).

Each row holds the band's name, "RX only" when the band is receive only, and the channel's slot bar with its E or O. The bar fills over its mode's slot and draws its channel's activity and count, "FT8 ≈7" or "FT4 quiet", from that channel's record. The record is kept per channel, by the `ch` field of each activity event.

The rows are stacked, a channel a row, whatever the screen's width. With columns of decodes, each band's rows sit over its column (**A column per band**).

Transmitting and muting follow the top bars:

- The bar of the channel on the air is red with the readout. The TX status's dial names that channel.
- Tune and a sweep name no channel. They take the first channel of a band that transmits.
- Every other bar reads "RX muted" meanwhile, and for as long as its mode's top bar would.
- A receive cue shows on the first bar.

**These rows are Operate's slot bars, and the top row is hidden** (`body.heads.on-operate`), because two rows said the same thing. A tap on them scrolls to the newest slot, as a tap on the top row does. One band has the top row alone.

The rows exist because the top row's bars drew the first band's activity alone, and a second band's signals showed nowhere.

### A column per band

On a wide screen, Operate's decodes start as a column per band, in band order (maintainer, 2026-12-18). That happens with two to four bands listened to (`PANES_MOST`; maintainer, 2026-12-25), on a screen that has one of the page's 26 rem columns for each: 52, 78 or 104 rem. This automatic layout is part of `paneLayout()` (**Operate's panes**). The styles in `app.html` start at the first of those, which is that file's one width query, and take the number of columns from `--dcols`.

- A slot goes under its channel's column.
- A message the station sent goes under the channel it went out on. The TX status's dial names it, and the line keeps it as `fq`.
- The older history under them is split the same way.
- Each column's rows of bars sit over it, side by side.

One band, five or more bands, or a screen too narrow for a column each starts as one column. The page never decides which bands share a column, because that would change with the window. The operator decides (**Operate's panes**).

The other tabs' content keeps the one-column width, centred.

Columns exist because both bands' slots interleaved in one strip a column wide, with the rest of a wide screen empty.

The station takes three bands today, so the browser test runs three and the node test holds four. Four bands need a fourth HL2 receiver, which the station does not have: **not yet built: row [zykw](../roadmap/several-channels.md#zykw)**.

### The bottom region

The bottom region holds, top to bottom:

1. The QSO rows.
2. The CQ row.
3. The tries stepper, while it is open.
4. The radio bar.
5. The drawer, while it is open, below the bar.

A QSO row is one line: the call, its channel while more than one is listened to, `n/N tries`, the state, and ×. The channel is the mode, **FT8** or **FT4**, from the entry's `md`. With more than one band listened to, the band goes before it, **10m FT8**, from the entry's dial, `fq`, so the QSOs of two FT8 bands are told apart. Where a band has two channels of one mode, the frequency follows the mode.

About two rows show before the rows scroll in place, with no label and no empty line. Rows scrolled out of sight show as a fade and a count at that edge, "+2 more ▾" below and "1 above ▴" above (operator request 2026-10-25). The fade and the count take no taps.

### The queue's rows in columns

The queue's rows lie in as many columns as fit (maintainer, 2026-12-26: "take advantage of the extra width we have, for the queue"). The rows are a grid of columns at least 22rem wide, filled in order left to right and then down. The grid is two lines tall, with the rest behind "+N more".

- On a phone, or with one column of decodes, that is one column.
- With columns of decodes and no pane, the queue's columns are within the dock's width.
- Beside a map or the QSOs (`body.pside`), the queue alone takes the window's whole width, under the panes. The dock already covered that part of the panes and showed nothing there. The CQ row and the radio bar stay at the decode columns' width, so Stop TX and the CQ button do not move.

### Measured

These are from the browser on 2026-10-26, at 402 × 874 pt, the iPhone 17 Pro's screen, with no title row or status line. The second column is what the design canvas drew.

| What | Measured | The canvas |
| --- | --- | --- |
| The decode list under the Decodes bar, drawer closed, with two QSOs and an activation line | 512 pt | about 510 pt |
| What the list loses with the drawer open | about 190 pt | about 150 pt |

The drawer is taller than the canvas's because it adds the radio's line. On the phone, Safari's bars take more. The layout passed the operator's phone check on 2026-10-26, unmeasured there.

**In the code**

| What | Where |
| --- | --- |
| Measuring the regions and the tab bar | `layoutDock()`, `page.js` |
| The two regions | `#opTop`, `#opDock`, `app.html` |
| A tap on the top row, on any tab | `slotRowTap()`, `page.js` |
| The ring's model | `slotRingModel()`, `op_clock.js` |
| Whether audio is arriving | `radioLive()`, `op_clock.js` |
| The bars, one per mode | `slotBarsModel()`, `op_clock.js`; host-tested by `webapp/tests/test_cq_row.js` |
| How long a bar stays muted | `slotMuteUntil()`, `op_clock.js` |
| The readout | `txReadout()`, `op_radio.js` |
| Whether each band gets rows of bars | `bandHeads()`, `op_clock.js` |
| The rows of bars per band | `colBarsModel()`, `op_clock.js`; `#opColHeads`; host-tested by `webapp/tests/test_band_columns.js` |
| A channel's activity record | `band.byCh`, `op_clock.js` |
| A column's width, and the count of columns | `DECODE_COL_REM`, `op_clock.js`; `--dcols`, `app.html` |
| Putting decodes into columns | `decodeColumns()`, `op_decodes.js` |
| Putting older history into columns | `olderPut()`, `op_poll.js` |
| A QSO row's channel tag | `queueModeTag()`, `op_queue.js` |
| The fade and the count of hidden rows | `renderQueueMore()`, `op_queue.js` |
| The queue's grid and its full-width box | `#opQueueRows`, `#opQueueBox`, `app.html` |
| Browser test: the ring row, and a column per band | `webapp/tests/browser/test_band_columns.js` |
| Browser test: the queue in columns | `webapp/tests/browser/test_queue_wide.js` |

## Operate's panes

A wide screen's room is the operator's to fill (maintainer, 2026-12-25). Operate is a row of panes: one or more columns of decodes, each one of the page's columns wide, then at most one list of QSOs and at most one map, in the order they were added. One function, `paneLayout()`, works out the row; the code is in `op_clock.js` from that function down.

There are four panes at most, and never more than the screen has columns for.

### The automatic start

The row starts automatic: a column per band where every band gets one (**Operate's pinned regions**, **A column per band**), else one column. A phone held upright never sees any of this.

### The plus

A plus shows where one more pane fits. It offers **Decodes** and, where none is open, **QSOs** and **Map**.

There is one plus: a dashed strip beside the last column (`#paneAdd`) or, with a QSOs or map pane open, a button in the strip of the pane next to the columns. Its menu opens under it (maintainer, 2026-12-26). The menu it replaced opened at the page's top right whichever plus was tapped.

Panes are added at the right, and a column goes before the QSOs and the map. A plus on each side would only choose an order the operator can already choose by which channels go where.

### Columns of decodes

**Decodes** asks which channels the new column holds. It lists every channel listened to, each with a tick box. **Done** moves the ticked channels to the new column from wherever they were.

Two rules keep every decode on screen:

- **A channel is in exactly one column.** A channel that no other column holds belongs to the first column, so nothing heard is ever hidden. The first column cannot be closed or emptied, and a channel first listened to after the columns were arranged shows in it.
- **A column is its channels, not its bands.** 20 m's FT8 and FT4 can sit in different columns, and a slot goes to its channel's column by mode and dial.

Each column has bars over it, a row per channel, which name its bands. The column has no title. While there are two columns or more, two buttons sit over the bars:

- **Channels** opens the same list for that column.
- **Close**, on every column but the first, gives the column's channels back to the first.

The next column added starts with the closed column's channels ticked, so closing a column to look at something else costs two taps to undo.

### The map pane

**Map** puts the Map tab's map beside the columns (`#opMapPane`). There is one map (`MapUi`, one canvas). Its markup moves into the pane while Operate shows with a map pane open, and back into its tab otherwise. Its layers, its zoom and its place are therefore the same in both.

The columns keep their width at the left, with the dock under them, and the map has the rest (`body.pmap`). The class `body.pside` marks that a map or the QSOs are open. Before the map draws or opens PSKReporter's feed, it asks `mapOnScreen()` whether it is on screen.

The map's strip holds the plus, while another column fits, and **Close map**.

### The QSOs pane

**QSOs** puts the QSOs tab's list beside the columns (`#opQsoPane`). It is for watching a band from a tablet or a computer: the decodes, the map and what has been worked on one screen (maintainer, 2026-12-26).

There is one list (`LogUi`). Its markup, `#logBody`, is the summary line, the storage line, the days, and the line that loads older ones. It moves into the pane while Operate shows with the pane open, and back into its tab otherwise. What has been read, and how far it has scrolled back, are therefore the same in both.

In the pane the log is read as it is on the tab: the first page when the list first shows, each QSO as it is logged, and every eight seconds. Older pages load as the pane's scroller nears the end, through a second observer on `#paneQsoBox`.

- **The tab's toolbar and its QRZ row stay on the tab.** **Download full ADI** and **Clear all ADI files** act on the whole log, and a watched pane is no place for Clear.
- **The pane is one of the page's columns wide**, as the decodes are. Given the room that was left, its rows stretched across the screen (maintainer, 2026-12-26).
- **With a map open too, the two sit in the order they were added**, and the map has the rest (`body.pqfirst` when the QSOs are next to the columns). Closing one and adding it again swaps them.

The pane's strip holds the plus, while another pane fits, and **Close QSOs**.

### Narrowed, panes fold; widened, they come back

A screen too narrow for the arrangement drops panes from the right. The map or the QSOs go first, whichever is at the right, and a dropped column's channels show in the first column. The arrangement itself is kept, and returns with the width, as when a phone is turned sideways and back.

### Nothing is saved

The arrangement belongs to this page until it is reloaded (maintainer, 2026-12-25). It is not the station's, because two screens at one station differ. It is not the browser's, because the bands change from one session to the next, and setting up the big screen is part of starting one.

### Tests, and what is not done

`webapp/tests/browser/test_operate_panes.js` runs the panes in a browser, and `webapp/tests/browser/test_qso_pane.js` the QSOs pane. `webapp/tests/test_band_columns.js` holds the model.

Not done: the other tabs on a wide screen, and one band on a phone held sideways (idea [v86p](../roadmap/ideas.md#v86p)).

**In the code**

| What | Where |
| --- | --- |
| The row of panes, and whether one more fits | `paneLayout()` and its `canAdd`, `op_clock.js` |
| The most panes | `PANES_MOST`, `op_clock.js` |
| How many columns the screen has room for | `paneFitNow()`, `op_clock.js` |
| Opening a menu under its button | `panePopShow()`, `op_clock.js` |
| The list of channels with tick boxes | `panePick()`, `op_clock.js` |
| Moving channels to a column | `paneSetKeys()`, `op_clock.js` |
| The column a slot goes to | `paneOfEntry()`, `op_clock.js` |
| The channels of the column closed last | `paneLastClosed`, `op_clock.js` |
| Moving the map's markup | `paneMapPlace()`, `op_clock.js` |
| Whether the map is on screen | `mapOnScreen()`, `page.js` |
| Moving the log's markup | `paneQsoPlace()`, `op_clock.js` |
| Whether the log is on screen | `logOnScreen()`, `log_ui.js` |
| The order of the QSOs and the map: each is added at the right | `paneWith()`, `op_clock.js` |

## The live polls

The page follows the station by polling the sidekick. One timer function, `tick()`, runs once a second and starts each events poll. The polls, the event batching and the decodes read from the heard ring are in `op_poll.js` ([webapp.md](webapp.md), **Build**, The script by area, Operate's files), and the boot code in `app.html` starts them.

| Poll | When |
| --- | --- |
| `/api/state` | The first poll. |
| `/api/events?since=` | Every second after it. |
| `/api/state` again, in the same poll | When a reply says `lost`: the page fell behind the sidekick's ring ([sidekick.md](sidekick.md), **Port A: the link to the main board**). `restarted`, sent with `lost`, says the main board restarted. |
| `/api/config` | Every 5 s. |

### Polls never overlap

A poll still out when the next is due is not sent again, and a poll is given up after 10 s. A stalled network therefore leaves one request a page, not one more every second. Requests that piled up on a stalled page once took the sidekick's heap nearly to nothing ([sidekick.md](sidekick.md), **Tasks and cores**; **Measured**).

The timeout is no shorter because a slow answer cut short is asked again from the same `since`, with its backlog, in the middle of the stall. The share of reads that ran slow overnight, in **Measured**, is the evidence against a shorter one.

A config read waits up to 5 s on the main board, so it gets the same timeout, as a log read does.

### Measured

Overnight on 2026-11-18:

| What | Result |
| --- | --- |
| Events reads out at once on one page, all with one `since` | 4 |
| The sidekick's heap, with the requests piled up | down to 660 bytes |
| Events reads that took over 5 s | 0.7% |
| Events reads that took over 10 s | 0.1% |

**In the code**

| What | Where |
| --- | --- |
| The one-second timer | `tick()`, `app.html` |
| The events poll and its timeout | `pollEvents()`, `LIVE_POLL_TIMEOUT_MS`, `op_poll.js` |
| The config poll and its timeout | `pollLiveStatus()`, `STATUS_POLL_TIMEOUT_MS`, `op_poll.js` |
| A log read's timeout | `logFetchJson()`, `log_ui.js` |
| Host test: polls never overlap | `webapp/tests/test_live_poll.js` |

## The radio bar

The radio bar is the bottom row of Operate. Its two lines say what the station is listening to, whether the radio and the link to the station are working, and what is on the air. While something is on the air, the bar carries the Stop button. A tap on the bar opens a drawer with the band and frequency controls, Tune, and what the radio reports. This section covers what the bar shows, the states it ranks, the drawer, and how the radio's state reaches the page.

One function, `radioBarState()`, picks the one state the bar shows. It is in `webapp/app/op_radio.js`, which holds the bar, the drawer, the radio's state and the state of the link to the station ([webapp.md](webapp.md), **Build**, The script by area, Operate's files). The bar's band and channel labels and the rule for which channel Tune tunes are in `webapp/app/op_band.js`.

### What the bar shows

The bar (`#opRadioBar`) has a main line, a sub-line and, on the right, a label. While something is on the air a Stop button takes the label's place. Every state has a glyph as well as a tint. In a problem state the label names the way to the actions: "Review ›" or "Radio ›".

Unless a state replaces it, the main line names what the station listens to. Its layout depends on how many bands and channels that is:

| Listening to | Main line |
| --- | --- |
| One band, one channel | The band, then the channel with its frequency: "15m · FT4 21.140 MHz" |
| One band, two channels | The band at full size, and the channels stacked beside it in a smaller font: "FT8 14.074" over "FT4 14.080" |
| More than one band | Each band's name over its modes in small type, "20m" over "FT8 FT4", with no frequencies. A receive-only band is dimmed and marked "· rx" |

Both stacked layouts exist because one line did not fit a phone. With two channels on one line, FT4's frequency was cut off. A line of two bands with their frequencies was cut off at 320 px (maintainer, 2026-12-17).

### The states, highest first

The bar shows one state at a time: the highest in this table that applies. The subsections that follow describe each.

| Rank | State | Tint |
| --- | --- | --- |
| 1 | **On the air** | red |
| 2 | A transmission that did not go: **Tune stopped: high SWR**, **SWR protection tripped**, **Stopped: SWR tripped twice**, **TX aborted**, **Not keyed** | red, and amber for Not keyed |
| 3 | **Main board not connected** | red |
| 4 | **No contact with the station** | red |
| 5 | **SWR sweep running** | red |
| 6 | **Not paired** | amber |
| 7 | A stop that stays after its slot | red |
| 8 | A radio problem | amber, red or grey |
| 9 | **TX power low**, on an HL2 | amber |
| 10 | **Ready** | quiet |

A firmware update has no state in this table. The page that follows an update shows its progress sheet over every tab, the bar included ([webapp_settings.md](webapp_settings.md), **Settings › Software update**).

### On the air

The main line names the one channel on the air, for example "10m · FT8 28.074 MHz". The sub-line reads "Sending" with the message and the offset, or "Tuning" during Tune. Power and SWR are not on the radio bar: they are in the slot bar (**Operate's pinned regions**, **What a bar draws**).

**The station names the channel on the air.** The TX HUD event carries the channel of the transmission's queue entry, or Tune's channel, as `md` and `fq`. These are the mode and the dial, the same pair that names a channel in a queue row ([sidekick.md](sidekick.md), **Port A: the link to the main board**). For a page that has had no TX HUD event yet, the config's `tune_channel` names Tune's channel. No page works the channel out from its queue. Where the station names no channel, the main line reads the radio's band, as it does with one band.

**Stop CQ**, **Stop TX** or **Stop Tune** takes the label's place. The button (`#rbStop`) is a separate tap target and never toggles the drawer. **The CQ row** says what each one stops.

**CAT lost while on the air keeps this state**, so that Stop stays under the operator's thumb (decided 2026-10-25). The sub-line adds "· CAT lost". The state ends when the TX HUD event says the transmission is over, or 3 s after the last TX HUD event, and the bar then shows CAT lost.

### A transmission that did not go

These states have no Stop, because nothing is on the air.

| State | Tint | Sub-line | Shown when |
| --- | --- | --- | --- |
| **Tune stopped: high SWR** | red | "SWR 9.98 over 3.0 · check the antenna" | The main board ended Tune itself on high SWR. This is not counted as a trip |
| **SWR protection tripped** | red | "Stopped, not sent · K9ABC tries next slot" | The radio's SWR protection stopped one transmission |
| **Stopped: SWR tripped twice** | red | "CQ ended · queue cleared · check the antenna" | Two transmissions in a row tripped, and the main board has stopped the station |
| **TX aborted** | red | The reason: "keyed too long" for the TX watchdog's stop | The main board stopped a transmission for another reason |
| **Not keyed** | amber | "Not counted: <reason>" | A TX HUD event carries the `nk` flag: the slot came and the radio was not keyed |

The main board's side of the SWR states is in [radio.md](radio.md), **SWR protection trips on a QMX**, and the watchdog is in [radio.md](radio.md), **The TX watchdog**.

The page counts tripped transmissions in a row as the main board does: once for each transmission, and a clean transmission resets the count.

A slot is not keyed when the clock is unset or CAT is not ready. When SWR protection holds the slot, the event's reason names SWR, and the bar reads **Stopped: SWR tripped twice**, not **Not keyed**.

### Stops that stay after their slot

Some stops must outlast the slot they happened in, or the operator never sees them.

**Stopped: SWR tripped twice** is kept until the next transmission starts. The main board stays stopped until the operator calls CQ, replies or tunes ([radio.md](radio.md), **SWR protection trips on a QMX**), so the bar keeps saying so.

**TX aborted** and **Tune stopped: high SWR** are held by the page (maintainer, 2026-11-20). The main board reports a stop only for the rest of the slot it came in. A stop made mid-slot, as the TX watchdog's and the Tune stop are, showed for a second or not at all; on the bench that day the watchdog's showed for about 4 s. The bar therefore holds such a stop until one of two things happens:

- the operator taps the bar, which also opens the drawer as any tap does;
- the next transmission or Tune starts.

A held stop ranks below Main board not connected, No contact with the station and Not paired, because those are about the present, and above a radio problem. Only a stop seen on this page is held, never one replayed from an earlier visit's cache. A single SWR trip is not held, because its QSO tries again in the next slot.

**While the page counts the station stopped, the first Call CQ or reply is asked for** (maintainer, 2026-12-25). The question is "The station stopped on high SWR, and transmitting starts it again. Check the antenna first. Transmit?". The bar's line can be missed, on a phone it is cut short, and the tap is what clears the stop. The page asks once for each stop, so several stations queued after the stop are one decision, and No sends nothing. A page that did not see the stop, such as one loaded since, does not ask. The main board refuses a start in the seconds after a stop, which covers that case whichever page taps. Tune is not asked for.

**A main board restart drops the page's account of the main board:** the held stop, the count of trips, and the USB device last reported ([sidekick.md](sidekick.md), **Port A: the link to the main board**). Each describes a main board that has stopped running, and a restarted main board that is idle sends nothing to replace them. The bar then reads what the station says, as on a page that has just loaded. A page that only fell behind on events keeps all three.

### No main board, no contact, not paired

**Main board not connected** (red: "Check the cable between the boards and the main board's power") shows when the sidekick answers and says it has no main board. The sidekick's `host_linked` value comes from the main board's HELLO and rides on every config reply, including a reply the main board did not answer ([sidekick.md](sidekick.md), **Port A: the link to the main board**). The page therefore knows from its first poll, not after a timeout. It is a separate state for two reasons: the fix is a cable, and it is what a new operator sees who powers the sidekick first. It clears with the first reply that says a main board is linked.

One sentence says it everywhere. It appears in:

- the drawer;
- a toast when Call CQ, a reply, Tune or a Settings write is tried, none of which is sent;
- the QSOs list;
- the Station, Radio & bands and Amplifier rows of the Settings menu, in amber.

Settings › Station keeps showing the values this browser last saved, marked as such.

**No contact with the station** (red) shows when nothing has answered for 30 s. Either the browser is not reaching the sidekick, or a main board that is linked has stopped answering. The drawer says what to check. A page that has never had an answer says it too, the same time after it loads. It clears with the next answer.

**Not paired** (amber: "Not paired · press the button on the sidekick") means this phone can watch but not transmit or change anything. The Settings tab carries a dot. The test is whether a token is stored, so a token the sidekick rejects shows at once.

### A radio problem

The radio's state comes from one function, `radioChipState()`. For an HL2 it reads the main board's `hl2=` value ([main_board.md](main_board.md), **Ethernet**).

| State | Tint | Meaning |
| --- | --- | --- |
| **Found · syncing** | amber | The device is there, and CAT and audio are not both up. For an HL2: until its stream is up |
| **Receive only** | amber | An HL2 is streaming and the main board does not say it can be keyed (**An HL2 on the bar**) |
| **HL2 busy** | amber | Another program has the HL2's stream |
| **Stream lost** | red | The HL2 streamed this session and stopped. This is the HL2's CAT lost |
| **Radio moved** | amber | The radio reports a frequency, mode or split other than the one the main board set |
| **CAT lost** | red | CAT was up this session and stopped |
| **Not decoding** | red | The main board's decoder could not start |
| **No radio** | grey | No device. Also an HL2 with no link or no answer, and the slot bar says which |
| **Unknown USB** | grey | A device that is not the QMX |

While Tune is on, Radio moved does not check the mode, because the QMX reports its SWR Tune carrier as CW.

### SWR sweep running

This state (red: "A carrier at each point · tap to open the sweep") shows with **Stop sweep** while the main board says a sweep runs, in the config reply's `swr_sweep`. A sweep keys the radio a point at a time and sends no TX status, so On the air does not cover it. The state exists because an operator who leaves the sweep page while a sweep runs otherwise has no way to see or stop it (maintainer, 2026-11-16).

**Stop sweep** posts the same cancel as the sweep page's Stop. A tap on the bar opens the sweep page, which rejoins the run ([radio.md](radio.md), **The SWR sweep on the main board**).

The radio bar is on Operate only. On every tab the top region turns red, as it does for a transmission (**Operate's pinned regions**). Operate's slot bar reads **SWR sweep running**, the ring row on the other tabs reads "Sweep", and a tap on that row comes to Operate. The state was bench-checked against a real sweep on 2026-11-16.

### Ready

Ready is the quiet state. Its sub-line has three forms:

- "QMX ready".
- "QMX ready · VFO on 7.084", while the station has set a QMX's dial on none of its channels in order to hear them all. The radio's display then shows a frequency nothing is worked on, so the bar explains it (maintainer, 2026-12-21).
- At an activation, the line adds "· 3 refs · 0000Z 3h12m". The time is how long remains until 0000Z, when a POTA activation's day starts over.

### An HL2 on the bar

**An HL2 reads "HL2 ready" only when the main board says it can be keyed.** The main board says so with `cat_ready`, which only firmware built to transmit on an HL2 sends for one ([hl2.md](hl2.md), **Safety**). Otherwise a streaming HL2 reads "Receive only · no transmit yet". The HL2 has no CAT, so it is never CAT lost.

**An HL2's line carries its temperature:** "HL2 ready · 34C/50C". That is the reading against the temperature over which the firmware will not transmit, from `hl2_temp_c` and `hl2_temp_max_c` in the config reply. The temperature also shows on the air and beside low power. On firmware that does not transmit, the line shows the reading alone.

**A stop by an HL2's latch has different wording.** A stop by its standing-wave latch reads **Stopped: high SWR** in place of **Stopped: SWR tripped twice**, because one trip stops the station. A stop by its forward latch reads **TX aborted**, "no forward power read", and is not counted as an SWR trip.

**An HL2 whose output is under its setting reads "TX power low · reads 2.1 W, set 5 W"**, where Ready would be. The figure is the live status's `hl2_tx_low_mw` ([hl2.md](hl2.md), **Transmit**). Because the station works, the band stays in the bar's main line and any radio problem outranks this state. While the HL2 transmits, the sub-line adds "· power low". The state goes when the main board stops sending the value.

The drawer names the radio **HL2 on Ethernet**, with its gateware.

### The drawer

The drawer (`#opDrawer`) opens from the bar's chevron, body or label, and closes from the chevron or body. Opening it asks the radio for its state (**Reading the radio's state back**). A band change is two taps (operator decision 2026-10-25).

The drawer opens below the bar, so the bar rides up to the top of the open section. It slides open and closed: its one grid row animates from 0fr to 1fr in .25 s, with no motion under the system's reduce-motion setting (operator request 2026-10-25). While closed it is `inert`, out of the tab order and out of VoiceOver.

While the drawer is open, the bar turns blue, the chevron fills and points down, and the bar has no label: the chevron is what closes it (maintainer, 2026-12-25). A **Close** label in the label's place was turned down. That place is where Stop appears while something is on the air, and a tap aimed at Close as a transmission started cut a call 4 s in. The chevron is at the bar's other end and does not move when Stop shows.

The drawer is the same for every radio. From top to bottom it holds:

1. **A problem state's note and actions:** **Put it back** when the radio moved, **Retry now** when CAT is lost, **Retune VFO** when not decoding.
2. **The channels:** the band grid, the **Listening to** chips and, with one band listened to, the frequency rows. The VFO line follows them (**Band and frequency**).
3. **The status line:** the CAT, Audio and Link checks, the decodes in the last 5 minutes, and **Station ›** ([webapp_settings.md](webapp_settings.md), **Settings › Station**).
4. **What the radio said:** in Ready, one line with the device and its firmware, and **Tune**. In a problem state, its rows.

### Tune

One button on Ready's line (`#opTune`) sends a tuning carrier, for every radio. It reads **Tune: Off** or **Tune: On**, and is offered while the radio is Ready or has moved. An HL2 has Tune only on firmware that transmits on one, which the config reply's `hl2_tx_max_mw` says ([hl2.md](hl2.md), **Transmit**, Tune).

Which channel a tap tunes follows the CQ row's rule: it is decided by the list of channels, not by the radio.

- **Every channel that transmits is on one band, and no mode has two.** A tap tunes the first of them. This is always the case on a QMX.
- **The channels that transmit span more than one band, or a mode has two.** A tap opens a pick list (`#tuneSheet`), hung from Tune's line, and Tune tunes the channel picked. The list is Call CQ's drop-down with the same rows: band, mode and frequency, with a receive-only band's channels left out (**The CQ row**).

**Tune: On** stops the carrier in either case. While Tune is on, power and SWR show large in the drawer.

### Found at plug-in

The Found state shows as soon as the radio is plugged in. The main board announces the device when the USB host first sees it, not when CDC opens about 11 s later. The announcement is a `USB_STATUS` attach, with VID and PID `0` when the device is there but not yet named. No CDC disconnect comes for a device that leaves before CDC opens, so the same task clears that attach.

### Reading the radio's state back

The page asks for the radio's state with `POST /api/radio/read`, which sends the `RADIO_READ` action. The main board sends the radio `IF;`. The parsed reply rides in the config snapshot:

| Key | Meaning |
| --- | --- |
| `radio_hz` | The frequency the radio reports |
| `radio_tx` | Whether it is transmitting or receiving |
| `radio_mode` | Its mode |
| `radio_split` | Whether split is on |
| `want_hz` | What the station means the VFO to be |

During a transmission that retuned the radio, `want_hz` is the dial it retuned to ([radio.md](radio.md), **TX timing on a QMX**).

The state is asked for on three occasions and never polled once it is known:

- The page asks when the drawer opens.
- A sync of the dial asks.
- The main board's radio push tick, `porta_p4_radio_push_tick()`, asks at most once a second while the state is unknown. A transmission's end clears the state, and the QMX's report of its return to receive does not always come (bench, 2026-12-21).

The radio is never asked during a transmission or Tune, whichever of the three asks. The radio pushes every other change (**State the radio pushes**).

The `IF;` layout parsed is the Kenwood TS-480 one, which the QMX follows. The parser is host-tested but unchecked against a real QMX ([TEST_PLAN.md](../TEST_PLAN.md), **Pending**).

### State the radio pushes

The bar follows a knob turn at once, because the radio reports its changes unprompted and the main board passes each on as an event.

1. The main board sends `AI2;` with every sync of the dial, the first at link-up. The QMX then sends `IF;` unprompted whenever its frequency, mode, TX or split changes.
2. The parser counts each `IF;` that differs from the one before, in `if_changes`.
3. The push tick sees the count move and sends one `RADIO_STATE` event with what the radio last said, at most one per 100 ms.
4. The sidekick serves the event in `/api/events` as `"d":7`, with `hz`, `tx`, `md`, `sp` and `want`, the wanted dial.
5. The page puts the values where the poll would. The next poll carries the same values.

The tick holds back during a sync and for 150 ms after, and while a transmission has the radio retuned. The radio answers each command the main board sends with its state, and those reports are not the radio's doing.

**The page compares what the radio reports only with the wanted dial sent with it.** The poll carries both, as `radio_hz` and `want_hz`. The push carries both too, its `want` coming from the same function on the main board, and the page sets them together. Two values from different moments therefore never meet. The case that requires this is a transmission that retuned the radio, during which the wanted dial is the retuned one. The radio's push when the dial came back, read against the previous poll's wanted dial, showed **Radio moved** for up to a poll (the 40 m FT4 field check, 2026-11-09).

The read at drawer open stays for firmware that does not answer `AI2;`. Such firmware replies `?;`, which the parser ignores. There is no `AI0;`: the P4 has no clean stop to send it from, and a QMX power cycle clears `AI2;`.

The parser, the event's bytes and the page's handling are host-tested. The sync gating and the radio itself are field-only ([TEST_PLAN.md](../TEST_PLAN.md), **Pending**).

### The radio's firmware version

The main board asks `VN;` once per connection, after the first sync, and the parser keeps the answer until the radio goes. It rides in the config snapshot as `radio_fw`. The drawer shows it as "FW" on Ready's line and as "Radio firmware" in a problem state's rows.

A QMX answers `VN1_04_003QMX;`, the release and the model run together (read on the bench 2026-10-24). The drawer shows that as `1.04.003 (QMX)`.

An HL2 has no `VN;`. The drawer's **Gateware** row is the version its discovery reply gave ([hl2.md](hl2.md), **Gateware**).

### The drawer's actions

**Put it back**, which reads **Retune VFO** when not decoding, syncs the radio to the station: the station's dial, Digi mode, VFO A. It posts `/api/radio/connect`. **Retry now**, when CAT is lost, is the same sync, and is refused while CAT is down.

Ready has no such button, and nothing takes the radio's frequency for a channel. A knob's position names no channel, and a frequency is chosen in the app.

**In the code**

| What | Where |
| --- | --- |
| The bar's one state | `radioBarState()`, `webapp/app/op_radio.js` |
| The bar, its Stop button, the drawer, Tune and its pick list | `#opRadioBar`, `#rbStop`, `#opDrawer`, `#opTune`, `#tuneSheet`, `webapp/app/app.html` |
| The main line for one band | `listenedLabel()`, `webapp/app/op_band.js` |
| Stacked channels, and the columns of bands | `radioBarSplit()` and its `cols`, `op_band.js` |
| The on-air channel's label | `channelBarLabel()`, `op_band.js` |
| The channel on the air, as the station names it | `txChannelOf()`, `op_band.js` |
| Ending On the air when TX HUD events stop coming | `expireStaleTxHud()`, `webapp/app/op_queue.js` |
| Counting trips in a row, and an HL2's latch | `noteTxHud()`, `SWR_LATCHED`, `op_radio.js` |
| Asking before the first transmission after a stop | `swrStopAsk()`, `op_radio.js` |
| Holding a stop after its slot | `noteHeldStop()`, `op_radio.js` |
| Dropping the page's account at a main board restart | `resetLiveState(true)`, `webapp/app/op_poll.js` |
| Main board not connected, and its one sentence | `mainBoardAway()`, `noMainText()`, `op_radio.js` |
| No contact with the station | `linkLost()`, `op_radio.js` |
| Whether a token is stored | `paired()`, `app.html` |
| The radio's state | `radioChipState()`, `op_radio.js` |
| The "VFO on" line | `vfoLine()`'s `placed`, `op_band.js` |
| An HL2's temperature | `hl2TempText()`, `op_radio.js` |
| An HL2's low power | `SettingsUi.hl2PowerLowText()`, `webapp/app/settings_ui.js` |
| Opening and closing the drawer | `setDrawerOpen()`, `op_radio.js` |
| Whether Tune is offered | `tuneOffered`, `op_band.js`, set by `renderRadioDrawer()`, `op_radio.js` |
| The channel one tap tunes | `tuneChannel()`, `op_band.js` |
| Tune's pick list and its rows | `DV_PANELS.opTune`, `op_radio.js`; `fillChannelMenu()`, `cqMenuModel()`, `op_queue.js` |
| Announcing a USB device at plug-in | `track_usb_presence()` and the descriptor callback `cdc_new_dev_cb()`, `poe_p4/main/qmx_transport.cpp` |
| Sending `IF;` | `radio_control_query_state()`, `components/radio_control/radio_control.cpp` |
| Parsing `IF;` and counting changes | `components/radio_control/cat_reply_parser.cpp` |
| Sending `AI2;` with each sync | `sync_vfo()`, `poe_p4/main/porta_host.cpp` |
| The push tick | `porta_p4_radio_push_tick()`, `porta_host.cpp` |
| The `RADIO_STATE` event | `PORTA_EVT_RADIO_STATE`, `components/porta_proto/include/porta_proto.h` |
| Whether a transmission has the radio retuned | `radio_control_tx_retuned_hz()`, `radio_control.cpp` |
| The wanted dial | `want_dial_hz()`, `porta_host.cpp` |
| Applying a pushed state on the page | `applyRadioPush()`, `op_radio.js` |
| Host test: the main line's layouts | `webapp/tests/test_channels.js` |
| Host test: the states, trip counting, an HL2's temperature, latch and low power | `webapp/tests/test_radio_bar.js` |
| Host test: what a restart drops | `webapp/tests/test_live_poll.js` |
| Host test: Receive only against ready on an HL2 | `webapp/tests/test_rx_cue.js` |
| Host test: an HL2's low power | `webapp/tests/test_hl2_power.js` |
| Browser test: an HL2's temperature, low power in two browsers, and Tune on an HL2 | `webapp/tests/browser/test_hl2_power.js` |
| Host tests: the parser, the event's bytes, the page's handling of a push | `host_test_cat_reply_parser`, `host_test_porta_proto`, `webapp/tests/test_radio_push.js` |


## Band and frequency

The station listens to a list of channels, each a mode on a dial, and the operator changes that list in the radio bar's drawer (**The radio bar**). This section covers the list, the drawer's controls that edit it, what a change ends, Tune, and how Operate labels each decode with the slot and frequency it was heard on. One function, `renderChannels()`, draws the drawer's channel controls.

The channels, the drawer's band chips, Listening to and frequency rows, and a change's confirmation are all in `webapp/app/op_band.js` ([webapp.md](webapp.md), **Build**, The script by area, Operate's files). In the table that closes this section, a name with no file is in that file.

### The channel list

The channels listened to are one list, Station's `channels` setting (maintainer, 2026-12-17). The epic behind it is [u8mc](../roadmap/several-channels.md), under **The channel list**. A list reads `FT8@14074 FT4@14080 FT8@28074`: each channel is a mode and its dial in kHz, with at most one decimal. The band of the first channel is the radio's band ([main_board.md](main_board.md), **The settings file**; [decode.md](decode.md), **Channels**).

The page reads the list from the station's config and writes it whole, in one `PUT`. Every change the page makes is worked out as the whole list to write: a channel added, removed, retuned, or replaced by another.

The station takes a list whole or refuses it whole with the reason, which the page shows in a dialog. It answers every read with the list in the station's order: the channels of the radio's band first, FT8 then FT4, then the other bands' channels in band order. The page keeps its lists in the same order.

**The page works out nothing about what the radio can carry.** It holds no receiver count and no window. Instead, the config reply carries two counts for each band the radio has, both in the form `80:2 40:2 20:0`:

- `band_room` says how many of the band's two standard channels, not already listened to, the station would take beside the list in force.
- `band_alone` says how many of the two the station would take if that band were the only one listened to. This is what a band change carries across.

The main board works out both with the same checks a write is held to, so the counts cannot drift from what a write is allowed.

**Nor does the page know how many channels of a mode a band holds.** It renders, labels and writes any number, and the station's refusals say the rest.

The channels are in the drawer and not pinned on Operate, for two reasons. A pinned row costs decode rows on a phone (**Why not, on Operate**), and channels change less often than a QSO.

### One drawer for every radio

There is one drawer for every radio, and nothing in it asks which radio it is (maintainer, 2026-12-17). **The drawer** lists what it holds.

One drawer is enough because what a tap does follows from the list and `band_room`, never from the radio. A tap on a band chip is a band change only while one band is listened to and the station has no room for the tapped band beside it. Otherwise the tap is a toggle. A QMX listens to one band, and the station never has room for a second beside it, so a QMX is simply the one-band case. An operator who owns both radios meets one code path and one wording.

A separate list drawer for an HL2, with an Add channel sheet and an "in place of?" choice, was built and dropped the same day. The chips with multi-select do the same in fewer places.

### Several channels of one mode on a band

A band takes several channels of one mode, at least 3 kHz apart, as many as the radio places and the main board decodes ([decode.md](decode.md), **Channels**).

With two channels of a mode on a band, every label that names one of them gives its frequency:

- the queue row's tag, "FT8 14.090";
- the VFO line;
- Call CQ's and Tune's rows;
- the radio bar's channel.

Two controls change shape as well. The CQ row is Call CQ's drop-down and not two **CQ FT8** buttons (**The CQ row**). The radio bar's columns count the channels, as in "FT8×2 FT4".

### The band grid

The band grid shows the bands in `active_bands` that the radio has, one button of at least 44 px per band. Up to seven bands share one row, in as many equal columns as there are bands (`grid-template-columns: repeat(N, 1fr)`). More than seven wrap to a second row without any row-splitting code, so no band is ever a swipe away.

A chip is lit while its band is listened to. A tap on a chip does one of five things, decided by whether the band is lit, how many bands are lit, and what `band_room` says for the band:

| The chip tapped | Bands lit | `band_room` for it | What the tap does |
| --- | --- | --- | --- |
| Lit | One | any | Puts the band back on its standard dials |
| Unlit | One | 0, or not named | Changes band |
| Unlit | Any | above 0 | Adds the band |
| Lit | More than one | any | Turns the band off |
| Unlit | More than one | 0 | Nothing: the chip is dimmed and disabled |

**Back to standard.** A tap on the only lit band puts its channels back on their standard dials and keeps its modes (operator decision 2026-09-28). If they are already there, nothing is sent.

**A band change.** With one band lit and no room for the tapped band, the tap is a band change. That is every other band on a QMX. It asks first only when it ends something ("Change band?"). A band that `band_room` does not name is a band change too.

The modes on at the time go with the change, each on the new band's standard dial, in one write. That happens where the station's `band_alone` says the new band takes both (a count of 2): FT8 and FT4 on 20 m become FT8 and FT4 on 40 m. Where `band_alone` says one, or says nothing for the band, FT8 alone goes. A QMX's window on 15 m and 10 m is the case of one. A single mode goes as itself. Because the station says what fits, the page knows no window, just as the chips' "hears one channel at a time" note reads `band_room` and nothing else. A refusal of the write is shown as any other.

**A band added.** A tap on an unlit band the station has room for adds the band's standard FT8 channel and asks nothing.

**A band turned off.** A tap on a lit band while more than one is lit turns off the band and its channels. It asks first only when that ends something ("Turn 20m off?"). Where the band was the radio's band, the next band listened to becomes the radio's.

**No room.** An unlit band with no room, while more than one band is lit, is dimmed and disabled. One line under the grid says why in the station's terms: "The station has no room for another band: turn a band off to add one." With several bands lit, a tap on a band that `band_room` does not name adds it, and the station answers the write.

**Nothing done in the drawer closes it** (maintainer, 2026-12-17), a band change and a typed frequency included. The chips show what the tap did, and the bar's chevron closes the drawer (**The drawer**).

### Listening to: the channel chips

Under the band grid, the Listening to row shows a chip for each channel (maintainer, 2026-11-21 and 2026-12-17). A chip shows its channel's mode and frequency, and is pressed while the channel is listened to.

A band's standard FT8 and FT4 chips are always shown. Every other channel on the band is a lit chip with its frequency, placed after its mode's standard chip and ordered by dial. A mode can have any number of them.

The chip of the channel Tune is on is ringed red in every page, because the station says which channel that is (Tune, in this section).

A tap on a lit chip turns its channel off. A band's last channel takes the band with it while another band is lit. The station's last channel stays, and the note reads "The station listens to at least one channel."

A tap on an unlit chip turns its channel on. Where the station has room for only one of the band's two standard channels (`band_room` 0) and the band has one channel, the new channel takes that one's place, and the note under the chips says so.

**With one band lit**, the drawer shows the band's chips, **FT8 14.074 MHz** and **FT4 14.080 MHz**, then the band's **+**, and one note under them. A QMX on its standard dials sees those two chips and the +. The details:

- With several channels of one mode lit and no room for another (`band_room` 0), the note names what does not fit: "FT4 doesn't fit beside these on 40m." The station refuses a tap on that chip, in its words, and nothing changes.
- A channel off its standard dial is a third chip beside its mode's standard chip. A tap on that unlit standard chip adds the standard channel beside it, or is refused by the station in its words.
- Where a tap replaces a channel, the note says why and where the dial goes: "On 15m FT8 and FT4 are 66 kHz apart, and the radio hears one at a time: FT4 replaces FT8, and the dial moves to 21.140 MHz." So FT4 works on every band of a QMX: alone, at FT4's dial.
- A band left receive only shows its note and its TX chip, unlit and reading **RX only**, which is the way back. A band is left in that state by its TX chip, tapped while another band was lit: Station's `rx_only_bands` is the station's setting, not the radio's.

**With several bands lit**, the drawer shows a line per band, in band order. A line holds the band's name, its chips without "MHz", its **+**, and its **TX** chip. With the band's two standard chips, a line fits one row at 320 px, and more channels wrap. The replace note is in the station's terms, "On 20m the station has room for one of FT8 and FT4: FT4 replaces FT8.", since the reason is the radio's. A receive-only band's line has its note under it.

The lines are rebuilt only when something they show changes, so a poll never takes a box out from under a finger or overwrites a value being typed. A tap's note stays until the bands listened to change or the radio changes. The radio is part of that rule because of a bench finding (2026-11-21): the "hears one at a time" note stayed on after a switch to a radio where both channels fit.

### A band's +

A **+** sits on every band's line and, with one band lit, after the band's chips. It opens a box under the chips with **FT8** / **FT4**, a typed frequency, **Set** and **Cancel**. One box is open at a time, and it opens empty and in FT8 each time.

The frequency must stay on the band. One on another band is refused: "14.090 MHz is on 20m, not 40m."

**Set tries the channel beside what is there** (maintainer, 2026-12-17):

- A change the station takes closes the box, and the drawer stays open.
- A change the station refuses leaves the box open, with the station's reason in its words: "Two FT8 channels on 20m are at least 3 kHz apart". The reason reaches the box through the refusal callback of the config write, `putConfigLine()`.
- After a refusal, where the band has a channel in that mode, the box offers one button to put the typed channel in its place, such as **Replace FT8 14.074**. It names the band's first channel of that mode by dial, and it asks first when the replacement ends something.

The page holds no rule on how many channels a band takes or how near they may be. The station's refusal is the only source.

Set, Enter and Done follow the rules of a typed frequency (**A typed frequency**).

### A band's TX chip

A band's TX chip is lit and reads **TX** while the band transmits, and is unlit and reads **RX only** while the band is receive only. A tap writes Station's `rx_only_bands` in one write ([autoseq.md](autoseq.md), **A receive-only band**). It is a chip because the switch it replaced wrapped to a row of its own at 320 px (maintainer, 2026-12-17).

Making a band receive only asks first only when it ends something ("Make 20m receive only?"). What it ends is the queue entries on that band and a transmission on the air there, which the page cancels before the write. Letting the band transmit asks nothing.

Receive only belongs to the band, not to a channel, because the reason is the antenna. A receive-only band's channels are left out of a call and of Tune's pick list (**The CQ row**, **The radio bar**).

### The frequency rows

With one band lit, the drawer shows one frequency row for each mode listened to. A row belongs to the band's first channel in that mode by dial; a second channel of the mode has its chip and the band's +. A row reads, left to right: the mode, **FT8** or **FT4**, then **−**, the channel's frequency in MHz, **+** and **Set**. FT4 has a row because FT4 leaves its standard dial for a contest's plan or a DXpedition, as FT8 does (maintainer, 2026-11-21).

One set of handlers serves both rows, and each row keeps a separate edit state. Each change is the list with that channel retuned. It asks first only when it ends something ("Change frequency?").

**A value on another active band always asks first** (operator decision 2026-09-28). The question is "Change band to 20m? 14.080 MHz is on 20m.", plus what the change would end. The list then becomes that one channel on the new band.

A non-standard value holds until the next band tap. One example is the calling frequency that SOTA's FT8 advice asks for ([logging.md](logging.md), **What POTA and SOTA require**). There is no Standard button: a tap on the band already selected returns it to its standard dials (**The band grid**).

**The rows are hidden with several bands lit.** There, a band's + is the way to another frequency.

### A typed frequency

A typed frequency behaves the same in a frequency row and in a band's + box. The field shows the channel's frequency except while it is being edited, so a poll never overwrites a typed value.

- A value under 1000 is MHz, and anything else is kHz. It is kept to 0.1 kHz, because the list stores tenths.
- **Set**, Enter and the keyboard's ✓ / Done apply the value, and the drawer stays open. A refusal or a declined confirmation leaves the typed value in the field.
- Escape puts the frequency back in a frequency row, and closes a + box.

**On iOS, Done sends no key event**; it only closes the keyboard. The page therefore applies an edit that the field commits with no tap just before it, so that Done acts like Set (operator request 2026-09-28). A tap anywhere, on Set, −, + or elsewhere, reaches the page first, and that tap's handler decides instead.

The page refuses, in a dialog and with the reason, a value outside every Region 2 amateur band or on a band not in `active_bands`. The band edges are a sanity check, not a licence check. They are in kHz, from ITU Radio Regulations Article 5, and the main board holds the same table. 60 m is one range that spans the US channels and the WRC-15 allocation.

| Band | 160 | 80 | 60 | 40 | 30 | 20 | 17 | 15 | 12 | 10 | 6 | 2 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| From | 1800 | 3500 | 5330 | 7000 | 10100 | 14000 | 18068 | 21000 | 24890 | 28000 | 50000 | 144000 |
| To | 2000 | 4000 | 5407 | 7300 | 10150 | 14350 | 18168 | 21450 | 24990 | 29700 | 54000 | 148000 |

**The main board refuses a list the radio's receive source cannot place.** The refusal gives the dial of the first channel that does not fit, and the source's reason. Two examples:

- "21.140 MHz: a QMX hears channels up to 39 kHz apart", for 15 m's FT4 beside its FT8.
- "28.180 MHz: no receiver is free", when an HL2's three receivers are taken ([hl2.md](hl2.md), **Receive**).

### Standard dials

A channel added starts on the band's standard dial. The page's table of standard FT8 and FT4 dials mirrors the station's (the `ft8` and `ft4` fields of `BANDS` in `webapp/app/bands.js`; `kStationFt8DefaultKhz` and `kStationFt4DefaultKhz` in `components/station/station.cpp`).

A band dropped forgets its dials, because the main board puts every band back on its standard dials when it applies a list. A frequency typed or nudged holds while its channel is listed.

**Not yet built:** keeping chosen frequencies, so that the operator can save one and return to it, is an idea on the roadmap (row [y9js](../roadmap/ideas.md#y9js)).

### What a change ends

A change ends only what is on a channel it removes, and it asks first only then (maintainer, 2026-12-17). What it ends is the queue entries on a dropped channel, matched by dial and mode, and a transmission on the air on one. Adding a channel ends nothing.

The question uses a band change's words: "This ends your CQ, ends your QSO with K9ABC and stops the transmission on the air." It is asked in the page's dialog, because a native `confirm()` often cancels silently on a phone.

On Yes, the page cancels the queue entries with `/api/queue/cancel` and then writes the list. It sends `/api/tx/cancel` only for a transmission on the air on a dropped channel, because a cancel also blocks a transmission armed for the slot. On No, everything stays as it was.

**The main board ends them too, whatever the page did** ([autoseq.md](autoseq.md), **The station's channels**).

**A channel's new frequency is a channel removed and one added**, so it ends what was on the old dial, a running CQ included (maintainer, 2026-11-13). The partner in a QSO listens on the old frequency. A CQ that carried on calling on the new frequency, with the tries it had left, surprised the operator, who calls CQ again there.

Only the software update ends everything: the CQ, every QSO and a transmission ([webapp_settings.md](webapp_settings.md), **Settings › Software update**).

**With the amplifier prime on, the station can transmit on every band it listens to.** Settings › Amplifier › **Prime RF-sensing amp on band change** has the main board send the bounded Tune pulse before a transmission on a band other than the last one it sent RF on. Where it can, the pulse goes ahead of the transmission, in the slot's quiet end ([radio.md](radio.md), **Prime an RF-sensing amplifier on a band change**). The P4 owns the timing.

### When a list does not reach the radio

The main board says when a list was saved but the radio did not follow it. This matters only for a `channels` write that moves the radio's dial: one that puts another band first, or changes the dial or the modes on the radio's band.

Such a write is refused outright while any of these holds:

- Tune is on, on a channel the new list keeps;
- an SWR sweep is running;
- Listen is on ([listen.md](listen.md));
- an amplifier prime is running.

Otherwise the list is saved and the main board syncs the VFO. When the sync misses, the reply is "channels saved, VFO not moved (TX active)" or "channels saved, VFO not moved (CAT not ready)". The list is saved in both cases: the refusal says the radio did not move, not that nothing changed. The main board moves the radio later, once the transmission is over, or when the radio reconnects after CAT was down.

A write that leaves the radio's dial where it is, such as a channel on another band, says nothing about a sync.

After any refused write the app re-reads the station, and the radio bar shows what the station holds. A refusal of a drawer action also shows in a dialog, since the operator is looking at the drawer.

### Tune

Tune is the one button on Ready's line (**The radio bar**). It posts `1 <dial_hz>` to `POST /api/radio/tune`, and the carrier goes out on that channel's dial ([radio.md](radio.md), **How it works**). Which channel that is, and when Tune offers a pick list, is under Tune in **The radio bar**.

**The station says which channel Tune is on.** It does so in the config's `tune_channel`, which reads like `FT8@14074` and is empty while Tune is off, and in the TX HUD's channel. Every page therefore rings that channel's chip and names it in the radio bar, whichever page pressed Tune.

The main board refuses Tune in four cases:

| Case | The reply |
| --- | --- |
| The dial is no channel listened to | "not a channel the station listens to" |
| The dial is on a receive-only band | that band's reason |
| Tune is on another channel | "Tune is on: stop it first" |
| A transmission is on ([radio.md](radio.md), **How it works**) | "a transmission is on" |

Two requests are not refusals. A `1` with no dial tunes the first channel on a band that may key. A request for the channel Tune is already on answers ok and does nothing.

The page shows a refusal as it shows any other, as "Tune failed: …". The operator stops Tune with the same button or with the radio bar's **Stop Tune**.

### The VFO line

Under the channels, the VFO line shows the radio's dial as the radio reports it, and how far each channel on the radio's band sits from it (maintainer, 2026-11-21). An example: "VFO **14.074 MHz** · the radio's dial; FT4 is heard 6 kHz above it". The line exists because a channel need not be at the VFO. With FT8 and FT4 both on, FT4 is decoded and sent 6 kHz above the dial on 20 m.

Sometimes the station places the dial on none of its channels ([radio.md](radio.md), **The QMX's receive output**). The line then reads "VFO **7.084 MHz** · set there to hear all your channels. You still transmit on the channel you pick." in place of the distances.

**The dial moves for FT4 alone**, to FT4's dial on every band. Keeping the dial where it was would save nothing, because what costs decodes at a change of channels is the receive run restarting, and that happens either way.

**Measured** (bench, 2026-11-21, four changes on 20 m): a change cost at most one period on a channel, the one in progress, whether the dial moved or not.

### What Settings keeps

Settings keeps only which bands appear: `active_bands`, on its Radio & bands page. The channels belong to the drawer. Settings never sends `channels`, so a Settings save cannot meet a list's refusal.

**The radio's bands bound Settings' grid and Operate's band grid**, once the main board has reported them in `radio_bands`:

- A QMX's bands are the ones it reports at link-up ([radio.md](radio.md), **The QMX's settings, read at link-up**).
- An HL2's bands are the ones its N2ADR board has a low-pass filter for, 160 m to 10 m, so 6 m and 2 m are not offered ([hl2.md](hl2.md), **Receive**).

Settings offers only the radio's bands, and `active_bands` stays the operator's subset of them. A band saved there that this radio lacks is shown, ticked, struck through and named in a note under the grid, so that it is not dropped without the operator. Unticking it drops it.

Operate's band grid offers the active bands the radio has, or every band the radio has when none of them is active. Before the main board reports the radio's bands, and with no radio, every band is offered. The grids are rebuilt when `radio_bands` changes, not on every poll.

### A decode's slot and frequency

The main board names each decode's slot and frequency, from version 2 of the Port A protocol ([sidekick.md](sidekick.md), **Port A: the link to the main board**). The page cannot work these out from when a decode arrives, because decodes arrive a second or two after their slot has ended. Labelled by what is current on arrival, a slot's header misses the slot grid, and a band change in that gap mislabels the slot.

Each decode therefore carries three fields:

| Field | What it holds |
| --- | --- |
| `si` | the index of the slot the decode was recorded in |
| `sl` | that slot's length in tenths of a second: 150 for FT8, 75 for FT4 |
| `fq` | the dial frequency at the middle of the decode's signal |

**Grouping.** The app groups decodes by slot: a new slot starts a new batch. The parity in `SLOT_STATE` is the fallback only for a host that names no slot (Port A v1). Within a slot, the app groups by frequency. A slot retuned partway through therefore reads as two batches with the same time, each under the frequency its decodes were heard on, and nothing is dropped (operator decisions 2026-09-28).

**Timing.** A slot is timed at its end, on the :00/:15/:30/:45 grid for FT8 and every 7.5 s for FT4, so a batch that has just arrived reads "0 s ago". Its header shows the slot's span, such as `2026-09-28 19:03:30–45z`, so a start time in the WSJT-X style reads true as well. The band in the header is named from the batch's frequency.

**A reply is offered by the clock, not by position in the list.** A row replies only on a slot that ended less than two slot lengths ago, which is the current and the previous slot: 30 s on FT8, 15 s on FT4. Decodes shown after the app sat idle, whether restored from its cache or caught up from the sidekick, carry their real slot time. They are not replyable however high they sit, and a tab that stayed open redraws the moment it is visible again.

A sender still calling appears again in a newer slot and can be replied to there (operator decisions 2026-09-28). The window is the page's rule alone: the main board can answer any decode its heard ring holds ([decode.md](decode.md), **The heard ring**).

**A reload adds no second copy.** The page first restores the shown slots from its cache. Its first poll then reads the station as the sidekick has it, and that replaces the restored slots ([webapp_decodes.md](webapp_decodes.md), **Decode rows and tap to reply**). Within one slot a message is listed once, matched by its text. The text is the match, not the decode's ID, because the main board numbers decodes from 1 at each boot: an ID is the decode's number in the heard ring, which is lost at a restart.

The QSO log is untouched by any of this.

### FT4 batches

FT4 is its own batch whenever an FT4 channel is in the list ([decode.md](decode.md), **FT4**). Its decodes carry FT4's slot length in `sl` and FT4's dial in `fq`, so they batch apart from FT8's by slot and by frequency, as any slot does.

Each mode has a separate open batch, keyed by slot length. The reason is that FT4's decodes arrive between FT8's, and are no sign that an FT8 slot has ended. With one shared batch, an FT4 decode split an FT8 slot in two (2026-11-16).

Every batch header names its mode, which the page takes from the slot's length: "20m FT8 · 14.074 MHz" and "20m FT4 · 14.080 MHz".

A tap on an FT4 decode queues a reply on FT4, as a tap on an FT8 decode does on FT8 ([autoseq.md](autoseq.md), **The queue**). The frequency check in **A reply goes out where the decode was heard** compares the decode with the channels in its mode, which is where it was heard and where the reply goes. How the reply reaches the air depends on the list:

- On 40 m with both modes on, where FT4's dial is below FT8's, the reply goes out by a retune ([radio.md](radio.md), **TX timing on a QMX**).
- With FT4 alone, the radio is on FT4's dial and transmits there.

A queue row names its channel while more than one channel is listened to (**The bottom region**).

### A reply goes out where the decode was heard

**Reply refuses a decode heard on a channel the station has stopped listening to** (operator request 2026-09-28). A reply goes out on the channel its decode was heard on, on any band listened to. After a change of channels, a tap on a decode from before the change therefore gets a dialog, and nothing is queued. The dialog depends on what is missing:

| What the station lacks | The dialog |
| --- | --- |
| Any channel in the decode's mode | "K1ABC was heard on FT4, and the station is not listening to FT4 now. Add an FT4 channel in the radio drawer to reply." |
| A channel of that mode on the decode's band | "K1ABC was heard on 7.074 MHz, and the station is not listening to 40m FT8 now. Add the channel in the radio drawer to reply." |
| That band's channel on the decode's frequency, because it moved | "… the station listens to 20m FT8 on 14.075 MHz now. Tune back to 14.074 MHz to reply." |

The decode's frequency comes from the main board, as `fq` (**A decode's slot and frequency**). If it is unknown, or nothing is listened to yet, the reply goes ahead.

### Tests

Host tests run the pure models, and browser tests run the drawer's wiring.

- `webapp/tests/test_channels.js` runs the pure models on the host: the list and its changes, the band chips, the labels for two channels of one mode, and the VFO line.
- `webapp/tests/browser/test_band_chips.js` tests the drawer's wiring with one band, a QMX's case.
- `webapp/tests/browser/test_several_bands.js` tests it with several bands, an HL2's case, including a second FT8 channel added and turned off. Both browser tests run two browsers on one simulated station, 320 px wide.
- `webapp/tests/test_ask_confirm.js` tests the sentence that says what a change ends.
- `webapp/tests/test_decode_batching.js` covers the batching by slot and frequency, the slot's span and the reply window, and FT4 batching beside FT8.

**In the code**

| What | Where |
| --- | --- |
| Drawing the drawer's channel controls | `renderChannels()` |
| Reading the list | `listenedChannels()` |
| Writing the list whole, after asking and cancelling what it ends | `applyChannels()`; the write is `putConfigLine()`, `webapp/app/config_ui.js` |
| A change as the whole list to write | `channelsAdd()`, `channelsRemove()`, `channelsRetune()`, `channelsReplace()` |
| The station's order, kept by the page | `normalizeChannels()` |
| `band_room` and `band_alone`, as the page reads them | `bandRoom()`, `bandAlone()` |
| Working out the two counts on the main board | `station_band_room()`, `station_band_alone()`, `station.cpp` |
| Whether a label must give its channel's frequency | `channelAmbiguous()` |
| The bands the grid offers | `dockBands()` |
| Building the grid and its columns | `buildDockBandGrid()`, into `#opBandGrid` |
| Lighting and dimming the band chips | `syncDockBandGrid()` |
| What a tap on a band chip does | `bandChipsModel()`, `bandTapPlan()`, `bandTap()` |
| The list a band change writes | `bandChangeList()` |
| The no-room line under the grid | `#opBandWhy` |
| Drawing Listening to's chips | `renderListenChips()`, into `#opListenChips` |
| A band's chips | `bandChips()` |
| The red ring on Tune's channel | `tuneChannelOn()`; `.lsnchip.tune` |
| What a tap on a chip writes | `chipTap()` |
| The note for the station's last channel | `LAST_CHANNEL_TEXT` |
| One band lit: its chips and the note | `radioBandChips()` |
| Several bands lit: a line per band | `listenLines()`; `.lsnline` |
| A band's + and its box | `plusTap()`; `.lsnplus`, `#opPlusBox` |
| The list Set writes, and the check that the frequency is on the band | `plusList()` |
| The Replace button's offer | `plusReplace()` |
| A band's TX chip and the value it writes | `rxOnlyTap()`, `rxOnlyValue()`; `.lsntx` |
| What making a band receive only ends | `rxBandOffEnds()` |
| The frequency rows and their shared handlers | `FREQ_ROWS`; `#opFreqRow`, `#opFt4FreqRow` |
| The channel a row belongs to | `radioChannel()` |
| A row's change, and the band change it can be | `freqRowList()`, `setRowFreq()` |
| Reading a typed frequency | `typedFreq()` |
| The band of a frequency, by the edge table | `bandForKhz()`; `BAND_EDGES_KHZ`, `bands.js` |
| The main board's band edges | `station_band_of_khz()`, `station.cpp` |
| What a change of channels ends | `channelChangeEnds()` |
| The confirmation dialog, and its sentence | `askConfirm()`, `endsClauses()` |
| What the software update ends, its question, and the cancels | `retuneEnds()`, `confirmRetune()`, `endQueueAndTx()` |
| Whether a `channels` write moves the radio's dial | `radio_plan_moves()`, `poe_p4/main/porta_host.cpp` |
| The reply when the list is saved and the VFO is not moved | `station_vfo_refusal()`, `station.cpp` |
| Posting Tune, and the toast for a refusal | `radioPost()`, `webapp/app/page.js` |
| The main board's Tune refusals | `porta_host_tune()`, `porta_host.cpp` |
| The channel on the air, from the TX HUD or `tune_channel` | `txChannelOf()` |
| The VFO line | `vfoLine()`; `#opVfoLine` |
| Settings' band grid | `buildBandRows()` |
| The radio's bands as a set | `radioBandSet()`, `bands.js` |
| Rebuilding both grids when `radio_bands` changes | `applyOperateLive()`, `webapp/app/op_radio.js` |
| One open batch for each mode | `pendingBatches`, `webapp/app/op_poll.js` |
| A slot header's span | `fmtSlotSpan()`, `webapp/app/op_decodes.js` |
| A batch header's mode | `slotMode()`, `webapp/app/op_cues.js` |
| The reply window | `slotReplyOpen()`, `op_decodes.js` |
| A reload replacing the cached slots | `resetLiveState()`, `op_poll.js` |
| Refusing a reply to a decode heard on another channel | `replyFrequencyMismatch()`, `op_decodes.js` |

## Decisions a reference app would make differently

The web app deliberately leaves out five things that other FT8 apps have, and borrows three. The apps surveyed, on 2026-09-14, were WSJT-X, FT8CN, iFTx and the standalone touchscreen builds.

| Not imported | Why |
| --- | --- |
| Waterfall panel | The slot bar carries a frequency strip, and the station picks the TX offset without asking (**Why no waterfall panel**). |
| Mode control (Listen / Call / Exchange) | Autoseq's priority queue already sequences: every live QSO outranks a CQ, so the operator calls CQ and replies take priority. A mode control would add an error state that does not exist. |
| A single "current QSO" panel | The queue holds up to 30 concurrent QSOs, active and inactive ([autoseq.md](autoseq.md)), and one panel would misrepresent it. The queue is a first-class region, and at its full length it simply scrolls. |
| A view per feature | Too much for a phone, and switching tabs in the middle of a QSO runs against a 15-second clock. |
| Modifier-key interactions | There are no modifiers on a phone. |

The queue's limit is `AUTOSEQ_MAX_QUEUE` (`components/autoseq/include/autoseq.h`).

### Why no waterfall panel

A frequency strip in the slot bar is imported (operator decision 2026-10-27; [webapp_decodes.md](webapp_decodes.md), **The slot bar's activity trace**). It shows where stations are and whether the station's offset sits among them, without a control.

A full waterfall, with frequency across and slots scrolling down, is not imported. Its control job in every reference app is picking the TX offset, and the main board already does that without asking ([autoseq.md](autoseq.md), **TX offset**). Random rolls an offset from 500 to 2500 Hz, once for a QSO and again at every arm of an unanswered CQ. Rolling decorrelates the station from the stale gaps that every operator taps. The function is `resolve_tx_offset()` (`poe_p4/main/tx_scheduler.cpp`).

The ACTIVITY masks that a waterfall would draw from already reach the page. Reopen this if field operation shows repeated collisions that rolling does not avoid.

### Borrowed deliberately

- **From FT8CN:** the operator must see **which slot a tap lands in**, so the countdown sits beside the tap target.
- **From iFTx:** **worked-before colouring** on CQ rows.
- **From WSJT-X:** its two information needs, "everything on the band" and "what concerns me", kept as **emphasis within one stream**, not two panes.

## Why not, on Operate

These are controls and screens that Operate could have had and does not, each with the reason.

- **An activation screen, tab or mode.** An activation is the station having references ([webapp_settings.md](webapp_settings.md), **Settings › Station**). A mode would add an error state for no gain, as the mode control in **Decisions a reference app would make differently** would.
- **Band on a one-row dock or behind a swipe.** A band chip, or a band row that swipes past six bands, hides band behind a second gesture. Band is two taps, the bar and then the drawer (**Band and frequency**). It is two because the radio drawer took the pull-up shape: an open pull-up dock leaves about two decode rows, so it is opened only to change band or frequency.
- **CQ controls in the dock, or a separate CQ settings sheet.** The CQ's status belongs with the queue it waits on (**The CQ row**). A separate sheet would split one set of settings ([webapp_settings.md](webapp_settings.md), **Settings › Station**).
- **A Connect button.** Autodetect and the P4's sync on CAT open do its job (**The radio bar**). A manual retune is in the radio drawer.
- **A Save button for Operate's controls.** In the middle of a QSO a control takes effect when touched. Batching several keys into one save was how a refused band write once dropped every later key.
- **A dialog confirming a reply.** It needs a tap to dismiss while the slot's clock runs, and it covers the decodes. The tapped row is where the operator is already looking ([webapp_decodes.md](webapp_decodes.md), **Decode rows and tap to reply**).
- **A high-SWR warning from the page.** The QMX's SWR protection and the main board act on high SWR ([radio.md](radio.md), **SWR protection trips on a QMX**). The radio bar says when either stopped a transmission or Tune (**The radio bar**). A warning from the browser's reading adds nothing to that. The slot bar shows the SWR reading while the station transmits.
