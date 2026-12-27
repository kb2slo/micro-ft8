# Web app architecture

The web app is the station's only user interface: the main board has no screen, so the operator runs the station from a browser, usually a phone's. The app is described in six files, and this one is the hub. It holds the opening for the whole app, the screens every tab shares, what a plain-HTTP address with no internet allows, and how the app is built. Four files hold the rest of the app: Operate, the decode list, Settings, and Tools with the map. The sixth describes the public site at micro-ft8.kalikstein.com, which is kept beside the app's sources but serves no app. The table **Where each section is**, at the end of this opening, names every section of the six. The station is described in [system.md](system.md), and the board that serves the app in [sidekick.md](sidekick.md).

Three ideas organise the app, in every one of the six files:

1. **The station holds the state, and the page shows it.** The queue, the log, the settings and hours of decode history are kept on the main board. A page polls for them and redraws, so every phone shows the same station.
2. **Things appear where the operator is already looking.** A change shows on the row or bar it changed, a failure is a short toast, and what is known about a callsign opens from the row that names it.
3. **Everything needed to operate works with no internet.** The sidekick serves the app over plain HTTP on the local network, where a browser offers no offline cache. What must work offline therefore ships in the sidekick's firmware image, and anything online is an addition that says so when it cannot be reached.

**Terms.** The terms every doc shares (main board, sidekick, Port A, slot, QSO, FT8 and FT4, dial, channel, autoseq, QMX, HL2) are defined in [system.md](system.md), **Terms**. The six files also rely on these:

- The **station** is the two boards and the radio together. What is "the station's" is kept on the main board ([main_board.md](main_board.md)) and is the same in every browser.
- A **decode** is one message the main board decoded from a slot, with its signal-to-noise ratio (SNR) and audio offset ([decode.md](decode.md)).
- The **heard ring** is the main board's record of every decode, hours long ([decode.md](decode.md), **The heard ring**).
- A **CQ** is a general call that any station may answer. A **grid** is a station's Maidenhead locator, such as `EM10`, from which distance and bearing are worked out.
- The **queue** is the list of QSOs in progress or waiting, the CQ among them ([autoseq.md](autoseq.md), **The queue**). **Tries** is how many times an entry's message is sent ([autoseq.md](autoseq.md), **Tries**).
- A **TX HUD** event is the main board's report of a transmission: the message, its channel, and whether it is on the air.
- The **config reply** is the station's settings and live status, as the sidekick serves them to any browser.
- **Pairing** gives a browser the station's token after a press of the sidekick's button. Reads need no token, and every write does ([system.md](system.md), **Who may key the transmitter**).
- **CAT** is the radio's command channel, **SWR** measures how well an antenna matches the transmitter, and **Tune** sends a steady carrier to read it ([radio.md](radio.md), [hl2.md](hl2.md)).
- **POTA** and **SOTA** are award programmes in which an operator activates a park or a summit, named by a **reference**; **ADIF** is the log format award sites take ([logging.md](logging.md)).
- A **spot** is an online notice that a station is on the air. **QRZ** is an online callsign directory and logbook, and **PSKReporter** collects reception reports ([system.md](system.md), **Third-party services**).
- A station is **worked** when the log holds a QSO with it, and a **dupe** when that QSO is today's on the same band ([logging.md](logging.md)).
- The **callsign card** is the sheet that opens when a callsign is tapped anywhere in the app.
- On Operate, the **slot bar** is the row at the top that shows the slot's clock, and the **radio bar** is the row at the bottom that shows the radio's state; the radio bar opens a **drawer** of radio controls ([webapp_operate.md](webapp_operate.md)).
- The **app** is what the sidekick serves, and the **site** is the public site. The **pack** is the built app as one file, which the sidekick's firmware image embeds.
- A **bench push** sends a built pack to a sidekick without flashing firmware ([sidekick.md](sidekick.md), **The bench push**).

The flow, end to end: the sidekick serves the app from its firmware image at `http://micro-ft8.local`, and the operator opens it in a browser, usually from a Home Screen icon ([webapp_settings.md](webapp_settings.md), **Home Screen**). The app is one page with five tabs. The page polls the sidekick, which answers with what the main board has sent over Port A since the last poll: decodes, the queue, transmissions and the radio's state. The page redraws from that, and reads the log and the heard ring on demand through the same relay. These reads are open. A tap that changes the station is a request that carries the pairing token: the sidekick passes it to the main board, which acts on the radio and answers, accepted or refused with a reason.

When the phone has internet, the browser itself also reaches a few services: PSKReporter, POTA and SOTA spots, band conditions, the operator's QRZ logbook, and the published firmware. None of that passes through the boards, and operating does not depend on it.

```mermaid
flowchart LR
    subgraph phone["Phone or computer"]
        page["The page<br/>five tabs, redrawn from polls"]
    end
    subgraph sk["Sidekick"]
        web["The app's files<br/>from the firmware image"]
        api["HTTP API<br/>relays to the main board"]
    end
    subgraph main["Main board"]
        station["Decodes, queue, log,<br/>settings, heard ring"]
    end
    radio["Radio<br/>QMX or HL2"]
    net["Internet services<br/>PSKReporter, POTA and SOTA spots,<br/>band conditions, QRZ, published firmware"]
    web -->|"the app"| page
    page -->|"polls and reads, open"| api
    page -->|"writes, with the pairing token"| api
    api -->|"events and answers"| page
    api <-->|"Port A"| station
    station <--> radio
    page <-.->|"only when the phone has internet"| net
```

The app's sources are in `webapp/app/`.

**Where each section is.** A citation of the form "webapp.md, **Name**" in a code comment or another doc leads here. Every `##` section of the six files is in this table, and a `###` subsection is in the file of the section above it.

