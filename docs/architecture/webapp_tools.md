# Web app: Tools, the SWR sweep and the map

This file describes three parts of the web app: the Tools tab, the SWR sweep page that Tools links to, and the Map tab. It is one of six files that describe the web app. The hub, [webapp.md](webapp.md), has the opening for the whole app.

Three ideas organise this file:

1. **A tool answers a question the operator asks.** Who hears the station, what the bands are doing and how well an antenna is matched are tools. Anything that adds to a row the app already draws stays on that row.
2. **What needs the internet says so, and nothing old reads as current.** A Tools page declares how far it depends on the internet, and old data carries its age or is not shown.
3. **What the phone keeps is a convenience, never the record.** The spots and the previous sweep are kept in the browser. The log and the queue are the station's, and a sweep runs on the main board whether or not a page is watching.

**Terms.** The terms every doc shares are defined in [system.md](system.md), **Terms**, and the app's in [webapp.md](webapp.md), **Terms**. This file also relies on these:

- A **receiver** is a station that reported to PSKReporter that it heard the station's call. Here a **spot** is one such report, and the **feed** is PSKReporter's live stream of them.
- A page's **tier** says how far it depends on the internet: offline-derived, online-optional or online-required (**A page's tier**).
- **Band conditions** are verdicts on how well each group of bands carries signals, with the solar figures behind them.
- A **sweep** measures SWR across bands: the radio sends a short **carrier**, a steady unmodulated signal, at each of a series of frequencies. On a QMX the carrier's power is the radio's **Tune %** setting ([radio.md](radio.md), **The SWR sweep on the main board**).
- A **receive-only band** is one the station listens to and refuses to transmit on.
- A **layer** is one set of things drawn on the map, switched on and off by a button. The **basemap** is the land, borders and places drawn under the layers.
- The **callsign-grid cache** is the browser's record of each call's grid ([webapp.md](webapp.md), **Callsign grids and places**).
- An **area file** is one of the script files the page's code is divided among ([webapp.md](webapp.md), **Build**).
- The **terminator** is the line between day and night. The **antimeridian** is the 180° line of longitude.

The flow, end to end: the Tools tab opens on a menu of four rows. Who hears me and Band conditions are pages of the tab, and SWR sweep and Listen are links to pages of their own. For Who hears me, the browser itself subscribes to the station's call on PSKReporter's feed, stays connected for a while after each transmission, and stores the spots. Those spots fill the page's list, a mark on decode rows, a section of the callsign card and a layer of the map. Band conditions is one file fetched from the internet every hour. For a sweep, the page turns the ticked bands into frequency ranges and sends them to the station. The main board sweeps them through the radio, and the page polls the station's events and plots each reading. The map's code loads the first time its tab opens. It draws a basemap bundled with the app, and over it the layers: QSOs from the station's log, the stations heard, the queue, the PSKReporter spots, and the POTA and SOTA spots. Filters by time and by band apply to the layers of stations, and a tap on a station opens its callsign card.

## Tools

The Tools tab holds what the operator consults *instead of* looking at the radio: who hears the station, what the bands are doing, how well an antenna is matched, and Listen. This section covers what counts as a tool, the menu and what its rows say, how a page declares its need for the internet, and where the data comes from. One area file, `tools_ui.js`, draws the tab and exports `ToolsUi` ([webapp.md](webapp.md), **Build**, The script by area).

### What counts as a tool

**The test for a tool: if it expands an existing row, it is not a tool.** A worked-before flag, a DXCC name or a QRZ bio stays on its row. Tools are questions the operator asks, not vendors the app integrates.

Self-spotting to POTA or SOTA is **not in Tools**. An authenticated outward write is a different risk class from a read-only page.

### The Tools menu

Tools is **a menu of pages, as Settings is** ([webapp_settings.md](webapp_settings.md), **Settings**). It has the same rows, pages, header, slide and focus, drawn by the same code and the same styles.

The menu has four rows:

| Row | What it opens |
| --- | --- |
| **Who hears me** | A page of the tab, with **‹ Tools** to go back (**Who hears me**) |
| **Band conditions** | A page of the tab, with **‹ Tools** to go back |
| **SWR sweep** | A link to `swr.html` (**The SWR sweep**) |
| **Listen** | A link to `listen.html` ([listen.md](listen.md)) |

The first three have no heading. Listen sits under a heading, **Experimental**, with a line saying that what is there may change or go, and that Listen stops FT8.

Tapping the Tools tab while on Tools returns to the menu. Leaving the tab and coming back keeps the page that was open. A page is not a history entry.