| File | Covers | Sections |
| --- | --- | --- |
| This file | The tabs, how an action reports its result, the log's list, the callsign card, what a plain-HTTP address rules out, and building the app | **Screens** (The five tabs, Every action reports where the operator is looking, QSOs, The callsign card, The callsign card calls the station, The callsign card's heard section, Callsign grids and places, Operate), **A non-secure origin**, **Build** |
| [webapp_operate.md](webapp_operate.md) | Operate: the queue, the regions that stay in view, wide screens, polling, the radio, and the design decisions behind them | **The CQ row**, **Tries on a queue row**, **Operate's pinned regions**, **Operate's panes**, **The live polls**, **The radio bar**, **Band and frequency**, **Decisions a reference app would make differently**, **Why not, on Operate** |
| [webapp_decodes.md](webapp_decodes.md) | The decode list: rows, replies, what the station sent, sorting, and the cues on rows and on the slot bar | **Decode rows and tap to reply**, **What we sent**, **Decode sort and filter**, **Worked and activation cues on decodes**, **The slot bar's activity trace**, **The slot bar's receive cues**, **Activation progress** |
| [webapp_settings.md](webapp_settings.md) | Settings: the menu, its pages, where a setting is kept, the operator's QRZ logbook, reporting what the station hears, and the Home Screen icon | **Settings › Station**, **Settings that live on the station**, **Settings**, **Settings › Radio & bands: In the radio**, **Settings › Amplifier: the PTT check**, **Settings › Software update**, **Settings › Help & about**, **Fields**, **QRZ sync**, **Spotting**, **Home Screen** |
| [webapp_tools.md](webapp_tools.md) | Tools (who hears the station, band conditions, spots), the SWR sweep, and the map | **Tools** (which holds **Who hears me**), **The SWR sweep**, **The map** |
| [site.md](site.md) | The public site: its experiments, hosting and landing page | **Experiments**, **Serving the site**, **The landing page** |

## Screens

The five tabs are sections of one page, `webapp/app/app.html`, switched from one tab bar, `#tabbar`. This section describes each screen and the rules all of them follow. It covers the tabs, how an action reports its result, the QSOs list, the callsign card and Operate's layout. The rest of each screen is in the file that the opening's table, **Where each section is**, names.

### The five tabs

| Tab | What it is |
| --- | --- |
| Operate | The operating screen: decodes, the queue and the radio (**Operate**) |
| QSOs | The log (**QSOs**) |
| Map | A map of stations worked, heard and hearing the station ([webapp_tools.md](webapp_tools.md), **The map**) |
| Tools | Pages the operator consults: who hears the station, band conditions, the SWR sweep and Listen ([webapp_tools.md](webapp_tools.md), **Tools**) |
| Settings | A menu of pages ([webapp_settings.md](webapp_settings.md), **Settings**) |

There is no swipe between the tabs, and no title row above them (operator decisions, 2026-10-25). A title row would hold only the title, a pairing badge and a Settings gear, and its height goes to the decodes instead. A browser that is not paired shows that as a state of the radio bar and as a dot on the Settings tab ([webapp_operate.md](webapp_operate.md), **The radio bar**).

A shortcut may land on a tab where it saves a step toward something the operator is already reaching for (operator decision, 2026-11-11). There are three:

- The slot bar's row, tapped on any tab, goes to Operate ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**).
- The radio drawer's **Station ›** goes to Settings' Station page ([webapp_settings.md](webapp_settings.md), **Settings › Station**).
- The QSOs tab's QRZ gear goes to the same page, at the QRZ key ([webapp_settings.md](webapp_settings.md), **QRZ sync**).

A link may also open the Map tab on what it names: a grid, or who hears the station ([webapp_tools.md](webapp_tools.md), **The map**).

The five tabs fit a phone 320 px wide: each is 64 px, and the widest label, Settings, is 42 px (rendered 2026-12-07).

**In the code**

| What | Where |
| --- | --- |
| The tab bar | `#tabbar`, `webapp/app/app.html` |
| The slot bar's row to Operate | `slotRowTap()`, `webapp/app/page.js` |
| **Station ›** to Settings' Station page | `#opStationBtn`; `openStationPage()`, `webapp/app/settings_ui.js` |
| The QRZ gear | `#qrzGear`, wired in `webapp/app/qrz_ui.js` |
| The not-paired dot on the Settings tab | `#tabUnpaired`, `app.html` |
| The test that the bar fits at 320 px | `webapp/tests/browser/test_map_tab.js` |

### Every action reports where the operator is looking

Operate has no status line and no banners (operator decision, 2026-10-25). What an action changes shows where it changed: the radio bar, a row, the queue. Progress and "ok" are not reported. One function, `failMsg()`, reports a failure, as a toast that gives the reason.

**The toast.** A failure's toast shows for 6 s at the bottom of the screen, above the tab bar and above Operate's pinned bottom region. There is one toast at a time. The Undo offered after a reply is the same toast, and so is the failure of a log download or of clearing the log, because a message written on a Settings page would not be seen from QSOs. On Tools, the toast shows over the list of **Who hears me** too.

**Two things are not toasts.** A lost link to the station is the radio bar's No contact state ([webapp_operate.md](webapp_operate.md), **The radio bar**). A page that is not the app the sidekick serves says so on a sheet over every tab, with **Reload** ([webapp_settings.md](webapp_settings.md), **Settings › Software update**).

**Settings has no status line either** (operator decision, 2026-11-11). A line there would sit over Settings' menu and every page, repeating "ok".

**Settings has no Save button for the station.** Each field writes its key when it changes: on blur or Enter for text, on a pick for a menu, on a tap for a band. A refusal is a toast with the reason, and the field is reloaded to what the station holds. The sidekick's own network, the access point it raises when it has no WiFi to join, keeps its **Save**, because saving restarts that network.

**What stays a message beside its control.** The sidekick's actions each report on a line next to their button, and **Set from GPS** shows its progress under the Grid field ([webapp_settings.md](webapp_settings.md), **Settings › Station**).

**In the code**

| What | Where |
| --- | --- |
| A failure's toast, and how long it shows | `failMsg()`, `FAIL_TOAST_MS`, `webapp/app/page.js` |
| The toast itself, with its optional action | `showToast()`, `page.js`; `#opToast`, `webapp/app/app.html` |
| The sheet for a page that is not the served app | `noteServedApp()`, `page.js`; `#appSheet` |
| The sidekick actions' lines | `#netMsg`, `#apMsg`, `#tokMsg`, `#resetMsg`, `#updMsg`, `app.html` |

### QSOs

The QSOs tab is the station's log as one continuous list, newest first. One file, `webapp/app/log_ui.js`, draws it and defines `LogUi` (**Build**, The script by area). The same file holds the reads of the log that the rest of the app uses: Operate's read of today's QSOs and QRZ sync both go through it.

The list is read from the main board's QSO store by record, with the `LOG_PAGE` message ([logging.md](logging.md), **The store on the main board**). Each read crosses Port A, so it waits behind any other request to the main board ([sidekick.md](sidekick.md), **Tasks and cores**).

**Paging.** The list loads a page at a time as it scrolls. A line at its end reads "Loading older QSOs…". When that line comes within a screen of view the next page loads, and again while the line stays there, so a tall screen fills. The line goes once the oldest QSO is in. Each page is asked from the last row of the one before, with `before=<date>.<HHMM>.<id>`, so a page cut short loses nothing.

**Day headers.** A header goes in wherever a row's date differs from the row above it, for example "2026-11-25 (Today) · 18 QSOs", with a **Download ADI** link. Every day is open, and a tap on a header folds that day (maintainer, 2026-11-26: one stream, dated as it goes). A header counts the rows shown until the day has been read in full, and then says how many QSOs the day holds. That full read is made anyway, for the POTA and SOTA count in the header's **Download ADI** link.

**Rows.** Each row's second line names the QSO's band, mode and frequency as a decode batch's header does, "20m FT4 · 14.080 MHz", so FT8 and FT4 contacts read apart. A QSO imported from QRZ ([webapp_settings.md](webapp_settings.md), **QRZ sync**) shows among the station's own, with **QRZ** marked beside its time. Imported QSOs count in the summary line and on the callsign card.

**The summary line.** A line at the top sums up the whole log: "303 QSOs · Nov 11 – Nov 27, 2026 · 16 days on the air". It comes from the summary that every page of the whole log carries, so a QSO just logged moves it. "Days on the air" counts the UTC dates with a QSO. The line is hidden when the log holds no QSO.

**The storage line.** A line below the summary shows the main board's log storage, "N MB free of M MB", from the `storage_total_kb` and `storage_used_kb` lines of the config reply. It is hidden while the main board has not said, and red under 10% free.

**Back to the top.** The QSOs tab, tapped while QSOs shows, scrolls the list to the top (maintainer, 2026-11-27: the list runs long because it loads as it scrolls). The scroll is smooth unless the phone asks for less motion. Tapped from another tab, the QSOs tab only opens QSOs, where the list was left. The scroll to the top is the QSOs tab's counterpart of the Settings tab tapped on Settings ([webapp_settings.md](webapp_settings.md), **Settings**) and of the slot bar tapped on Operate ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**).