SWR sweep is to become a page of the tab, as the first two are: **not yet built: row [ks5m](../ROADMAP.md#ks5m)**.

### What a menu row says

**A row's line says what its page holds now.** The lines come from one pure function, which a host test runs. They are drawn when Tools or the menu shows, when the feed or the band conditions say something new, and once a second while the tab is up.

| Row | Line | When |
| --- | --- | --- |
| Who hears me | "14 stations · last hour" | Receivers reported hearing the station; the count is the one in the page's summary |
| | "Listening · none in the last hour" or "Connecting…" | No station reported |
| | "Can’t reach PSKReporter" | The feed is unreachable. It replaces any count, since the count cannot grow |
| | "Set your call in Settings" | The station has no call |
| Band conditions | "SFI 148 · K 2.3 · 6m ago" | The file is in. The age counts from when the source says its figures were observed |
| | "Loading…" | Until the first reply is in |
| | "Can’t reach solar.w5mmw.net" | No reply came |
| SWR sweep | "Tune an antenna · keys the radio" | No sweep is running |
| | "Sweep running" | The station says one runs (`swr_sweep` in the config reply) |
| Listen | "Voice and CW by ear · stops FT8" | Listen does not have the radio |
| | "Listening · FT8 is stopped" | The station says Listen has the radio (`listen` in the config reply) |

**Only a running sweep and Listen turn a row amber**, Listen's while it has the radio (maintainer, 2026-12-10, for the sweep). Amber is for what wants the operator now, and FT8 is stopped until Listen lets go of the radio. Because having no internet is ordinary on a summit, an unreachable source says so in the row's quiet line and does not turn it amber.

### A page's tier

**Every page declares a tier and degrades visibly.** The line at the top of a page gives the tier, "Online", and then the state of its source. There are three tiers:

- **Offline-derived**: computed from data the app already has. It works on a summit with cellular off.
- **Online-optional**: offline-derived, and enriched when the internet is reachable. It is complete without the enrichment.
- **Online-required**: meaningless without the internet. It says so when it cannot reach its source.

**A page or a menu row never shows a stale value as a current one.** A four-hour-old K-index shown as current is worse than an empty page, because the operator makes a band decision on it. Stale data carries its age or is not shown.

### Where a tool's data comes from

**Sources** are called directly when they send CORS headers, and a Worker route is added only when they do not ([system.md](system.md), **Third-party services**). Payload size is part of the choice: a phone on cellular must not pay for a large file to show one number.

### Band conditions

Band conditions come from one file, `https://solar.w5mmw.net/solar.json`, by Matt Manjos W5MMW. The file is about 11 KB and is rewritten hourly. It is read with his leave, and he added `Access-Control-Allow-Origin: *` at our asking (2026-12-21).

The page shows what an operator picks a band on. Each of four band groups is Good, Fair or Poor by day and by night. Nine solar indices follow. Everything is shown with the one age the file gives. The page credits the source: "Band conditions by W5MMW (solar.w5mmw.net), from NOAA SWPC data."

The file is read the first time Tools is shown, for the menu's line, and then every hour. The source's file is hourly, and an hour is the interval its author was told.

**What is read is checked**, by a pure function that a host test runs, because the file's shape is his to change, and it changed once on the day this was built:

- A verdict is Good, Fair or Poor, or it is shown as none.
- A figure the file has no value for is left out.
- A unit is added only to a bare number.

**Why his file and not our own.** A per-band verdict is a model, not a number NOAA publishes, and his is built and kept by someone who runs a page on it. The file's `band_basis` field says how it is worked out: on 2026-12-21, from NOAA's GloTEC median MUF over northern mid-latitudes, 25 to 55 degrees, with daytime absorption per ITU-R P.533. Reading it is one request. A band-conditions card of our own, the one this page replaced, made six requests to NOAA.

**Its figures are all NOAA SWPC's** since 2026-12-21, which the file marks as `schema_version` 2. Until that day the verdicts were N0NBH's, relayed from hamqsl.com, whose XML arrived broken several times a month. The credit line named N0NBH then and names only W5MMW and NOAA today.

NOAA's aurora file is not read: it is 922 KB.

### POTA and SOTA spots

POTA and SOTA spots are layers of the map, not a Tools page (**The map**). They are read from `api.pota.app`, the activator spots, and from `api-db2.sota.org.uk/api/spots/{n}/all/all`. Both send CORS headers. SOTA's API terms restrict AI-authored clients without prior approval; the operator chose to build against it anyway (2026-09-21).

**In the code**

| What | Where |
| --- | --- |
| The Tools tab | `ToolsUi`, `webapp/app/tools_ui.js` |
| The menu's rows, pages, header, slide and focus, shared with Settings | `showMenuPage()` and `drawMenuRows()`, `webapp/app/page.js` |
| The menu | `#toolsRoot`, `webapp/app/app.html` |
| Opening a page of the tab, and going back | `showToolsPage()`, `tools_ui.js` |
| A row's line and its tone | `toolsMenuModel()`, `tools_ui.js`; host-tested by `webapp/tests/test_tools_menu.js` |
| Checking what the band conditions file says | `condxModel()`, `tools_ui.js`; host-tested by `test_tools_menu.js` |
| The POTA and SOTA spot layers | `webapp/app/map_ui.js` |
| The wiring, in a browser: the menu and its lines, each page and back, band conditions from a canned copy of the source's file, Who hears me's summary and list, and the tab's return to the menu | `webapp/tests/browser/test_tools.js` |

### Who hears me

Who hears me shows the stations that reported hearing the station's call, from PSKReporter's live MQTT feed. It is online-required. One listener, `pskr_live.js`, holds the connection for the whole page, and this section covers what it subscribes to, when it listens, what it stores, and the three places its spots are shown.

**The map is the main view** (operator, 2026-10-08): a PSKReporter layer on the Map tab (**The map**). Tools has a page (**Tools**) with a status, the summary, **Show on map** and the list. **Show on map** is the link `#map?layer=psk`, which opens the Map tab with the layer on.

#### Three files

- `pskr_core.js` holds the logic: packets, spots and gaps. It is host-tested.
- `pskr_live.js` is the page's one listener, for Tools and for the map's layer: the socket, the reconnects and the stored copy. It is tested with a fake socket and a fake clock.
- The code that uses the listener names the call, says when it wants to listen, and draws. In `app.html` that is `tools_ui.js`.

#### The subscription

**The browser subscribes to our call only**, never the whole feed (operator, 2026-10-07). The socket is `wss://mqtt.pskreporter.info:1886` and the topic is `pskr/filter/v2/+/+/<CALL>/#`. WebSockets are not subject to CORS, so no Worker route is involved.

- The feed writes a `/` in a call as `.`, so `F5OYA/P` is `F5OYA.P` (seen 2026-10-08).
- A spot that reports a call other than the station's is dropped even when the topic matched.

#### The MQTT client

The client is hand-written, MQTT 3.1.1. It connects, subscribes at QoS 0, receives, and pings.

It connects as `micro-FT8-<call>-<random>`. That is the client ID the feed's terms ask for: the program's name, then a callsign ([system.md](system.md), **Third-party services**).

| Timing | Value |
| --- | --- |
| Ping | every 30 s |
| Keepalive sent to the broker | 60 s; the broker drops a client that is silent for about 90 s |
| A socket that has heard nothing is treated as gone | after 75 s |
| A dropped connection is tried again | after 15 s, doubling to 5 minutes |
| A refused connection is tried again | after 5 minutes |

The 75 s rule is how a phone that locked notices, on waking, that its socket is gone.

#### When it listens

The listener is connected in three cases:

- For 15 minutes after any transmission the page saw, whichever tab shows. The page sees a transmission as a TX HUD event that says the station is on the air.
- While Tools is on screen, its menu or a page.
- While the map is on screen with its PSKReporter layer on.

**The feed keeps no history.** It publishes at QoS 0, so even a persistent session holds nothing for a client that is away (measured 2026-10-07). A spot that arrives while no page is listening is lost. That is why the listener stays connected after a transmission, and the 15 minutes come from how late a spot can arrive (**Measured: how late spots arrive**).

#### The stored copy

The spots are kept in one copy in `localStorage`, under the key `microft8_pskr_v1`. It holds one call's newest 5,000 spots for 24 hours, plus the ranges of time in which the page was listening and in which the station was transmitting.

- A page loads it on start, saves it every couple of seconds while listening, and saves it on leaving.
- Two browser tabs open at once each take the other's new spots when it saves, through the `storage` event.
- A different call in Settings starts fresh.

The copy is a per-phone convenience, never the record.

#### Times when nothing listened

**Gaps are shown, not hidden.** A spot of the station could have arrived at any time from a transmission to the end of the listening time after it. Where no page was subscribed for a minute or more of that time, an italic **Not listening 14:10–14:25z** row sits in the list. A quiet stretch therefore never reads as nobody hearing us.

#### The summary

The summary is at the top of the page, and its count is the menu row's line. It covers the last hour: how many distinct receivers reported the station, the bands they heard it on, and the farthest of them with its distance. The farthest call is tappable.

#### The list

The list is the rest of the page, under the summary. Its band and sort chips stay at the top as it scrolls. Its rows are built only while the page shows.

- **One row per receiver and band.** The row shows the receiver's newest report, as SNR and age, and how many reports it sent, as "×3". One row per report would let a single far station fill the top of a distance sort.
- **The row names the modes** the receiver heard the station in, beside the band and newest first: "20m FT4+FT8". The modes come from each report's mode field, `md`, so an FT4 transmission's spots read apart from FT8's. The row's SNR and age belong to the newest report, whose mode is the first named.
- **Filter by band**: chips for the bands in the stored spots, and **All**.
- **Sort** by **Time** (newest first), **Distance** (farthest first) or **dB** (loudest first). A row with no grid or no SNR sorts last. The field sorted by is shown in bold.
- **Not listening** rows show only in the Time sort, since they are about time.
- The list shows up to 200 rows. The band and sort chosen are kept on the phone, under `microft8_pskr_list_v1`.

Tapping a receiver, in the list or on the map, opens its callsign card. Before the card opens, the receiver's grid from the spot is added to the shared callsign-grid cache.

#### The mark on a decode row

**A decode row says when its sender last heard us, and how well**: "Heard you (-11 dB) 3m ago". The SNR is the one that sender reported, and the age is in whole minutes. The mark sits beside the worked mark.

The mark shows when a spot of the station by that sender, on the decode's band, is at most 30 minutes old (`HEARD_MARK_MS`; maintainer, 2026-11-28, and the SNR 2026-11-29). The same sender on another band, or longer ago, says little about whether it hears the station at present.

- **It is only ever a yes.** With no spot there is no mark, never "cannot hear you", because the feed keeps no history (**When it listens**).
- The brackets keep the SNR apart from the row's dB at its right, which is how the station hears the sender. A report with no SNR reads "Heard you 3m ago".
- The minutes count on with the slot ages, and a new spot redraws the list.
- A `/` in the call is matched to the feed's `.`.
- Beside **New on band**, the mark takes the row's marks to a second line, as a long message's badges do. The second line is kept in preference to cutting the words to fit (maintainer, 2026-11-29).

The **Heard you** switch in the decode list's **Rows** menu turns the mark off. The switch is `heard_marks`, a setting kept on the station, and it is on by default. The callsign card keeps its section either way.

#### On the callsign card

**Every callsign card shows what PSKReporter has of that station hearing us**, in a **PSKReporter: heard you** section: a line per band with its newest SNR, its age and its report count. The section appears only when there are such reports, and on any card: a decode's, a QSO's, a map pin's. A station with no cached grid gets its locator from its report.

#### Measured: how late spots arrive

How late spots arrive, and how many a transmission draws (2026-10-07, 20 m FT8, 642 transmissions):

| What | Result |
| --- | --- |
| The latest a transmission's spot reached the feed | 561 s after it |
| The median delay | 92 s |
| Spots drawn by one transmission, median | 1 |
| The same, 75th percentile | 3 |
| The same, 90th percentile | 5 |
| The same, 99th percentile | 15 |
| The same, most | 77 |

#### Not built yet

A gap in the list stays a gap, because the feed keeps no history (**When it listens**). Filling the gaps is **not yet built: row [I37](../ROADMAP.md#I37)**.

**In the code**

| What | Where |
| --- | --- |
| Packets, spots and gaps | `webapp/app/pskr_core.js`; host-tested by `webapp/tests/test_pskr_core.js` |
| The listener: the socket, the reconnects and the stored copy | `webapp/app/pskr_live.js`; tested by `webapp/tests/test_pskr_live.js` |
| The client ID | `clientIdFor()`, `pskr_core.js` |
| Whether the map's layer wants the listener | `MapUi.pskWanted()`, `map_ui.js` |
| Adding a receiver's grid to the callsign-grid cache | `learnGrid()`, `webapp/app/callinfo.js` |
| The spot behind a decode row's mark | `PskrCore.heardOn()`, `pskr_core.js` |
| The mark's words | `heardMarkText()`, `webapp/app/op_decodes.js` |
| The mark's minutes counting on | `refreshVisibleAgo()`, `app.html` |
| The mark, host-tested and in a browser | `test_pskr_core.js`; `webapp/tests/browser/test_heard_marks.js` |
| The callsign card's section | `opts.heardUs` in `callinfo.js`, filled from `PskrCore.heardBy()` |

## The SWR sweep

The SWR sweep is for tuning an antenna in the field. The operator ticks bands, the main board sweeps them through the radio with one short carrier per point, and the page plots the SWR that comes back. The page is `swr.html`, reached from Tools, and its logic is in `swr_core.js`, which exports `SwrCore`. The radio is a QMX or an HL2.

This section covers the page. The sweep itself is in [radio.md](radio.md), **The SWR sweep on the main board**. The CAT sequence, and what the radio refuses, are in [radio.md](radio.md), **QMX SWR Tune over CAT**. The wire is in [sidekick.md](sidekick.md), **Port A: the link to the main board**; the sweep's messages are the ones the protocol header lists under v4 (`components/porta_proto/include/porta_proto.h`).

### Planning a sweep

**The plan is the page's.** The band edges come from `bands.js`, which `app.html` shares. The page's logic turns the ticked bands into `(lo, hi, step)` ranges of about 10 to 20 points a band, from a step table kept there. **Fine** halves every step. The ranges go to the station in `POST /api/swr/start`.

Three numbers belong to the main board: 800 ms a point, at most 200 points, and at most 12 ranges. A host test reads them from the firmware's header, so the page's estimate and its refusal cannot drift from the firmware.

2 m is left out, because its edges do not fit the wire's 16-bit kHz.

### Which bands are offered

**Bands default to `active_bands`.** The ticked boxes open as Settings has them. Only bands a QMX could have are offered. An HL2 skips 6 m, which its filter board has no low-pass filter for, and the plot labels that band **not swept**.

**A band the station holds as receive only is greyed, reads RX only and cannot be ticked** (maintainer, 2026-12-18). This holds on either radio, and the list of such bands is the station's `rx_only_bands`. The station refuses a whole sweep that reaches into one ([radio.md](radio.md), **The SWR sweep on the main board**). If the page offered the band, that refusal would be the first the operator heard of it.

### Tune power

On a QMX the sweep's carrier is the radio's Tune carrier, and its power is the radio's Tune %. The page shows Tune % in a field between the bands and **Run SWR sweep**, once the radio has reported it. The field also sets it, through the code that Settings › Radio & bands uses.

- Below 25% (`TUNE_PCT_FOR_SWEEP`) the note warns that the reading is biased high and noisy, and **Set it to 25%** sets it in one tap.
- A refused value stays in the field, marked, so that **Run SWR sweep** refuses it and does not sweep at the old value ([webapp_settings.md](webapp_settings.md), **Fields**).
- Each run's plot is labelled with the Tune % it ran at.

**An HL2 has no Tune %.** The row shows the carrier's power: 0.5 W, or the station's Transmit power where that is less (`hl2_power_mw`). There is nothing to set, and no **Set it** button.

- Under 0.5 W the note is amber and says where to raise the power.
- The run is labelled with the power, for example "0.1 W", and its result says that a good match reads too high.
- The station refuses a sweep at the bench level ([hl2.md](hl2.md), **Transmit**, The SWR sweep).

### A sweep outlives the page

Because the sweep runs in the main board, closing the page does not stop it. The page saves the run in progress as it goes, under `microft8_swr_run_v1`. When the page is opened again it rejoins the run where it left off and catches up from the station's events. A run that ended while the page was closed is read back, or is ended on the page.

A sweep started on another device reads "A sweep started on another device is running. Stop ends it.", with **Stop** and no plot.

In the app, Operate's radio bar says that a sweep runs, with **Stop sweep**, and the slot bar says it on every tab ([webapp_operate.md](webapp_operate.md), **The radio bar**; maintainer, 2026-11-16).

### The estimate and the countdown

Before a run the page shows an estimate, for example "About 1:14 (93 points)". While the run goes, the page counts the points still to do at the rate measured so far. Until two points have arrived it uses the estimate. A band the radio reports it lacks leaves the count.

### The plot

There is **one plot**, drawn as SVG from a model the page's logic builds.

- **Frequency** runs across the swept bands only. Each band is as wide as its span, with a floor so that a 50 kHz band is not a sliver. A vertical line marks every band boundary.
- **SWR** runs from 1 to 6, with a dashed line at 2.
- **No point is drawn where there is no measurement, and the line breaks there.**
- A reading above 6 sits on the top edge as a red triangle.
- A band the radio does not have is labelled **not swept**, so a missing band never reads as a pass.
- Each band's minimum is named. A table under the plot gives each band's lowest SWR, the frequency of it, and the share of points at or below 2.

**The previous run** is kept in `localStorage` under `microft8_swr_prev_v1`, readings only, and is drawn faintly behind the next. That serves the usual loop: run, adjust the wire, run again. It is a per-phone convenience, never the record.

**Landscape is recommended, not required.** A page cannot force an orientation, since iOS Safari has no `screen.orientation.lock()`. In portrait a line says "Rotate your phone for a wider plot", and the plot draws at the width it has. Rotating lays out again the readings already held. It never restarts a sweep, which a test checks.

### Starting and stopping

**Starting asks first** when it would end something. The station refuses a sweep over a queued CQ or QSO, a transmission, or Tune. The page then asks in the words of a band change: "A sweep ends your QSO with K9ABC, your CQ. Receive is also interrupted while it runs. Continue?" On a yes it ends them through the existing endpoints, `/api/tx/cancel`, `/api/queue/cancel` and `/api/radio/tune`, and starts again.

**Stop** is `/api/tx/cancel`.

### Events are polled

The page learns each point by polling the station's events, every 400 ms while a sweep runs. A phone that sleeps through a sweep therefore misses points. They are shown as missing, never as zero.

### Running against a simulator

`python3 tools/serve_webapp_local.py --sim` serves the page with `sim_station` behind it. The simulator runs the real sweep against a fake QMX that reads like a 40 m end-fed half-wave antenna. That radio has the bands from 40 to 10 m, and refuses 160, 80, 60 and 6 m.

**In the code**

| What | Where |
| --- | --- |
| The page, and its logic | `webapp/app/swr.html`; `SwrCore`, `webapp/app/swr_core.js` |
| The band edges | `webapp/app/bands.js` |
| The main board's three numbers, and the test that reads them | `components/swr_sweep/include/swr_sweep.h`; `webapp/tests/test_swr_core.js` |
| The bands ticked when the page opens | `defaultBands()`, `swr_core.js` |
| The band boxes, receive-only bands greyed | `SwrCore.bandBoxes()`; in a browser, `webapp/tests/browser/test_swr_bands.js` |
| The Tune power note | `renderTuneNote()`, `swr.html`; `SwrCore.tuneNote()` |
| Setting Tune % | `setTunePct()`, `swr.html`; `webapp/app/radio_settings.js`, which holds `TUNE_PCT_FOR_SWEEP` |
| An HL2's carrier note | `SwrCore.hl2PowerNote()`; `carrierNote()`, `swr.html` |
| What a run's result says after a carrier the note warned about | `SwrCore.ranWarning()` |
| The run in progress, as saved | `SwrCore.resumable()` |
| The plot's model | `SwrCore.plotModel()` |
| The simulator | `host_mock/sim_station.cpp`, started by `tools/serve_webapp_local.py` |

## The map

The **Map** tab is a map of where stations are: the ones in the log, the ones heard, the ones in the queue, the ones that hear the station, and the parks and summits on the air. It is drawn by one area file, `map_ui.js`, which exports `MapUi`; the tab's markup is `#view-map` in `app.html`. This section covers why the map is a tab, how its code loads, what opens it, each layer, the filters, taps, and the basemap and projection under them.

The map fills the tab under the slot bar, across the screen's whole width, whatever that is (maintainer, 2026-12-25). Every other tab keeps the page's 26 rem column on a wide screen. Its layers (QSOs, Decodes, Queue, POTA and SOTA spots, PSKReporter) are independent of each other and sit over a bundled basemap.

**Only QSOs is on when the map first opens.** Every other layer starts off, and a layer that starts off fetches nothing until it is tapped on (operator decision 2026-10-08).

On a wide screen the same map can also sit beside Operate's decodes ([webapp_operate.md](webapp_operate.md), **Operate's panes**).

### Why the map is a tab

**The app is one page, and nothing used while operating is a page of its own** (maintainer, 2026-12-07). As a separate page reached from Tools, `map.html`, the map was two taps down, and coming back from it loaded the app again, with its decodes and queue read afresh.

As a tab it is one tap away, and Operate is as it was left. The page never unloads, so its polls, its decodes and its queue go on behind the map, and the slot bar stays above it.

SWR sweep is the last page this rule moves into the app: **not yet built: row [ks5m](../ROADMAP.md#ks5m)**.

### Loading the map's code

The code loads when the tab is first opened. `map_ui.js` is an area file that no `<script>` tag names ([webapp.md](webapp.md), **Build**, The script by area). The first time the tab shows, the page adds the file's tag. When the file has loaded, the page calls its init once, which sets the handlers, starts the minute's timer and fetches the basemap's six files. It then tells the map each time the tab shows.

The tab's markup and styles are in `app.html`. A session that never opens the map therefore fetches neither the file, 11 KB as shipped, nor the basemap, and the app's first load is no heavier for having a map.

If the file cannot be fetched, the map's note says so, and tapping the tab again tries again.

### What opens it

The tab opens the map, and so do three links. Each link is a hash that the page's route reads and then removes, so that the same link tapped again opens the map again.

| Link | Where it is | What it does |
| --- | --- | --- |
| `#map?grid=EM10` | Every grid link, such as a decode row's place | Frames that grid square at about 55% of the view, a 4-character and a 6-character square alike |
| `#map?layer=psk` | **Show on map** in Tools | Turns the PSKReporter layer on |
| `#map` with `?lat=&lon=` | The locate button's return from `geo.html` ([webapp.md](webapp.md), **A non-secure origin**) | Centres the map on the phone |

After the locate button's return, Settings asks whether the station's grid should follow the phone, as it does for **Set from GPS**.

Opening the map closes the callsign card first, since a link on the card may be what opened the map.

Closing the card does nothing when there is no card. The return from `geo.html` is a page load, and at a page load the route runs while the page is still parsing, before `callinfo.js` has put the card in. A throw at that point stopped the rest of the page's script, and the map never came up (bench, 2026-12-12).

### When it draws

**The map draws only while it is on screen**: while its tab shows, or while Operate shows with its map pane open. It is redrawn each time it shows, because the station's grid, the distance unit and the theme may have changed on another tab.

The map's centre, zoom and layers last as long as the page. The time window and the band are kept on the phone.

### The time and band filters

**"Over the last" and "On" filter every layer of stations at once**: QSOs, Decodes, PSKReporter, and the POTA and SOTA spots. Each filter is kept per browser.

**Over the last** is a menu from 15 minutes to All time. It reads 7 days until the operator chooses.

- The menu also has **Other…**, which takes a number and a unit of minutes, hours or days. The number is a whole number of 1 or more, and the length is at most a year. Other exists because the menu steps from 1 hour straight to 6 (maintainer, 2026-12-26).
- A stored length that the menu does not list opens as Other, in the largest unit it is a whole number of.
- An empty number leaves the window as it was.

**On** is all bands or one (maintainer, 2026-12-26: one to start with). The menu lists the bands that the layers that are on hold within the time window, in band order. A location on no known band shows only under all bands.

Places, grid squares and the static parks and summits are not stations, and are not filtered.

### The QSOs layer

The layer reads the log only as far back as the time filter shows. It reads by page through `LogUi`'s log reader, newest first, and stops at the first row older than the filter's edge.

The filter starts on a short window, and **All time** is a choice, because of what a read costs. Each page is a request to the main board that every other reader of the station waits behind ([sidekick.md](sidekick.md), **Tasks and cores**). When the layer read the whole log at its first showing, a log of 1,707 QSOs took 171 requests. During them the QSOs tab's reads ran past their 10 s limit, and the station answered slowly (2026-12-08).

A read never starts from the top again:

1. Each showing reads the QSOs logged since the last showing, down to one the map already holds.
2. It then carries on back from the oldest row read, for as long as the filter reaches past that row.
3. Choosing a longer window carries on back in the same way.

Pages are 100 ms apart, and a long read draws at every fourth page.

A read that the station does not answer keeps what it has. The map's note says how far it got, for example "QSOs: 120 read, then no reply from the station", and the next showing carries on from there.

What a pin opens when tapped is in **Taps**.

### The Decodes layer

The layer shows every station heard whose grid is known, dated and banded by its newest decode. Two stores feed it:

- **Where a station is** comes from the callsign-grid cache.
- **When and on which band it was last heard** is a separate record, `{call: [slot end, dial kHz]}`. Every live decode feeds it, and so does every row read from the heard ring, whatever the message. It is held to the newest 4,000 calls. It is written to `localStorage` at most every 5 s, and as the page is left.

The record is separate because the cache's time is when a grid was last learned, not when the station was last heard. Dated by the cache, a station that was sending signal reports went stale, and the history read after a wake all read as heard just now.

A call that has a cached grid and no entry in the record is dated by the cache, and is on no band.

**The map is watched** (maintainer, 2026-12-26: Operate with the map beside it on a tablet, following propagation). A station heard while the map is on screen is drawn within about a second. What passes out of the time window falls off at the next redraw. The redraw is every 15 s under a window of an hour or less, and every minute otherwise; it is the same redraw that moves the terminator.

### Callsigns beside dots

**A QSO's callsign is written beside its dot where there is room** (maintainer, 2026-12-26, after the Queue layer's: "we should also show callsigns on the qsos").

- The call written is the newest QSO's for that grid square.
- Calls are offered room newest first, and never over a queued station's call or one already drawn. A dense log zoomed out therefore shows a few, and zooming in shows more.
- A callsign that would run off the map's right edge is written on its dot's left.
- A queued station's call is always drawn.

### Taps

**A tap on a station's dot opens its callsign card**, the one every tab opens, at zoom 4 and closer. A POTA or SOTA place, a park or summit with nobody on it, opens the map's lighter popup, `#mapPopup`.

**A callsign's text takes the tap too, at any zoom** (maintainer, 2026-12-26: "at least the callsign text should be tappable and not just the point"). The tap area is the text and 8 px around it (`LOG_MAP_LABEL_TAP_PAD_PX`). Zoomed out past 4, dots are too close for a finger to tell apart, so only a station with its callsign written takes a tap, on the text or on the dot. The map's note then reads "tap a callsign for info".

**A finger's tap cancels the mouse events the browser makes up from it.** The canvas's `touchend` listener is not passive, so it can cancel them. The made-up events land where the finger was, and once the card is open that place is the card's backdrop. A dot above where the card rises therefore opened the card and closed it in the same tap (bench, 2026-12-12, on the real app in headless Chrome). A mouse's click goes to the canvas and never had the fault.

### The Queue layer

The layer shows where the stations in Operate's queue are (maintainer, 2026-12-26: "show me a dot for their grid squares... I would like to see where the station I'm in progress with is on the map"). Its button is `#layerQueue`, and it is off until tapped.

- Each queued station whose grid the callsign-grid cache knows gets a dot, its call beside the dot, and a path from the station's grid. These are drawn over the other layers.
- The CQ is not a station, and gets no dot.
- **The lead** is the first station in the sequencer's order, and so the one it works now or next. Its dot is larger and ringed, and its path is heavier.
- The queue is the present, so neither "Over the last" nor "On" filters it.
- The map's note counts the queue, and how many of its stations have no grid yet.

The map follows the queue: Operate tells the map each time it draws the queue. Because the station re-sends the queue every second, the map redraws only when a call, its grid or the lead is different.

### The PSKReporter layer

The PSKReporter layer puts one pink diamond on each receiver's newest spot within the "Over the last" window, with a path from the station's grid (**Who hears me**). While the layer is on, the page listens to the feed too (**When it listens**). The map's note counts the stations, and says when PSKReporter is unreachable.

### The basemap

The map is drawn from vector data, not tiles. The data is Natural Earth's 110m files, which are public domain: land, countries, lakes, US states and places. With them are the islands of its 50m land. All are bundled in `webapp/app/` and served by the sidekick, so the map works offline.

Tiles were turned down for two reasons. Tiles cannot be cached on this origin, so a tile map would be blank exactly where the radio must work. And what the map shows, which is grid squares, station pins and great-circle paths, gains nothing from roads or imagery.

Coordinates are rounded to 2 decimal places, about 1 km, which keeps the files small within the app's 800 KB ([webapp.md](webapp.md), **The 800 KB budget**).

### Islands

The islands come from Natural Earth's 1:50m land, in `ne_50m_islands.json` (maintainer, 2026-12-26). The 110m land draws almost no island: of thirty groups checked, it has Oahu, Maui, Corsica and Crete. A station in the Canaries, the Azores, Bermuda, the Bahamas or Guam was therefore a dot on open water.

All of the 50m land is far larger than the 110m's, and with its countries it would take most of the app's budget (**Measured: island sizes and redraw**). The mainland's coast is also fine at the zooms the map reaches. So the file holds only the 50m polygons that do not touch the 110m land.

- Where the 110m has an island, however crude, that one stays. Andros and Abaco are examples. The two drawn together are two coasts that cross (seen on the station, 2026-12-26).
- No island is left out for its size. The cut that saves 20 to 40 KB drops Bermuda.
- `webapp/tools/map_islands.py` writes the file from Natural Earth's release, which it names, and says how an island is told from mainland.

Islands are drawn as land, with the land, and as shapes only: no border and no name. A station on one opens its card as anywhere.

**An island under two pixels across, or outside the view, is not drawn.** The islands' points are three times the land's, and drawn whole they made a redraw four times as long.

Without the file, the map is the 110m's.

#### Measured: island sizes and redraw

Sizes are as shipped:

| What | Result |
| --- | --- |
| The islands file | 1,015 shapes, 59 KB |
| The 110m land | 28 KB |
| All of the 50m land | 268 KB |
| All of the 50m land with its countries | 700 KB |

A redraw, on a phone's screen with the processor slowed four times (2026-12-26):

| What | Result |
| --- | --- |
| Without the islands | 55 ms |
| With every island drawn whole | 233 ms |
| With the two tests, size and view | 54 ms |

### Projection, zoom and pan

**The map is a hand-rolled canvas, with no framework.** The projection is equirectangular, with **one scale for both axes, cropping rather than distorting**. The base scale is `max(w/360, h/180)`. At zoom 1, where the map opens, the view therefore fills the canvas, as CSS `background-size: cover` does.

**It zooms out until the whole world is across the canvas** (maintainer, 2026-12-08). On a phone held upright, zoom 1 is the canvas's height, which is a third of the world across. That leaves no way to see a path to Japan and a path to Europe together.

Zoomed out that far, the world is shorter than the canvas. The world's turns over the poles fill the rest, as they do when the map is dragged north or south, and the map draws every such band that the window reaches. A canvas wider than 2:1 shows the whole world at zoom 1, and zooms out no further.

The map pans by drag and zooms by pinch, anchored at the pinch's midpoint, or by the wheel. Longitude wraps at the antimeridian. Great-circle paths use spherical interpolation, and split where they cross the antimeridian.

**In the code**

| What | Where |
| --- | --- |
| The map | `MapUi`, `webapp/app/map_ui.js`; `#view-map`, `webapp/app/app.html` |
| The screen's whole width | `body.on-map`, set by `showView()`, `webapp/app/page.js` |
| Loading the file at the tab's first showing | `mapShown()`, `page.js`, which calls `MapUi.init()` once and `MapUi.shown()` at each showing |
| The hash route | `applyHashRoute()`, `app.html` |
| A grid link | `gridLink()`, `webapp/app/callinfo.js` |
| Asking whether the station's grid should follow the phone | `handleGeoReturn()`, `webapp/app/settings_ui.js` |
| Opening the map, the callsign card closed first | `openMap()`, `page.js`; `CallInfo.hide()`, `callinfo.js` |
| Drawing, only while on screen; a QSO's callsign beside its dot | `renderLogMap()` and its `callLabelCandidates`, `map_ui.js` |
| The filters' menus | `#mapTimeSelect`, `#mapBandSelect` |
| Whether a time or a band passes the filters | `withinMapTimeWindow()`, `onMapBand()`, `map_ui.js` |
| Other's number and unit as a length, and a length as Other shows it | `mapWindowMsOf()`, `mapWindowParts()` |
| The bands the **On** menu lists | `mapBandsPresent()` |
| Reading the log for the QSOs layer | `loadQsoLocations()`, `qsoReadWanted()`, through `LogUi.readLogPages()` |
| The window the filter starts on | `MAP_TIME_WINDOW_DEFAULT_MS` |
| The callsign card every tab opens | `showCallInfo()`, `page.js` |
| The Decodes layer's stations | `decodeLocationsOf()`, `map_ui.js` |
| The record of when and where a call was last heard | `CallInfo.heardLast()`, `noteHeard()`, `callinfo.js` |
| Feeding that record from decodes | `noteHeardRows()`, `webapp/app/op_cues.js` |
| Drawing a station as it is heard | `decodesChanged()`, `map_ui.js` |
| A tap | `handleLogMapTap()`, `showMapPopup()`, `map_ui.js` |
| The Queue layer's stations | `queueStations()`, `map_ui.js`; `queueMapStations()`, `webapp/app/op_queue.js` |
| Operate telling the map the queue was drawn | `renderQueue()`, `op_queue.js`, through `mapQueueChanged()`, `page.js` |
| Whether the queue differs from the one drawn | `queueSig()`, `map_ui.js` |
| Drawing the basemap, islands with the land | `drawLogMapBasemap()` |
| The islands worth drawing | `islandsAtScale()`, `LOG_MAP_ISLAND_MIN_PX` |
| The furthest zoom out | `logMapMinZoom()` |
| The world's turns over the poles | `computeVerticalBands()` |
| The tab, in a browser: nothing of the map fetched before it opens, Operate as it was on return with no reload, each link, the tab bar at 320 px, a finger's tap on a station's dot leaving its card open, and a load at `#map` with where the phone is | `webapp/tests/browser/test_map_tab.js` |
| The QSOs layer's read, in a browser against a stand-in log of 600 QSOs, and the QSOs' callsigns | `webapp/tests/browser/test_map_log_read.js` |
| The **Other…** length, the band menu, and the Decodes layer as it is watched, in a browser | `webapp/tests/browser/test_map_filters.js` |
| The record of when and where a call was last heard, host-tested | `webapp/tests/test_grid_from_history.js` |
| The Queue layer, in a browser | `webapp/tests/browser/test_map_queue.js` |
| The islands, in a browser | `webapp/tests/browser/test_map_islands.js` |