**A new QSO shows at once.** The main board logs a QSO as the station's `RR73`, `RRR` or `73` starts. A TX event that turns active with such a message therefore makes the page read the newest page of the log twice, 0.5 s and 2 s later, in case the first read races the write. Each read goes down to a QSO already shown and puts what is new on top. Opening the tab does the same. The backstop is a poll every 8 s while the list is on the screen, in its tab or in Operate's QSOs pane ([webapp_operate.md](webapp_operate.md), **Operate's panes**). A refresh asked for while one runs is run again after it, not dropped.

**A log read is given up after 10 s.** A read in flight when the sidekick restarts may never settle (44 s in Chromium, 2026-11-11), and each reader holds a busy flag while it waits. Without the limit, one such read freezes the list until a reload. The next poll reads again, and a day's rows that failed to load are not kept.

**A first page that gets no reply is asked for again**, by the poll and by each return to the tab. Under "no reply from sidekick" the line at the list's end never comes into view, so nothing else would ask. A tab opened while the sidekick was off the network otherwise says so until a reload (2026-12-26).

**In the code**

Everything here is in `webapp/app/log_ui.js` unless the row names another file.

| What | Where |
| --- | --- |
| The next page as the list scrolls | `loadMoreLog()`, from an `IntersectionObserver` on `#logMore` |
| Reading pages, each from the last row of the one before | `readLogPages()`, `logCursorOf()` |
| A day's group and header | `logGroupFor()` |
| A header's count, and the full read behind the link's text | `setDayCount()`, `refreshDayLinkText()` |
| A row's band, mode and frequency | `qsoBandText()` |
| The mark on an imported QSO | `.qtag` |
| The summary line | `#logSummary`, `renderLogSummary()`; `logSummaryText()`, `webapp/app/callinfo.js` |
| The storage line | `#logFree`, `updateLogFree()` |
| Scrolling to the top from the tab | `tabTap()`, `webapp/app/page.js` |
| Whether a transmission logs a QSO, and the two reads after it | `txLogsQso()`, `kickLogRefresh()`, `LOG_KICK_MS` |
| The poll, and asking again for a first page | `refreshLogHead()`; `LOG_REFRESH_MS`, `webapp/app/op_cues.js` |
| The 10 s limit, for every read this file makes or lends | `logFetchJson()`, `LOG_FETCH_TIMEOUT_MS`; host-tested by `webapp/tests/test_log_timeout.js` |
| Operate's read of today's QSOs | `refreshOpLog()`, `op_cues.js` |
| Tests that load the file whole on a page, then draw the list and read it back | `webapp/tests/test_log_kick.js` and the timeout's test, on `webapp/tests/log_page.js` |
| The browser test of the first page asked again | `webapp/tests/browser/test_log_first_read.js` |

### The callsign card

**Grow by destination, never by feature.** QRZ is not a screen: what is known about a callsign expands from the row the callsign is on. One shared component, the callsign card in `webapp/app/callinfo.js`, opens from a callsign on a decode row, a queue row or a QSO row, and from the map and **Who hears me**. It shows **offline-derived** facts at once: the grid, the distance and bearing by grid arithmetic, and the country from the grid. It adds **online-enriched** ones, such as POTA and SOTA spots, when the internet is reachable, and says so when it is not. QRZ itself is a link to the call's page there.

The card's parts that read the station are described here and in the next three subsections. Its PSKReporter section is in [webapp_tools.md](webapp_tools.md), **Who hears me**.

**The POTA / SOTA row** says when the call was heard calling CQ POTA or CQ SOTA: "Called CQ POTA here · 20m FT8 · 3 min ago". The line sits beside the internet spots and shows before they load, so an activator nobody has spotted shows as one, with no internet too. Every decode is offered to the function that learns these, which keeps the newest sighting of each call for the UTC day in this browser's storage, at most 500 calls. A CQ decoded while no page listened is not seen. This is the first slice of hunter mode for POTA and SOTA (Ideas [hw2z](../roadmap/ideas.md#hw2z); operator, 2026-11-09).

**The card's QSOs come from the station's whole log**, on Operate's card and the map's alike. `GET /api/log/entries?call=` answers that call's QSOs newest first, 10 at a time, with a summary of all of them. The section shows:

1. a heading with the count, "QSOs in log (4)";
2. the summary, "20m FT8 ×3 · 40m FT4 ×1 · first Nov 11, 2026, last Nov 25, 2026";
3. each QSO, "2026-11-25 21:54 · 20m FT8 · 14.074 MHz · -8/+3";
4. The next page as the list is scrolled to its end, each page asked from the last row of the one before (**The card's lists read on as they are scrolled**, below).

The section reads "reading the log…" until the station answers, "No QSOs with this callsign in the log" when there are none, and "No reply from the station" when the station has not answered in 10 s. QSOs imported from QRZ are in it too ([webapp_settings.md](webapp_settings.md), **QRZ sync**, Import from QRZ).

**On a wide screen the card is a dialog with two columns** (maintainer, 2026-12-26: "a better modal for larger screens"). The switch is a media query at 60rem wide and 32rem tall. In a window narrower or shorter than that, the card is the sheet at the foot of the screen, in one column, as on a phone. In a wider one it sits in the middle of the window. A card with a heard section is then up to 60rem across:

- On the left are the facts: Call, grid, QSOs, PSKReporter, country, POTA / SOTA, with the QRZ link under them.
- On the right is what the station heard, in a column as tall as the facts that scrolls within itself. A long list therefore never makes the card taller than the window or moves the facts.

The markup and its order are the same at every width, and only the styles differ.

**In the code**

Everything here is in `webapp/app/callinfo.js` unless the row names another file.

| What | Where |
| --- | --- |
| Opening the card, from any tab | `showCallInfo()`, `webapp/app/page.js`; `show()` |
| Learning a CQ POTA or CQ SOTA, and the 500-call limit | `learnCq()`, `CQ_HEARD_MAX` |
| The card's QSO section, asked for with `opts.qsoLog` | `fillCallQsos()`; `fetchCallQsos()`, `CALL_QSO_PAGE` |
| The summary's text, and one QSO's | `callSummaryText()`, `callQsoText()` |
| The wide dialog's styles | `STYLE`, the media query |
| The two-column card | `.ci-two`, set by `show()` from `opts.heardLog` |
| Tests of the QSO section | `webapp/tests/test_callinfo_log.js`; `webapp/tests/browser/test_log_card.js` |
| The browser test of the wide card | `webapp/tests/browser/test_card_wide.js` |

### The card's lists read on as they are scrolled

The callsign card's two lists, its QSOs and its heard decodes, load their next page when the reader scrolls to the end, with no button to press (maintainer, 2026-12-27: "instead of a 'show more' button, I would prefer an 'infinite' scroll paradigm"). One function, `moreLine()`, makes the line at a list's end that does this.

Each list sits in a box of its own about ten rows tall, with the last row cut short to say there is more. A long list therefore never pushes the card's other rows out of reach.

While there is more, the list ends in a quiet line, "Loading more…". The next page is asked for when that line scrolls into sight, one page at a time, and at the last row the line goes. The line is a button, so a tap or a keyboard reads on too. A page that does not come leaves the rows already read and puts "No reply from the station. Tap to try again" on the line.

On a wide screen the heard column is the box that scrolls, and the list fills it page by page before waiting.

**In the code**

| What | Where |
| --- | --- |
| The line at a list's end, and its `IntersectionObserver` | `moreLine()`, `webapp/app/callinfo.js` |
| The two boxes, 11.5rem tall | `#ciQsoRows`, `#ciHeardRows` |
| The browser test | `webapp/tests/browser/test_card_scroll.js` |

### Sheets close by a drag down

A sheet closes by a drag down from its header, as a phone's own sheets do (maintainer, 2026-12-27: "this drawer should be able to be closed by dragging down from the header, and there should be a visual cue for it. It should be a standard paradigm"). The cue is a grabber, a short pill at the top of the sheet. Every other way of closing stays.

A finger down on the header and moved down 6 px starts a drag, and the sheet follows it. Let go a third of the sheet's height down (160 px on a tall one), or moving down faster than half a pixel a millisecond having gone 24 px, and it closes. Short of that it goes back. The header alone starts a drag: the body keeps its taps and its scrolling, and a button in the header keeps its press. The tap that ends a drag is not taken for a tap on the header. A mouse is left alone.

One piece of code, `SheetDrag.attach()`, holds the rule and the pointer handling. What moving means is the sheet's own:

- **The callsign card as a sheet.** Its header is the grabber and the row with the callsign, both kept at the sheet's top as its body scrolls. The grabber is a button, and a tap on it closes the card. The card slides with the finger and the backdrop clears with it, then slides out or back in 0.18 s, or at once under reduced motion. The wide screen's dialog has no grabber and is not dragged.
- **The radio drawer.** Its header is the radio bar, with a grabber drawn on it while the drawer is open, on a screen a finger points at (`pointer: coarse`). The drawer is not slid: its height shrinks under the finger, so the bar comes down with it, and on letting go its own transition takes it shut or back open. Stop keeps its press. A drag on the bar of a closed drawer does nothing, since there is no drag up to open.

Two kinds of panel are not sheets and are not dragged. The panels that hang from a pill or a button (Sort, Filter, Rows, what the CQ sends, Call CQ, Tune) close by a tap outside. The dialogs in the middle of the screen (the software update, the app's reload, the ask after a high-SWR stop, the references list) are left as they are.

**In the code**

| What | Where |
| --- | --- |
| The drag rule and the pointer handling | `SheetDrag.attach()`, `webapp/app/sheet_drag.js` |
| Whether a release closes the sheet (pure) | `closes()`; `webapp/tests/test_sheet_drag.js` |
| The callsign card's grabber and drag | `injectDrag()`, `callinfo.js`; `#callInfoGrab` |
| The radio drawer's drag | `opRadioInitBar()`, `op_radio.js` |
| The browser test, with a finger | `webapp/tests/browser/test_sheet_drag.js` |

### The callsign card calls the station

A **Call** button sits at the top of the card, beside where and how long ago the station was last heard: "40m FT8 · heard 4m ago". One function, `fillCallRow()`, draws it, on every card, the map's included (maintainer, 2026-12-26). The button exists because a decode row is a tap target for only two slots ([webapp_decodes.md](webapp_decodes.md), **Tap a row to reply**), so without it a station found on the card, the map or Who hears me can be seen and not called.

**The card names one of the station's heard decodes**, as a tap on a decode row does. It sends a heard row's `s` to `POST /api/queue/reply`. That value is a decode's id, which the main board answers from its heard ring however old the decode is ([decode.md](decode.md), **The heard ring**). The card therefore adds no action between the boards, and the page never hands the station a decode of the page's making.

**Which decode.** The card takes the newest row of the heard section's first page, read again at the tap. What that row is decides what calling does:

- **A report or an `RR73` sent to the station, from an exchange that is over**, is passed over for the newest row that is not one. The main board answers a message to the station as the next step of that exchange ([autoseq.md](autoseq.md), **Where entries come from**, A touch), so an old one would be answered as if just sent. An exchange is over when the row's slot ended two slots ago or more.
- **A call to the station with a grid** is answered with a report, at any age.
- **Any other decode** starts a QSO with an opening call on the decode's channel, in the other parity, at any age the ring holds. WSJT-X calls any station from any decode in its window, and an opening call nobody answers ends after its tries.

A sender heard only in an exchange with the station that is over has no row to call from, and so no button. The station's own call has no button either.

**A refusal shows beside the button, with the reason:**

- "Not listening on 40m FT4 now", for a row heard on a channel the station's list no longer holds. The main board refuses such a call too.
- "Press the button on the sidekick to call", while the page is not paired.
- Whatever the station answers, such as "QSO in progress" or the hold after a high-SWR stop.

The button is disabled while either of the first two holds. After a high-SWR stop the card asks first, as a row tap does.

When the call is taken, the card closes and Operate's queue shows the call, with Undo.

**Not offered:** typing a call the station never heard. That needs a channel, an offset and a slot chosen by hand.

**In the code**

| What | Where |
| --- | --- |
| The Call row, and what the page gives it | `fillCallRow()`, `webapp/app/callinfo.js`; `opts.callStation`, from `showCallInfo()` |
| Which row to call from, and the two-slot limit | `heardCallPick()`, `CALL_FRESH_SLOTS`, `callinfo.js` |
| Whether a row is a call or an exchange message to the station | `heardRowToMe()`, `callinfo.js` |
| The page's reasons for refusing | `cardCallRefusal()`, `webapp/app/op_decodes.js` |
| Sending the call | `cardCall()`, `op_decodes.js` |
| The question after a high-SWR stop | `swrStopAsk()`, `webapp/app/op_radio.js` |
| The main board's refusal of a channel it does not listen to | `porta_host_queue_reply()`, `poe_p4/main/porta_host.cpp` |
| Tests: which row is picked, and the call in a browser | `webapp/tests/test_callinfo_heard.js`; `webapp/tests/browser/test_call_from_card.js` |

### The callsign card's heard section

The heard section lists what the station heard of the card's call, on Operate's card and the map's alike. One function, `fillCallHeard()`, fills it from the main board's heard ring ([decode.md](decode.md), **The heard ring**) with `GET /api/heard?call=`. Because the ring is the main board's, the section holds decodes made while no page listened, up to about 9 hours of a busy band.

From top to bottom, the section shows:

1. **A label** that counts the decodes and says where the history starts: "Heard (46) · since 14:02z". The start is the main board's restart, or its oldest decode once the ring has wrapped. It carries a date when it is not today.
2. **A line for each band and mode:** "20m FT8 ×40 · 14:02–16:41z · -7 dB now, median -12, best -3".
3. **A small trend line under each of those** (**The trend line**).
4. **The decodes, newest first**, 10 at a time. Each page is asked from the last row's `s`, the next as the list is scrolled to its end (**The card's lists read on as they are scrolled**, above).

**The trend line** plots the median SNR of each UTC hour, for the last ten hours, and breaks where an hour had nothing. It is 120 × 20 px, and its values are in its label for a screen reader. It is drawn only once two hours have decodes, since one point is no trend. It was chosen over the values as text and over one chart for the busiest band (maintainer, 2026-11-27).

**Each decode is one line** (maintainer, 2026-11-28: a row wrapped to two on a phone). The line holds the decode's age, its SNR and the message in columns: "2m 15s  -7 CQ K1ABC FN42". The age counts from the slot's end and is kept current every 5 s while the card is open.

A message too long for the line is cut with …, and the row's tooltip holds the whole decode with its UTC time and audio offset. The offset is left off the row so that a long message fits whole, and the age stands in for the clock time because it is quicker to read (maintainer, 2026-11-28). A header naming the band and mode, such as "20m FT8", goes in wherever they change from the row above, as the QSOs list heads each day.

With no decodes the section reads "No decodes from this callsign since 14:02z". It reads "No reply from the station" when the station has not answered in 10 s.

**In the code**

Everything here is in `webapp/app/callinfo.js` unless the row names another file.

| What | Where |
| --- | --- |
| The heard section, asked for with `opts.heardLog` | `fillCallHeard()`; `fetchCallHeard()`, `CALL_HEARD_PAGE` |
| The label | `heardLabelText()` |
| A band and mode's line | `heardGroupText()` |
| The trend line and its size | `heardSparkSvg()`, `HEARD_SPARK_W`, `HEARD_SPARK_H` |
| A row's columns and its age | `heardRowParts()`, `heardRowAge()` |
| A row's tooltip | `heardRowText()` |
| Tests | `webapp/tests/test_callinfo_heard.js`; `webapp/tests/browser/test_heard_card.js` |

### Callsign grids and places

The app keeps a cache of each call's grid, in each browser's storage. The cache gives the card its grid, distance and country, and gives a decode row that carries no grid its distance and place. One function, `learnGrid()`, writes it.

**A call's grid is learned from what the station heard, not only from what this browser saw.** A live decode teaches the cache. So does every heard-ring row Operate reads, in one write for each page: the two minutes filled when the page wakes, and the history scrolled to. Without that, a phone that was asleep when a station called CQ shows that station's later reports with no distance until it sends its grid again.

**No grid heard from this station yet** is what the card's grid row reads when the cache has no grid for the call. The card then learns one from its heard section, as Operate does from its rows. It takes the newest grid those rows show the call sending, which is the last word of a message whose word before it is the call. It stores that grid and fills the grid and country rows. The card therefore cannot read that line above a list that holds the station's CQ (bench, 2026-12-14). A grid already cached is left as it is.

**A grid's place is worked out once for each page load.** The badge on a row, such as "TX·US", comes from testing nine points of the grid square against every country's outline. Done for every row on every redraw, that is four fifths of a redraw's time, so the answer is kept for each grid for as long as the page lives.

**Measured** on the bench, 2026-12-18, at a phone's CPU speed, with 270 rows on two bands:

| What | Result |
| --- | --- |
| A redraw, with the place worked out for every row | 300 ms, of which 240 ms is building rows |
| Building rows, with the answer kept for each grid | 15 ms |

**In the code**

| What | Where |
| --- | --- |
| The cache's write, one call or many | `learnGrid()`, `learnGrids()`, `webapp/app/callinfo.js` |
| Learning from a live decode | `learnCallsignGrid()`, `webapp/app/op_cues.js` |
| Learning from the heard-ring rows Operate reads | `learnHistoryGrids()`, `op_cues.js` |
| The grid a call sent, among heard rows | `heardGrid()`, `gridSentBy()`, `callinfo.js` |
| A grid's place, kept for each grid | `resolveGridSync()`, `callinfo.js` |
| The test of the place cache | `webapp/tests/test_grid_place_cache.js` |

### Operate

Operate pins its status above the decodes and its controls below them, so only the decode list scrolls ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**). The slot bar is on top. At the bottom are the queue, whose last row is the CQ ([webapp_operate.md](webapp_operate.md), **The CQ row**), and the radio bar, whose drawer holds band and frequency ([webapp_operate.md](webapp_operate.md), **The radio bar**).

The rest of Operate is in two files: its regions, queue, polls and radio in [webapp_operate.md](webapp_operate.md), and its decode list in [webapp_decodes.md](webapp_decodes.md).


## A non-secure origin

The app's origin, `http://micro-ft8.local`, is not a secure context, and browsers withhold some APIs from such a page. This section lists what that costs and how the app gets the phone's location anyway. The origin is a design choice, not an oversight: the alternative is a certificate for a name that resolves on one LAN.

### What works and what does not

| API | Here |
| --- | --- |
| `localStorage`, IndexedDB, `fetch` to HTTPS | work |
| Cache API, Service Worker | **absent** |
| `navigator.geolocation` | property present, **call refused**, so feature detection gives the wrong answer |
| Web Serial, Web Bluetooth, Web Push | absent |

The first three rows were measured on 2026-09-21 in Chromium, and Safari gates these APIs on secure contexts the same way. The last row follows from the spec, not from a measurement.

**So "cache it in the browser for offline" does not exist on this origin.** Anything that must work offline is in the sidekick's firmware image, which serves it ([sidekick.md](sidekick.md), **Web root**), or it is not available offline.

### Grid from the phone's location

Because the location call is refused here, setting the grid from the phone's location needs a real secure context. That is `webapp/geo.html`, served over HTTPS on the release host. The hand-off has three steps:

1. The app does a **top-level navigation** to that page.
2. The page calls `navigator.geolocation`.
3. The page redirects back to the app with the grid.

An HTTPS iframe does not work, because secure-context checks walk the whole ancestor chain. The sidekick is not a party to the exchange.

The hand-off is reached from two places: **Set from GPS** on Settings › Station, and the map's locate button. Both confirm before overwriting an existing grid.

Leaving the app needs internet, which the phone often lacks on the sidekick's AP ([system.md](system.md), **Connectivity**). A navigation that cannot load strands the operator on Safari's spinner or error page, with nothing of the app running. So both places leave only after a 4-second `no-store` fetch reaches the host (`geo_handoff.js`). Otherwise they stay and say there is no internet.

The planned change is a service worker on the release host, which makes `geo.html` work with no network.

**Not yet built: row [rrsp](../roadmap/activator-mode.md#rrsp)**. With the service worker, that 4-second check would refuse a hand-off that works, so the row replaces the check.


## Build

The sources in `webapp/app/` are edited by hand, and what ships is their build. One script, `webapp/tools/build.py`, writes the built app to `webapp/dist/app/` and, beside it, the pack: every asset in one file, which the sidekick's image embeds. None of the output is committed. This section covers who runs the build, what it does in order, how the page's script is divided into files, and the properties of the output that the sidekick depends on.

### Who runs the build

Three things run the build:

- **The sidekick's build runs it and embeds the pack.** `sidekick/main/CMakeLists.txt` runs `python3 webapp/tools/build.py --version <the image's> --pack <file>` on every build ([sidekick.md](sidekick.md), **Web root**). The app a sidekick serves is therefore the one built with its firmware, and building the sidekick needs Node and `npm ci --prefix webapp/tools`.
- **CI's Host tests run it,** so what is tested is what ships.
- **At the bench, `python3 webapp/tools/install_app.py` runs it** and pushes the pack onto a sidekick. The sidekick serves that pack in place of its image's app until its firmware next changes ([sidekick.md](sidekick.md), **The bench push**). This is the way to try an app edit on a phone without building firmware.

CI's sidekick job is a special case, because ESP-IDF's container has no Node. The workflow first builds the pack on the runner, from the same checkout, and names it in `MICROFT8_APP_PACK`. With that variable set, `--pack` copies the named file and builds nothing. It refuses a pack that is not stamped with the version `--version` gives.

### The build's steps

In order, the build:

1. Copies the sources.
2. Stamps the build id over the one `__APP_BUILD__` in `app.html` (**The build id**).
3. Minifies every `.html` and `.js`, and compile-checks every script with `node:vm` (**Minification is conservative on purpose**).
4. Compacts the JSON data files.
5. Gzips each asset, keeping its name (**Each asset ships gzipped**), and writes the tag of each script, data file and stylesheet into every reference to it (**A browser keeps what the page asks for by its content**).
6. Fails if the app is over its size budget, counted in bytes as shipped (**The 800 KB budget**).
7. Writes `webapp/dist/app.pack`, the assets as one file (**The pack**).

### The build id

The build id is `<short sha>[-dirty] <UTC date>`, where dirty means that `webapp/app/` has uncommitted changes. For a release, CI hands the build its version as `MICROFT8_VERSION`, and the id is `<version> <UTC date>`, for example `0.1.0+0c5ccec 2026-11-14`. A changed tree never takes the version.

The sidekick's build passes the version its image reports instead, as `--version` from `PROJECT_VER` ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **An image carries its version**). The app is stamped with exactly that, so the app a sidekick serves and the sidekick say the same.

The page shows its stamp nowhere. It compares the stamp with the app the sidekick says it serves, and offers Reload when the two differ ([webapp_settings.md](webapp_settings.md), **Settings › Software update**).

### The pack

The pack is a header with the build id, then an index of names, tags, offsets and sizes, then each asset's bytes as shipped. It sits beside the built app and never in it.

- **Tags.** An entry's tag is the one that step 5 wrote into the pages for that asset, or zeros for an asset with none. The packer refuses a tag that does not match the SHA-256 of the bytes it packs.
- **Rewritten only when its bytes change,** so the sidekick's build relinks only when the app did.
- **Checked whole before use.** The sidekick's reader checks a whole pack before anything is served from it, and a host test runs that reader on a pack this builder wrote.

### The script by area

The script of `app.html` is divided among files by area. What stays in the page is a short inline script at its end, which holds three things:

- the build stamp, `APP_BUILD`;
- a call to each file's init, placed where that file's statements run as the page loads;
- boot: pairing, the hash route, the state cache, the first draw, the 1 s `tick()` and the polls' timers.

Everything else is in plain scripts, loaded by `<script src>` tags above the inline script. They are not ES modules, and there is no bundler (maintainer, 2026-11-29). The files are of five kinds. The first two kinds are loaded first, mixed together, and the other three follow in the order given here.

**Shared data and helpers** are `bands.js`, `radio_settings.js`, `fields.js`, `callinfo.js`, `app_name.js`, `helpers.js` and `geo_handoff.js`. Some of them are loaded by `swr.html` too. `helpers.js` holds the small functions that the inline script and its areas share: `esc()`, `fmtAgo()`, and the grid and great-circle maths. They are plain globals, as the contents of `bands.js` are, so every caller uses them by bare name. None of them reads the page.

**Logic without the page** is `*_core.js`, `pskr_live.js` and `updates.js`. Each defines one global, such as `QrzSync` or `FwUpdates`. These files use none of the markup or globals of `app.html`, so a node test loads a file whole.

**An area of the page** is a file named `<area>_ui.js` that defines `<Area>Ui` and holds one area's code. These files come after every file they need.

| File | Global | What it holds |
| --- | --- | --- |
| `qrz_ui.js` | `QrzUi` | the QRZ sync |
| `updates_ui.js` | `UpdatesUi` | Software update |
| `tools_ui.js` | `ToolsUi` | the Tools tab |
| `log_ui.js` | `LogUi` | the QSOs tab |
| `settings_ui.js` | `SettingsUi` | the Settings tab's pages, with an init for each of the five places their statements run |
| `config_ui.js` | `ConfigUi` | the config's read and writes; the one area with no `init()`, because nothing in it runs as the page loads |
| `map_ui.js` | `MapUi` | the Map tab; the one area the page loads later, when its tab is first opened ([webapp_tools.md](webapp_tools.md), **The map**) |

**Operate's files** are named `op_<area>.js`, and they come after the area files.

| File | What it holds |
| --- | --- |
| `op_clock.js` | the countdown, parity, band activity and slot bars |
| `op_radio.js` | the radio bar, its drawer, the radio's state and the link |
| `op_band.js` | the channel list; the radio drawer's channels (the band grid, Listening to's chips and a band's +, the frequency rows); a change's confirmation. It has an init for each of the two places its statements run |
| `op_queue.js` | the CQ row, the tries stepper, the TX HUD's state and the queue |
| `op_cues.js` | the cues on decodes and the activation line |
| `op_decodes.js` | the decode list |
| `op_poll.js` | the polls and the heard ring's decodes |

Operate's files define plain globals, as `helpers.js` does, and not a namespace. Operate's parts refer to each other in about 600 places, so a namespace would turn each reference into a call through an object, and each piece of shared state into a getter (maintainer, 2026-11-30).

The statements that run as the page loads are in each file's init function, such as `opClockInit()`, which the inline script calls at their place in its sequence. A `var` declared with a value gets that value as its file loads, before the inline script starts, so nothing that the inline script runs at load before that file's init may read it.

**The page's core** is `page.js`. It holds what the inline script and every other file share: toasts and `failMsg()`, `yn()`, the app sheet, the tabs and `showView()`, `lastCfg`, the clock sync, `radioPost()` and the write gate, and the display settings. It is plain globals, as Operate's files are, because the other files read it by name in some 240 places, and it comes last. The inline script calls its three inits, `pageInit()`, `pageInitTabs()` and `pageInitLayout()`, each at the place its statements run. `APP_BUILD` stays in `app.html`, because the build stamps the build id there, in the page that is never cached (**A browser keeps what the page asks for by its content**).

### Loading a file only defines

An area file is written so that loading it runs nothing. Its functions, state and constants sit in one function scope, and the file returns an object that holds the ones the inline script or a test uses, under the names they have inside: `QrzUi.qrzRun()`.

**Load-time work is in `init()`.** Every statement that does something as the page loads (a handler assigned, a timer started, a first call) is in the file's `init()`. The inline script calls it once, at the place in its sequence where those statements belong: after the markup, and after the globals above them. A file whose statements belong at two places far apart has an init for each. `SettingsUi.init()` is for the menu and Help, and `SettingsUi.initNetwork()`, called later, is for the network pages.

**Globals are read by name, at call time.** An area's functions use the page's globals by name, such as `lastCfg` and `showView()`, and other areas through their objects, such as `ConfigUi.putConfigLine()`. This works because a name is read when a function is called, not while the file loads.

Two things follow from this design:

1. A node test loads the file with `vm` and calls its pure functions with no page, instead of cutting them out of the text of `app.html`.
2. The file is not strict, because the inline script is not, and moving code between files must not change what it does.

**An area's state is written only by the area.** A variable that the area reassigns is handed out as a function that returns it, `QrzUi.qrzImporting()`, and an object is handed out as itself, `QrzUi.qrz`. Where code outside an area has to change that area's state, the area has a function that does the writing and the outside code calls it. `UpdatesUi.noteFirmware()`, called from `updateNetInfo()` in `settings_ui.js`, is the example.

The build needs no list of files: it takes every file in `webapp/app/`. One test, `webapp/tests/test_script_layout.js`, holds every file that holds part of the script, `map_ui.js` included, to the two rules that a move between files can break unseen:

1. Loading the file only defines.
2. Every name the file reads is declared by one of the page's scripts.

### Minification is conservative on purpose

The minifier, `webapp/tools/minify.mjs`, runs html-minifier-terser and terser, with their versions pinned in `webapp/tools/package-lock.json`. It is set to change as little as possible:

- **Top-level names are never renamed.** The pages share globals across files, such as `CallInfo` from `callinfo.js` and `MicroFT8Pairing` from the sidekick's `/pairing.js`. A readable top-level name is also what makes an error on a device traceable to the source.
- **Whitespace collapses to one space, never to none.**
- **A file that minifying would make larger ships as it is.**

### Each asset ships gzipped

Because the app took most of the size budget when it was served as built, uncompressed (**Measured**, at the end of this section), the build gzips every asset after minifying it. It uses level 9 and keeps the asset's name. The gzip header carries no timestamp and no file name, so the same sources build the same bytes. An asset that gzip would not shrink ships uncompressed.

The budget counts the bytes as shipped, and the sidekick's image and `install_app.py` carry what the build made.

The pack carries no flag that says an asset is gzipped. The sidekick tells a gzipped asset by its first two bytes, `1f 8b`, and serves it with `Content-Encoding: gzip` ([sidekick.md](sidekick.md), **Web root**). For that reason the build refuses a plain asset that starts with those two bytes. `webapp/tools/test_build.py` holds the compress step and the pack.

### A browser keeps what the page asks for by its content

Without a rule that lets a browser keep the app's files, every load of the app page fetches all of them again (**Measured**, at the end of this section), and an iPhone Home Screen app makes that load each time iOS has put it away. The build therefore gives each script, each JSON data file and `wordmark.css` a tag, and writes the tag into every reference to the file.

A tag is the first 16 hex digits of the SHA-256 of the asset's bytes as shipped. A tagged reference looks like `<script src=callinfo.js?v=30f07af432fcc2db>` or `fetch('licences.json?v=…')`.

The pack carries each tag beside its asset. The sidekick answers a request that carries the tag of the file it serves with `Cache-Control: public, max-age=31536000, immutable`, and answers anything else with `no-store` ([sidekick.md](sidekick.md), **Web root**). A second load therefore fetches the page and `/pairing.js` and nothing else of the app, and a file that changed is fetched once, under its new tag.

**The tag is the content's hash, not the build id.** Two bench pushes from one changed tree are different bytes under what can be one build id. Under a hash, a changed file always has a new address. A file that did not change keeps its address across builds, so an update fetches only what it changed.

**Assets are tagged in an order.** A tag is of the bytes as shipped, and a script's bytes hold the tags of the data it fetches: `callinfo.js` reads three of the map's files. So data and the stylesheet are tagged first, then scripts, and then the pages are written. A script that named another script would not be handled, and none does. `map_ui.js`, which the page loads later, is named by the page's inline script as `MAP_SCRIPT`, where a page's references are written, and `page.js` loads it by that name.

**A reference is the file's name alone.** The build tags a name that stands alone as an `src` or `href`, or alone as a quoted string in a script. A name built at run time, or written any other way, is left as it is and fetched on every load: slower, never wrong. A `fetch()` of one of these files must not pass `cache: 'no-store'`, which skips the browser's copy. The rule comes from a defect found in the map's fetch, which passed it.

**Three kinds of file are never tagged:**

- A page: `app.html`, `swr.html`, `listen.html` or `storage.html`. A page is what names the tags, so it must be fetched to find a new build. Its `no-store` also keeps it out of the back-forward cache.
- `icon-180.png`, which no load fetches. The phone reads it when the app is added to the Home Screen.
- `/pairing.js`, which belongs to the sidekick and not to the build.

Two tests hold this. `webapp/tools/test_build.py` holds the tags, the references and the pack's copy of them, on synthetic assets. `webapp/tests/browser/test_asset_cache.js` holds the loads: a second load fetches no script or data, the map's code and data are fetched when its tab first opens and not again, and a changed script is fetched alone.

### The 800 KB budget

The budget, in bytes as shipped, comes from the sidekick's firmware slot. The pack is part of the sidekick's image, and the image must fit a 4,032 KB slot together with the sidekick's code, which is about 1.1 MB (**Measured**, at the end of this section). That budget keeps the image under 2 MB, which leaves half the slot spare for the code to grow. The constant is `BUNDLE_MAX`. Raising it is a choice about the slot, not about the app alone.

### Previewing

`tools/serve_webapp_local.py` serves the app from a workstation, at `http://127.0.0.1:8787/app/app.html`. With no option it serves the sources at `/app/`, always as `no-store`.

| Option | What it does |
| --- | --- |
| `--dist` | Serves the last build at `/app/` instead of the sources. It sends `Content-Encoding: gzip` on a gzipped file, and `Cache-Control` by the same rule as the sidekick |
| `--dist-dir` | With `--dist`, names a copy of a build to serve |
| `--sim` | Proxies `/api/` to the simulator, `host_mock/sim_station` |
| `--scenario` | With `--sim`, the scenario the simulator plays in place of `host_mock/test_qso.json` |
| `--scale` | With `--sim`, divides the simulator's 15 s slot clock, which otherwise runs in real time |
| `--port`, `--sim-port` | Move the server and the simulator off their default ports; the simulator's is 8790. The browser check uses them to run beside a preview (`webapp/tests/browser/harness.js`; [TEST_PLAN.md](../TEST_PLAN.md), **Automated**) |

Serving the build with `--dist` is how a minifier problem shows up before a push. For the cache rule, the server hashes the file it serves, where the sidekick reads the pack's tag; the two agree because the packer holds each tag to that hash.

Without `--sim` there is no sidekick behind the server, so the pages load and render but no API call succeeds. A bench check needs the app on a sidekick: `install_app.py` for an edit to the app alone, or a sidekick flashed with the build, `cd sidekick && idf.py build flash`, which carries the app.

With `--sim`, the simulator plays its scenario and serves the same event JSON as the sidekick does. Its pairing window stays open, so the page pairs without a button press. The simulator is a scripted station, not a radio: USB, CAT and audio timing are not what it exercises.

### Measured

| What | Result | When |
| --- | --- | --- |
| The first minified build | 637 KB to 469 KB, 73% | |
| The app served as it was, without gzip | 619 KB of the budget | |
| Source to bytes as shipped, gzipped | 909,917 bytes to 185,745, of which `app.html` is 51 KB | 2026-11-13 |
| A load of the app page with nothing kept by the browser | 14 requests and about 186 KB, every time | |
| The sidekick's image | 1,288,160 bytes, 186,869 of them the pack | 2026-11-15 |

**In the code**

| What | Where |
| --- | --- |
| The build and its steps | `webapp/tools/build.py` |
| The sidekick's build running it | `sidekick/main/CMakeLists.txt` |
| The build id | `stamp()`, `build.py` |
| The stamp in the page | `__APP_BUILD__` and `APP_BUILD`, `webapp/app/app.html` |
| Minifying and the compile check | `webapp/tools/minify.mjs` |
| Giving each asset its tag | `stamp_assets()`, `build.py` |
| Writing a tag into each reference | `tag_references()`, `build.py` |
| The name of the script loaded later | `MAP_SCRIPT`, `webapp/app/app.html` |
| The size budget | `BUNDLE_MAX`, `build.py` |
| Writing the pack | `webapp/tools/app_pack.py` |
| The pack's layout | `sidekick/main/app_pack.h` |
| The sidekick's reader, and its host test | `sidekick/main/app_pack.c`; `host_test_app_pack` |
| The build's tests: compress, tags, references, pack | `webapp/tools/test_build.py` |
| The loads a browser makes | `webapp/tests/browser/test_asset_cache.js` |
| The two rules on the script's files | `webapp/tests/test_script_layout.js` |
| The bench install | `webapp/tools/install_app.py` |
| The local preview | `tools/serve_webapp_local.py` |
