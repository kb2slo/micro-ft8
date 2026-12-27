# Web app: Settings

This file describes the web app's Settings tab and what hangs off it: the menu and its pages, the settings the station keeps, software update, the rule every text field follows, the sync with the operator's QRZ logbook, reporting to PSKReporter, and the app as a Home Screen icon. It is one of six files on the web app. The hub, [webapp.md](webapp.md), has the opening for the whole app.

Three ideas organise this file:

1. **The station keeps the settings, and every phone shows the same.** A setting that is the station's is kept on the main board. Only what belongs to one viewer is kept in the browser.
2. **A control writes the moment it changes.** There is no Save button, and a write that does not land puts the control back to what the station holds.
3. **The browser does the online work, and the station does not wait on it.** The update check, the QRZ sync and the spots go from the phone to the internet. Without internet or an open page they do not happen, and operating goes on.

**Terms.** The terms every doc shares, such as main board, sidekick, pairing token, QSO, QMX, HL2 and PTT, are defined in [system.md](system.md), **Terms**. The app's terms, such as the station, the config reply, the queue, a reference and a spot, are in the hub's Terms. This file also relies on these:

- The **slot bar**, the **radio bar** and its **radio drawer**, the **CQ row**, the **dock** and the **Decodes bar** are parts of the Operate tab ([webapp_operate.md](webapp_operate.md), [webapp_decodes.md](webapp_decodes.md)). A **toast** is a short message over the page, and a **sheet** is a panel that covers it.
- The **CQ's modifier** is the word a CQ carries after CQ, such as DX or POTA ([autoseq.md](autoseq.md), **The queue**).
- **Skip TX1** is the setting that opens a QSO with a report in place of the station's grid ([autoseq.md](autoseq.md)).
- **The overlay** is the set of config writes that are sent and not yet answered, laid over the station's last reply.
- An **image** is one board's firmware, and a **manifest** is the published list of the images on offer, with their hashes ([updates.md](updates.md)).
- An update **channel** is Stable or Dev, and is not the dial and mode that "channel" means in the other docs.
- **The review** is the question an update asks before it starts, and **the hold** is the stop on transmitting while an update runs.
- A **stale** page is one that is not the app the sidekick serves.
- A **run**, a **look** and **the relay** are defined at the top of **QRZ sync**.
- A **Home Screen launch** is the app opened full screen from an icon on the phone, not in a browser tab.

The flow, end to end: the page polls the config reply and draws the Settings menu and its pages from it. A changed control shows the change at once and sends one write with the pairing token. The sidekick passes the write to the main board, which keeps the value or refuses it, and the next reply shows what the station holds. A software update starts in the page, which reads what is published and posts a plan to the sidekick. The sidekick then carries the plan out by itself, while every open page shows the progress. The QRZ sync and spotting run in the page alone: it reads the station's log and decodes, and reaches QRZ and PSKReporter through the project's site.

## Settings › Station

The Station page of Settings is the one home of the station's settings: its identity, how it calls CQ, how it runs a QSO, and the references it is activating (operator decision, 2026-11-11). Operate has no sheet for them, for two reasons: a second place split one set of settings in two, and a full-screen sheet covered the slot bar. On this page the slot bar stays in view. One function, `openStationPage()`, opens the page from Operate.

### Opening the page and writing a change

The radio drawer's **Station ›** opens the Settings tab on this page. The page's Back button then reads **‹ Operate** and returns there. Opened from the Settings menu, it reads **‹ Settings**. The menu's row for the page reads the call, the grid square and how the station calls CQ, for example "KB2SLO · EM10 · CQ POTA".

There is no Save button: **each control writes its own key the moment it changes**, with one `PUT` of one config line. The page then reloads the whole station's config, whether the write landed or not. After a success, the reload brings the CQ row's Sends text and the dock line back in sync with what actually landed. A refusal is a toast, and the reload puts the control back to what the station holds.

### Identity

Identity holds **Call**, **Grid** and **Comment**. Grid has a subsection to itself.

**Comment** is a choice of **Standard** or **Custom…** (maintainer, 2026-12-22). Standard stores the main board's default comment, `micro-FT8 / /Radio`, so the comment follows the radio with nothing to type. Custom shows the comment's text to edit, and says what `/Radio` and `/Grid` are filled in with. Picking Custom writes nothing until the text changes.

No setting records which of the two was chosen. A comment equal to the standard one shows Standard and any other shows Custom, so the main board and the API know nothing of the choice.

Under the comment, **Logged as:** shows the comment with `/Radio` and `/Grid` filled in as the main board fills them when it logs a QSO. A new station's `micro-FT8 / /Radio` therefore reads as what a QSO carries, "micro-FT8 / QMX", and not as the words themselves (maintainer, 2026-11-20). The line is hidden for a comment with neither macro.

`webapp/tests/test_comment_hint.js` tests the choice and the **Logged as:** line on the host, reading the default comment from the main board's source. `webapp/tests/browser/test_comment.js` tests the control in two browsers.

### Grid

The Grid field has a format check in the browser that matches the main board's exactly: 4, 6 or 8 characters, with the field `A`–`R`, the square `0`–`9`, the subsquare `A`–`X` and the extension `0`–`9`. A malformed grid is refused in a toast and never sent.

The check exists because the firmware does not report a refusal. On a bad grid write it silently *keeps the old value*, so without the check a typo would read as accepted while the grid never changed.

A note under the field always says the CQ carries the first four characters. With it is the same compact location badge that a decode or QSO row shows for a grid, such as "TX·US". Typing a grid therefore gives the operator the same "is this where I think it is" check they already get on another station's grid.

**Set from GPS** reuses the `geo.html` handoff ([webapp.md](webapp.md), **A non-secure origin**). Its return route is `#station`, which the app's hash routing opens straight to this page.

### Calling CQ

- **Sends** is a preview of the CQ message, from the same function as the CQ row's preview.
- **Type** is the CQ's modifier, the `cq_mod` setting ([autoseq.md](autoseq.md), **The queue**): CQ, CQ DX, CQ POTA, CQ SOTA, CQ QRP, or **Other…**. A named choice writes at once.
- **A field, shown only for Other,** takes any other modifier, such as `HI` or `AK`. Picking Other writes nothing by itself. A valid modifier writes `cq_mod`, and one that Type names, typed here, shows as that choice.
- **CQs** is the CQ's count, the `cq_tries` setting, from 1 to 99. It is the same stepper control as **Tries**, under **QSOs**.

A modifier that is not one to four letters or three digits is refused in a toast. The browser's check is held to the main board's by shared test vectors in `webapp/tests/test_cq_mod.js`.

### QSOs

| Control | Setting | What it sets |
| --- | --- | --- |
| **Skip TX1** | `skiptx1` | On or Off |
| **Tries** | `tries`, 1 to 20 | How many times each QSO message goes out ([autoseq.md](autoseq.md), **Tries**) |
| TX offset | `offset`, `offset_src` | The audio offset the station transmits at: **Random**, **RX** or **Fixed** ([autoseq.md](autoseq.md), **TX offset**) |

Tries is the same stepper control as a queue row's count. It writes about 0.8 s after the last change.

The three TX offset choices send the firmware's values 0, 2 and 1 in that order, which `webapp/tests/test_offset_src.js` pins. Fixed, the value 1, uses the Offset Hz field. On Random, a QSO keeps one offset and a CQ rolls a new one each time.

### Activation

Activation is a list of references, each with its programme, kept in the `act_refs` setting, for example `POTA:US-1234,SOTA:W7O/CC-001`. The list has an Add row and an × on each reference.

- The programme is inferred from the reference itself: a `/` means SOTA, otherwise POTA.
- A reference containing `,` or `:` is refused in the browser before it is sent. Those are the list's delimiters, so such a reference could never round-trip.
- The check is of format only. There is no store, nearby list, map, or verified/unverified badge yet, because nothing exists to check a reference against until the reference store ships (the activator-mode epic, [I18](../roadmap/activator-mode.md)).

The source of truth is the main board's `normalize_act_refs()` in `components/station/station.cpp`. It drops a malformed token and keeps the others, and does not reject the whole write. A hand-edited settings file is held to the same function, and so will be the add screen that the epic plans with the reference store (its step A3).

**Adding the first reference switches the CQ's modifier to POTA or SOTA.** When `act_refs` goes from empty to non-empty, the main board sets `cq_mod` in the same write: SOTA if any SOTA reference is present, so a mixed activation defaults to SOTA, and POTA otherwise ([logging.md](logging.md), **The CQ's modifier follows the activation**). Only that one transition derives it. Adding or removing a reference afterward never overrides a manual Type change made on this same page.

### What is not on the page

Each control has one home, so three things are elsewhere. The CQ's call buttons and a queue entry's count are on the queue's rows. Band and frequency are in the radio drawer.

**Not yet on the page:** the grid check against a station's references (epic [I18](../roadmap/activator-mode.md), **Later**).

**In the code**

| What | Where |
| --- | --- |
| Opening the page from Operate | `openStationPage()`, `webapp/app/settings_ui.js` |
| Writing one config line and reloading the station | `putConfigLine()`, `webapp/app/config_ui.js` |
| Standard or Custom, from the comment itself | `commentChoice()`, `showCommentChoice()`, `settings_ui.js` |
| The **Logged as:** line | `commentPreview()`, `settings_ui.js` |
| The grid's format check in the browser | `gridFormatOk()`, `settings_ui.js` |
| The main board's grid check | `normalize_grid_maidenhead()`, `components/station/station.cpp` |
| Keeping the old grid on a bad write | the `StationKey::Grid` case of `apply_key()`, `station.cpp`, which `station_parse()` calls for each line |
| The location badge | `CallInfo.shortLocation()`, `webapp/app/callinfo.js` |
| Opening the page from `#station` | `applyHashRoute()`, `webapp/app/app.html` |
| The Sends preview | `cqSendsText()`, `webapp/app/op_queue.js` |
| Which Type choice shows for a modifier | `cqModChoice()`, `settings_ui.js` |
| The modifier's check, in the browser and on the main board | `cqModOk()`, `settings_ui.js`; `station_cq_mod_ok()`, `station.cpp` |
| The modifier at the start of an activation | `porta_host_config_set()`, `poe_p4/main/porta_host.cpp` |

## Settings that live on the station

Some settings are the station's, not one viewer's. They are kept on the main board, in `station.json` beside the call and grid (`components/station`; [main_board.md](main_board.md), **The settings file**), and the web app reads them from every config reply. Each phone, at each of the station's addresses, therefore shows the same (maintainer, 2026-11-22). One module, `ConfigUi` in `config_ui.js`, reads the config and makes every write ([webapp.md](webapp.md), **Build**, The script by area).

### What is kept on the station

| Setting | Key | Described in |
| --- | --- | --- |
| The QRZ logbook key | `qrz_key` | **QRZ sync** |
| The QRZ logbook's callsign | `qrz_book` | **QRZ sync** |
| The day sending to QRZ by itself was turned on | `qrz_live` | **QRZ sync** |
| The distance unit, `km` or `mi` | `dist_unit` | this subsection |
| The five decode-list options of the Decodes bar's **Rows** | `show_bearing`, `queue_marks` | [webapp_decodes.md](webapp_decodes.md), **Decode rows and tap to reply** |
| | `worked_marks` | [webapp_decodes.md](webapp_decodes.md), **Worked and activation cues on decodes** |
| | `heard_marks` | [webapp_tools.md](webapp_tools.md), **Who hears me** |
| | `show_sent` | [webapp_decodes.md](webapp_decodes.md), **What we sent** |
| Whether the station reports to PSKReporter | `pskr_report` | **Spotting** |

The map and `callinfo.js` take the distance unit from the same config reply.

The main board refuses a value it would not keep. `host_mock/test_station.cpp` holds the keys, their defaults and the mask of the QRZ key.

### Writing a setting

A control shows its change at once and then writes its key. A write that does not land puts back what the station last said. That covers a write that is refused, one from a browser that is not paired, and one with no main board.

**Every config write is laid over the config from the moment it is sent until it is answered.** The page works from `lastCfg`, which is the station's newest reply (`stationCfg`) with the keys being written set to the values written. This has two effects:

- What a control works out from the config builds on a tap that is not yet answered.
- A reply that left the station before a write landed does not put the old value back.

A write that does not land drops out of the overlay, and the re-read shows what the station holds.

Without the overlay, two quick taps in the radio drawer lost the second: FT4 added, then FT8 removed, left both. A Rows switch tapped after another also jumped back (maintainer, 2026-11-28: toggling Rows felt laggy).

The writes themselves are not held back or merged, for two reasons. An Operate control takes effect when it is touched ([webapp_operate.md](webapp_operate.md), **Why not, on Operate**). And one save of several keys let a refused band write drop every later one.

**Why not a copy on the phone that never yields to the station.** It was considered and not built: a refused write would then show a setting the station does not have, and phones would disagree.

`webapp/tests/test_station_prefs.js` tests the overlay on the host. Two browser tests run it with replies held back 1.5 s: `webapp/tests/browser/test_config_bursts.js`, which covers the two quick taps in the drawer, and `webapp/tests/browser/test_rows_panel.js`.

### The QRZ key is a secret on an open read

`GET /api/config` needs no token. The main board therefore serves the QRZ key there with every character but the last four as `x`, or all of them for a key of eight characters or fewer. It masks the key in its console line too.

A read of that one key has it whole: `GET /api/qrz_key`, which the sidekick serves only with the pairing token ([sidekick.md](sidekick.md)).

### Kept per browser

What belongs to one viewer, or to this browser, is kept in the browser:

- the pairing token;
- the theme;
- the decode sort and filter ([webapp_decodes.md](webapp_decodes.md), **Decode sort and filter**);
- the map's time window and the PSKReporter list;
- a running SWR sweep;
- the Home Screen hint;
- the QRZ relay's call budget, which is this page's spending of the relay and is kept for the key it was for (**QRZ sync**);
- the caches: the station state shown before the first reply, the call-to-grid cache, CQs heard, and PSKReporter spots.

**In the code**

| What | Where |
| --- | --- |
| The config's read and every write | `ConfigUi`, `webapp/app/config_ui.js` |
| Taking the station's settings from a config reply | `applyStationPrefs()`, `webapp/app/page.js` |
| Taking the QRZ settings from a config reply | `qrzConfigChanged()`, `webapp/app/qrz_ui.js` |
| The config every part of the page reads | `lastCfg`, a global of `page.js`, which `ConfigUi` writes |
| Laying a write over the config | `beginConfigWrite()`, `prefPending`, `config_ui.js` |
| Taking a reply under the writes on their way | `takeConfig()`, `stationCfg`, `config_ui.js` |
| Refusing a value the main board would not keep | `station_pref_refusal()`, `components/station/station.cpp` |
| Masking the QRZ key | `station_mask_secret()`, `station.cpp` |

## Settings

The Settings tab is a menu and nine pages, one shown at a time inside the tab, so the slot bar and the tab bar stay in view. Two more pages sit under a page: **Licences** under **Help & about**, and **Release notes** under **Software update**. The operator asked for settings that are grouped and nested, in Operate's style, with no change to what any control does (operator, 2026-11-11). One function, `showSetPage()`, shows a page.

The tab itself does not scroll: the body of the menu and the body of each page scroll instead. The menu, the navigation between pages and every page's code are in `settings_ui.js`, as the module `SettingsUi` ([webapp.md](webapp.md), **Build**, The script by area). Two helpers in `page.js` are shared with the Tools tab's menu.

### The menu

The menu (`#setRoot`) has a row for each page, under three headings:

| Heading | Page | Holds |
| --- | --- | --- |
| Operating | **Station** | **Settings › Station**: identity, how it calls CQ, QSOs, activation references |
| | **Radio & bands** | Radio, the line saying which radio the settings are kept for, Transmit power for an HL2, **In the radio**, the active bands |
| | **Amplifier** | the **Amplifier** switch and, while it is On, the PTT check, Min TX delay and the two RF-sensing options |
| System | **Network** | the sidekick's mode, network and address, Forget WiFi, the sidekick's own network |
| | **Pairing** | whether this browser is paired, and the token |
| | **Software update** | **Settings › Software update** |
| More | **Display** | the station's units, a line saying the decode rows' options are under Operate's **Rows**, and this browser's theme |
| | **Diagnostics & reset** | the link counters, the sidekick's uptime, Storage (debug), Factory reset |
| | **Help & about** | **Settings › Help & about**: how to get help, each board's version, acknowledgements, and **Licences** below it |

**Radio & bands** holds four things besides the Radio menu:

- A line naming the radio that the bands and amplifier settings are kept for. It comes from the config reply's `radio_id` and the radio's model ([main_board.md](main_board.md), **The settings file**).
- Transmit power, for an HL2 on firmware that transmits on one ([hl2.md](hl2.md), **Transmit**). It offers the levels up to the firmware's cap and shows the one in force, from the config reply's `hl2_tx_max_mw` and `hl2_power_mw`. Without that firmware there is no control, and the Radio menu reads "Hermes-Lite 2 (receive only)".
- **In the radio**, the settings the radio itself holds: Tune power and Max. PA voltage (**Settings › Radio & bands: In the radio**).
- The active bands.

**Amplifier** shows different detail for each radio. The PTT check (**Settings › Amplifier: the PTT check**) and **Recover from SWR protection trips** belong to a QMX and are shown for a QMX alone. An HL2 has a line saying that its EXTTR output keys an amplifier, with nothing to set ([hl2.md](hl2.md), **Transmit**). `webapp/tests/browser/test_hl2_power.js` holds this in a browser.

### A menu row

A row has the radio bar's shape: a ring with the page's icon, the page's name over one quiet line, and the accent chevron that a replyable decode ends in.

The line says what the page holds at the moment. Examples are "KB2SLO · EM10 · CQ POTA", "QMX · 40m 20m", "Off" or "Keyed by TX PTT grounded · 50 ms delay", and "WiFi · home · 192.168.1.20". The radio named is the one chosen, not the one detected.

The lines come from `settingsMenuModel()`, which is pure and host-tested by `webapp/tests/test_settings_menu.js`. It is fed from what the pages already hold, when Settings or the menu shows and once a second while the tab is up. The once-a-second redraw is needed because the config poll, pairing and the update check change without telling the menu.

### A row turns amber when its page wants something

An amber row is marked by tint, edge, glyph and words, as the radio bar's states are. Four things turn a row amber:

- no call is set;
- the amplifier is On and the PTT check found a band wrong;
- the browser is **Not paired**;
- a firmware update is offered, or the app changed under this page and wants a reload.

The Settings tab's dots, for not paired and for an update available, therefore each lead to an amber row.

### A page

A page has **‹ Settings** and its title in a header that stays in place. A page comes in from the right, and the menu comes back from the left, with no motion under the system's reduce-motion setting. Focus goes to the page's title, and on the way back to the row that opened it.

- The Settings tab, tapped while on Settings, returns to the menu.
- Leaving the tab and coming back keeps the page.
- `#network` opens the Network page and `#station` the Station page (`applyHashRoute()`).
- A page is not a history entry: the browser's Back leaves the app.

### Controls, in Operate's vocabulary

| Control | How it is drawn |
| --- | --- |
| A field | one line, its name left and its value right |
| A typed value | the drawer's frequency field: boxed, monospaced, bold |
| A menu | the Decodes bar's pill |
| An On/Off menu | a pill that fills with the accent when On, by the `select.onoff` rule and CSS `:has()`; without `:has()` the pill reads On all the same |
| A tick box | a switch |
| The active bands | the drawer's band grid, four across, any number on |
| A page's main action, such as **Update** or **Save** | one filled button |
| **Forget WiFi** and **Factory reset** | the radio bar's Stop outline |
| A warning (`.setnote.warn`) | the radio bar's amber tint with an edge |

Each button of the active bands' grid has a hidden tick box under it, so the control and its `change` event are those of a tick box.

Each message stays by its button: Network's actions report under Forget WiFi (`#netMsg`), and Factory reset reports under itself (`#resetMsg`).

**In the code**

| What | Where |
| --- | --- |
| Showing a page of Settings | `showSetPage()`, `webapp/app/settings_ui.js` |
| Showing one page of a menu, and drawing a menu's rows | `showMenuPage()`, `drawMenuRows()`, `webapp/app/page.js` |
| The line saying which radio the settings are kept for | `radioKeptText()`, `settings_ui.js` |
| What Transmit power offers and shows | `hl2PowerModel()`, `settings_ui.js` |
| The Amplifier page's detail, by switch and by radio | `syncAmpDetail()`, `settings_ui.js` |
| Each row's line and tone | `settingsMenuModel()`, `settings_ui.js` |
| Feeding the menu from the pages | `renderSettingsMenu()`, `settings_ui.js` |

## Settings › Radio & bands: In the radio

**In the radio** shows the settings that the radio itself holds: **Tune power (%)** and **Max. PA voltage (V)** ([radio.md](radio.md), **The radio's settings in Radio & bands**). They are listed in one table, `RADIO_SETTINGS`, which the SWR sweep shares because it sets Tune power too. Nothing is stored on the station.

| Setting | Config key | What the radio takes |
| --- | --- | --- |
| **Tune power (%)** | `radio_tune_pct` | 0 to 99 |
| **Max. PA voltage (V)** | `radio_pa_volts` | 0 to 99.9, with one decimal |

### Reading and writing a setting

A row shows once the main board has read its setting from this radio, which is when the key appears in the config reply. The section hides when no row shows, as it does with the HL2.

A change posts `<key>=<value>` to `/api/radio/setting`. A value the radio's menu editor would not take is refused in the page with the range, and the field is reset. Such a value is one that is not a plain number, or that has more digits than the table of the two settings allows.

While the config reply's `radio_setting_write` reads `writing`, the fields are disabled and a line says so. A failure stays on the page in amber. The field then shows what the radio's next read holds.

### One tap to the sweep's Tune %

Under Tune power, **Set it to 25%** writes, in one tap, the Tune % at which the SWR sweep reads true. It sits beside the field while the radio holds another value. The sweep page offers the same under its warning.

### Operate's Tune readout names the Tune %

While the radio is tuning, and once the radio has reported the setting, Operate's readout reads "Tune 30% · 4.9 W · SWR 1.30". It fits the slot bar at 320 px. Operate has no control for the Tune %, because a write is refused while Tune keys the radio (maintainer, 2026-11-16).

**In the code**

| What | Where |
| --- | --- |
| The settings, and why a value is refused | `RADIO_SETTINGS`, `radioSettingRefusal()`, `webapp/app/radio_settings.js` |
| Drawing the rows and the write's state | `renderRadioSettings()`, `webapp/app/op_radio.js` |
| The Tune % the sweep reads true at | `TUNE_PCT_FOR_SWEEP`, `radio_settings.js` |
| Operate's Tune readout | `txReadout()`, `op_radio.js`, host-tested by `webapp/tests/test_radio_bar.js` |

## Settings › Amplifier: the PTT check

The Amplifier page says how the radio keys an external amplifier, and checks that a QMX is set to key it that way. PTT (push to talk) is the output a radio uses to switch an amplifier to transmit. One function, `ampPttCheck()`, makes the check.

### The Amplifier switch

**Amplifier**, On or Off, is the page's first row. It is the `amp` setting ([radio.md](radio.md), **The amplifier switch**).

- **Off:** the rest of the page is not shown, the PTT check is not run, and the menu's row reads "Off". The main board keeps the amplifier settings and puts none in force.
- **On:** the page shows the settings as saved.

### Which output keys the amplifier

**Amp keyed by** says which of the QMX's PTT outputs keys the amplifier. It is the `amp_ptt` setting:

| Value | Choice |
| --- | --- |
| 0 | Not checked, the default |
| 1 | TX PTT grounded |
| 2 | TX PTT +5V |

A Micro PA100+ keys from TX PTT grounded (operator, 2026-11-09).

### The check

The QMX holds PTT outputs for each band, and the main board reads them when the radio connects ([radio.md](radio.md), **The QMX's settings, read at link-up**). The check compares them with the choice of **Amp keyed by**, on each active band the radio has. It has three results:

- **Right:** the chosen output alone is on. The line then says the radio's model and that every active band is right.
- **Wrong:** an amber line names each active band that differs and what it has on, for example "40 m: no PTT output on". Another TX output on with the chosen one would key the amplifier from both, and an RX output keys it on receive, so either is named. The line also names Serial 6 on PTT when that setting makes the jack a serial port.
- **Not read yet:** before the read finishes, the line says so.

With Not checked chosen, the line is hidden.

The line is redrawn on every config poll, so a radio plugged in while Settings is open updates it. `webapp/tests/test_amp_ptt_check.js` tests the check on the host.

### Fixing the radio from the page

Below a Wrong result, **Set the radio's PTT outputs** fixes the radio from the page. It asks first, naming the bands the radio transmits on. It then posts the keying to `/api/radio/ptt`, and the main board writes the radio ([radio.md](radio.md), **Setting the PTT outputs**).

While the config reply's `radio_ptt_write` reads `writing`, the button is disabled and the line says so. A failure is shown under the bands.

**In the code**

| What | Where |
| --- | --- |
| The check | `ampPttCheck()`, `webapp/app/op_radio.js` |
| The bands the radio transmits on | `radioTransmitBands()`, `op_radio.js` |
| Redrawing on every config poll | `applyOperateLive()`, `op_radio.js` |

## Settings › Software update

**One Update for the station** (maintainer, 2026-11-12; [updates.md](updates.md)). The main board and the sidekick are its parts. They are named in its progress and in a failure, and nowhere else are they offered apart. One module, `FwUpdates` in `updates.js`, holds the logic: the offers, the plan and its request body, the review's text, the steps, the stale rule and every sentence.

**The web app is part of the sidekick's image** ([sidekick.md](sidekick.md), **Web root**). It moves with the sidekick and is not a part of the update in itself: no step installs it, and nothing is fetched for it.

The page has two parts, **Installed** and **Updates**, and a row that opens **Release notes**.

### Installed

Installed says what runs at the moment.

- **This station** is one line: the version both boards run, as its label and commit, "b1322 (0c5ccec)". While the boards differ, it gives each board's version.
- **Channel** is the station's channel, Stable or Dev.

Each board's line, and the app pushed from the bench, are under **Versions** on **Settings › Help & about**.

### A page that is not the app the sidekick serves

Such a page says so on a sheet over every tab, with Reload (maintainer, 2026-11-15, at the bench, where a notice on this page alone went unseen).

The page learns it from two strings. Every config reply names the app the sidekick serves, in `sk_app`: the sidekick's version, or the build id of a bench push. The page was stamped with that same string when it was built. The two differ once the sidekick has been updated, rolled back or pushed to under an open page.

The comparison is made on every reply of the poll the page already makes, with no fetch of `app.html`. That includes a reply the main board did not answer, which `webapp/tests/test_app_stale.js` holds. The state therefore clears by itself. A sidekick that does not say which app it serves, and an unbuilt page, are never called stale.

**It compares build ids, not bytes.** Two builds of one changed tree report the same `-dirty` version and are not told apart. For that reason a bench push's id carries the time it was built, so each push is another app to a page left open.

The sheet reads **The app has been updated**, "A reload is required to use it.", with the one button, **Reload**. There is nothing to decide, so nothing dismisses it. Two reasons justify a sheet that cannot be dismissed. A page from before an update, talking to the firmware after it, is the mismatch that the app's place in the image is there to remove. And the state arises only after an update, a roll back or a bench push, none of which leaves a QSO in progress. It is a tap all the same, never a reload by itself, which could take a half-typed setting with it.

**One guard keeps a broken setup from shutting the operator out.** The page remembers, in this tab's `sessionStorage`, which app it last reloaded for. A fresh page may be not that app either, as when something hands back a cached copy or two sidekicks answer to one name. The sheet then does not come back for it. The notice with Reload under Installed stays, and the menu's row is amber.

The sheet never shows over the update's sheet, whose **Close** reloads instead (**Result**).

### The offer

**Updates** is one line, "A newer build is published" with about how long the update takes, and one **Update** button. Under the button, for a plan that updates the main board, a note reads "It switches the radio off at the end."

Under that, when the other channel has a build, is its button: **Switch to Stable (0.1.0)** or **Switch to Dev (b1322)** (**Channels**).

The Settings tab carries a dot while an update is offered, as it does when the browser is not paired, and the menu's row reads **Update available**. Nothing on Operate announces an update, because Operate has no banners ([webapp.md](webapp.md), **Screens**). Settings does not link the sidekick's `/update` page.

### What is published

The page reads each channel's manifest for the boards:

| Channel | Manifest |
| --- | --- |
| dev | `https://micro-ft8.kalikstein.com/download/manifest.json` |
| stable | `https://micro-ft8.kalikstein.com/download/manifest-stable.json` |

The stable manifest is absent until a release is cut, which is no error ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Public Cloudflare mirror**).

The page reads both when it opens, when it becomes visible, and every 60 s while it is visible. The review reads both again. Because the manifests are fetched over HTTPS, the hashes in them are authenticated ([system.md](system.md), **The inversion**). With no internet from the phone's network, the section says updates cannot be checked from here.

### Channels

A station is on the stable channel or the dev channel. The channel is read from the version its main board reports and is stored nowhere. A release, `0.1.0+0c5ccec`, is stable. Anything else is dev, including a bench build's bare SHA ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **An image carries its version**).

**Update** goes to the manifest of the station's channel. What each board is offered depends on what it runs:

- A board on that channel is offered only a later build, never an older one. Later is by build number on dev and by release number on stable.
- A board running anything from outside the channel is offered the channel's build. That covers the other channel's build, a bench build, and a build of a changed tree.

A manifest never offers an image that is not of its channel.

Sentences name a version by its label, "Updated to b1322". Requests and comparisons use the whole string.

### Switching channel

Switching channel is the one Update, run against the other channel's manifest. Every board that differs is offered, an older build included, and the switch goes through the same review, hold, progress and result.

Its review opens "This station moves to the Stable channel, 0.1.0." It adds "That is an older build than the one it runs." when the station's dev build is numbered above the release's commit, which is the manifest's `build`. A bench build's age is not known and not guessed, and dev is never older than a release.

Because the main board updates first, a switch that fails after it already reads as the new channel. The next **Update** finishes it, and Retry reopens whichever of the two it is by then.

Before 1.0 nothing promises that an older build can read settings or a log that a newer one wrote.

**A switch to 0.1.0, a release from before the app shipped in the sidekick's image, leaves the sidekick with no app.** That image serves its app from the `web` filesystem, which a sidekick on the current partition table does not have. After the switch it serves no app, and USB is the way back. How 0.1.0 runs with no `web` partition is not checked. Nothing guards against the switch: the next release carries its app.

### The app, on each channel

The app on each channel is the one in the sidekick's image. A release's image carries the app built at its tag, and a dev image the app at its commit, so a switch of channel moves the app with the sidekick.

A push to `main` that touches only the app builds and publishes firmware too ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md)). An app change therefore reaches a dev station as an update of both boards: every board whose version differs is offered.

There is no "skip this version": the next build replaces it.

### Unavailable

In two cases the page shows a reason in place of the offer's line:

- No main board is linked. The boards update together, and a sidekick alone is updated over USB.
- The sidekick is on its own access point, so it has no internet to download from.

**A plan that would leave the two boards on different `PORTA_PROTO_VERSION`s is not offered.** A main board the sidekick cannot talk to can only be recovered over USB. The plan is marked `blocked: 'pair'`. For a board being updated the protocol version comes from the manifest's `proto`, and for one that is not, from the `sk_proto` and `host_proto` of `/api/config`.

### Two questions, before anything happens

A tap on **Update** asks up to two questions before the update starts (maintainer, 2026-11-13). A phone that is not paired is asked to pair instead.

**The first question is the band change's** ([webapp_operate.md](webapp_operate.md), **Band and frequency**). It is asked with a CQ running, a QSO queued or a transmission on the air: "Update? This ends your CQ…". A yes ends them at once, by the band change's code, as a band change does. With nothing in progress it is not asked.

**The second question is the update's review**, which stops nothing. It says, in order:

1. The release notes, chosen as the paragraph after this list says.
2. About how long the update takes.
3. That nothing transmits until the update is done.
4. For a plan that updates the main board, that the radio is switched off: "At the end the main board switches the radio off, so that it connects again when you switch it back on." Nothing checks for a radio ([main_board.md](main_board.md), **Firmware updates**).
5. That the update goes on if the phone locks.

The review does not say the station keeps receiving, because the main board decodes nothing while its image is sent.

**The review opens with the release notes** ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Release notes**). Which notes it shows depends on the station:

- **A station on stable:** every release after the one its main board runs, up to the one offered, newest first. A station that skipped a release therefore reads both.
- **A switch from dev, or a main board on no release:** the offered release's notes alone, since a dev build is not ordered against a release by number.
- **On the dev channel:** none.

Each release reads as "What 0.3.0 changes:" and a line per item: "New: …", "Changed: …", "Removed: …". Every release's note can be read at any time under **Release notes**.

The time the review gives depends on the plan. The measurements are from the bench (2026-11-10).

| Plan | The review says | Measured |
| --- | --- | --- |
| The sidekick alone | "about a minute" | 28 to 42 s |
| The main board alone | "about two minutes" | 98 s |
| Both boards | "about three minutes" | |

### Release notes

Release notes is a page under this one, the last row on it, where every release's note can be read at any time (maintainer, 2026-12-14). Without it, an operator who has updated could not read again what the update changed, nor what an earlier release did.

- The page lists every note the stable manifest carries, newest first by number, one row for each release.
- All rows are closed at first, and a row opens in place (the maintainer's decision of the same day).
- A row says the day the release was cut, "6 Dec 2026", from the note's `date`. A note with no date shows only its number.
- A group with no lines is not drawn.
- The release the main board runs reads "This station runs it". A station on dev or a bench build reads all the notes, with none marked.

The page draws from the manifest the update check last read, and reads the manifest when there is none. It therefore needs internet, as the check does. Without it the page says "Release notes cannot be read from here: this phone has no internet on this network."

Nothing is kept in the image. A note in the app would be only the notes up to that app's release, and the manifest has them all.

The site shows the same list at `release-notes.html`, from the same manifest, with each release linked by its number (`#0.5.0`). `webapp/tests/browser/test_release_notes.js` holds the page's wiring.

### What a tap does

The page posts every firmware offer, the main board's first, to `/api/fw/start` as one body. The sidekick carries the plan out by itself. That is the whole of the page's part:

- The sidekick takes the hold on transmit as it accepts the plan, and the main board ends the queue again. Nothing taken up between the two questions therefore keys the radio ([sidekick.md](sidekick.md), **Firmware updates**).
- A phone that locks or leaves, from the tap on, stops nothing.

Each image's URL is its dated name under `ota/`, which no later publish overwrites. A build published while an update runs therefore changes nothing in it ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Public Cloudflare mirror**).

**A start request that does not get through is asked after, then sent once more.** The sidekick closes its least recently used connection to make room for a new one, and a browser never sends a POST again by itself. A network error therefore does not say whether the request arrived. A second later the page reads `/api/fw/status`, and acts on what it finds:

| The status says | The page |
| --- | --- |
| This plan is running | takes the update as started |
| Another plan is running | reports "An update is already running" |
| Anything else | sends the request once more |

A second failure is "The sidekick did not answer", with Retry.

This was seen once, on 2026-11-15, right after a relay of the app that the page then still ran. There was no record of the request on the sidekick, and the cause is not known. A start that needed any of this therefore says so on the result, with the browser's error.

### Progress, on every phone

Progress shows on a sheet that covers every tab until the update ends. Nothing under the sheet, such as the radio bar or the Settings menu, therefore needs a state for an update in hand.

The sheet is a list of the steps, each marked done, in hand or to come. For each board the steps are download, verify, send to the main board, and restart. A download and a transfer show a percentage at the end of the row's first line. The percentage is kept apart from the step's text so that a long step's wrap cannot leave it on a line of its own.

While the firmware updates, the page polls `/api/fw/status` once a second and draws what the sidekick says. Every phone therefore shows the same sheet:

- A phone that opens the app in the middle of an update shows it.
- A phone with the app already open finds it on its next check of what is published (**What is published**).

**Cancel update** is offered until a board's image is handed over, and not while a board restarts. A poll that fails is taken as the sidekick's restart, which is the plan's last step.

### Result

The result sheet says "Updated to b1322", or the reason for a failure, such as "Verification failed — still on b1321" or "New version did not start — rolled back to b1321".

**After a failure**, the step it failed at is marked, and **Retry** opens the review again against what is published then. The review is the update's or the switch's, whichever was tried.

**After a success**, a plan that updated the main board says "Switch the radio back on. If it does not connect, switch it off and on." When the sidekick was updated it adds "Close opens the new app."

**Close reloads the page that ran the update,** into the app that the sidekick's new image serves. That page follows the update to its result. A page reloaded in the middle of the update is not the one that started it, and loses the result and Retry.

**A phone that did not start the update** is shown a result only when the update failed. That result has no Retry, since the phone has no plan to run again. Its **Close** reloads the page when the page is by then older than the app the sidekick serves. When the update succeeded, the progress sheet goes when the update ends. If the sidekick was updated, the sheet "The app has been updated" then comes up with Reload (**A page that is not the app the sidekick serves**; seen on the bench 2026-11-15).

Two ways an update ends without a result from the sidekick:

- A sidekick that comes back idle with no record of the update lost power partway. The page reports that after ten seconds and does not wait on.
- After 12 minutes with no result, the sheet says to check the phone's network and reload.

While the progress or the result sheet is up, **Update** and the channel switch are not shown behind it.

### Tests

`webapp/tests/test_updates.js` tests `FwUpdates` on the host. It also reads the sidekick's sources, and fails when the sidekick can report a failure code that the page has no words for.

`webapp/tests/test_update_flow.js` loads `UpdatesUi` whole and runs its `runUpdate()` against a faked sidekick and a faked page, reading each sheet as it is drawn. It checks three things: one tap sends the one request; a start request that does not get through is asked after and sent again; and Close reloads after an install, or on a page older than the app the sidekick serves, and not otherwise.

The sheet itself and its buttons are checked only on a phone.

**In the code**

The drawing and the requests are `UpdatesUi` in `updates_ui.js` ([webapp.md](webapp.md), **Build**, The script by area). A function in the table with no module named is in that file.

| What | Where |
| --- | --- |
| The logic, and every sentence | `FwUpdates`, `webapp/app/updates.js` |
| A version as its label and commit | `FwUpdates.versionText()` |
| The **This station** line | `installedText()`, `webapp/app/updates_ui.js` |
| Noting the app the sidekick serves, and showing the sheet | `noteServedApp()`, `syncAppSheet()`, `webapp/app/page.js` |
| Whether the page is not the served app | `FwUpdates.appStale()` |
| Where every config reply is compared | `updateNetInfo()`, `webapp/app/settings_ui.js`, which both kinds of reply reach |
| The note under **Update** | `FwUpdates.offerNote()` |
| Reading the manifests | `checkFwUpdates()` |
| The station's channel | `FwUpdates.channelOf()` |
| What a manifest offers each board | `FwUpdates.offers()` |
| The plan to a channel, and a switch | `fwPlan(target)`; the `switching` of `FwUpdates.plan()` |
| Why no update is offered, or a plan not run | `unavailable` and `blocked` of `FwUpdates.plan()` |
| The first question, and ending what is in progress | `confirmRetune('Update')`, `endQueueAndTx()`, `webapp/app/op_band.js` |
| The second question, and its text | `askConfirm()`, `op_band.js`; `FwUpdates.reviewText()` |
| The notes a review shows | `FwUpdates.notesFor()` |
| The Release notes page | `UpdatesUi.loadNotes()`, `FwUpdates.allNotes()` |
| A release's day as text | `FwUpdates.dayText()` |
| What a tap does | `runUpdate()` |
| Sending the start request, and asking after it | `postFwPlan()`, `FwUpdates.startCheck()` |
| Following the update, and the steps | `followFw()`, `FwUpdates.stepRows()` |
| Whether Close reloads | `fwCloseReloads()` |
| Hiding **Update** behind a sheet | `renderFwUpdates()` |

## Settings › Help & about

Help & about holds what an operator who is not the maintainer needs to get help, and says whose work the station carries (maintainer, 2026-11-25). It is the last page in the menu's More group, beside **Diagnostics & reset**. The two stay separate pages: the counters and the reset are for when something is wrong, and this page is for what the station is.

The page's code is part of `SettingsUi` in `settings_ui.js` (**Settings**), and the functions named in this section are in that file unless another is given. The page is host-tested by `webapp/tests/test_help.js` and `tools/test_licences.py`.

### Get help

Get help is a list of rows in a menu row's shape. The two links end in ↗.

**Report a problem or suggest a feature** opens GitHub's choice of the two forms (`/issues/new/choose`). Its line says to tap the versions to copy them (**Versions**). The form's fields are not filled from the link. GitHub's web forms take them from a link, but the GitHub app on a phone, which is what opens the link, drops them (maintainer, 2026-11-25).

**Email** is `mailto:micro-ft8@kalikstein.com`, the project's address, for an operator without a GitHub account. Its body is the bug-report form's questions with the versions and the radio filled in, and the station's settings under them (**The station's settings**).

On a network where the update check found no internet, a note says these links need it, and that the versions on the page are what a report asks for.

**Share micro-FT8** shares the site, `https://micro-ft8.kalikstein.com/`, never the station's address. How it shares depends on the page's origin:

- Where the page may open the phone's share sheet, it does.
- A page on plain HTTP, which is how the sidekick serves the app, may not. There it copies the link, by selecting a text field and calling `execCommand('copy')`, the one way to copy without HTTPS. A toast then says "Link copied" with the address, since a copy shows nothing else.

The versions are copied the same way. The link carries no tracking parameters, because the site has no analytics to read them. What a shared link shows as its preview card comes from the site's Open Graph and `twitter:card` tags (`webapp/index.html`).

Sending a report through the site's Worker is not built: [release-1-0.md](../roadmap/release-1-0.md), **Open**.

### The station's settings

The station's settings go with a report in two ways. Both come from `GET /api/station.json`, which is the main board's settings file with every radio's section. The QRZ key in it is masked before it leaves the main board ([main_board.md](main_board.md), **The settings file**; [sidekick.md](sidekick.md), **Port A: the link to the main board**). The page reads the file when it opens and again for each download.

**Download station settings** saves the file as `micro-ft8-<call>-<UTC day>.json`. A `report` member is added after `app`: when the file was made, and the versions and the radio as Versions shows them. The download needs no internet, so it sits below the note about the links.

**The email** carries the settings every radio shares and the section of the radio in use, on one line, and not the other radios' sections. That keeps its link short, because a mail app cuts a link that is too long. Past `HELP_MAIL_MAX`, 6,000 characters, the body asks for the downloaded file instead, as it does when the file could not be read. The limit is a guess that is not yet measured on a phone ([TEST_PLAN.md](../TEST_PLAN.md), **Pending**). With a QMX's section alone the link was 3,005 characters (2026-12-08).

The Email row's line says the settings are filled in, since the call and grid go with them. The file cannot be attached instead: a link cannot attach a file, and the share sheet that could is not open to a page on plain HTTP.

`webapp/tests/test_help.js` tests this on the host. `webapp/tests/browser/test_help.js` downloads the file from a simulated station that runs the main board's masking, and reads the email's link: the key is in neither.

### Versions

A tap anywhere on Versions copies them, with a toast "Versions copied". The copy is one `label: value` line for each version, with the radio's last, as a report asks for them. The rows are:

- **Sidekick and app** and **Main board firmware**, labelled as **Settings › Software update** labels a version.
- **App, pushed from the bench**, while the sidekick serves a bench push, with that app's build id ([sidekick.md](sidekick.md), **The bench push**).
- **Radio firmware**, which is the QMX's `VN;` ([webapp_operate.md](webapp_operate.md), **The radio bar**), or **HL2 gateware** for an HL2.

The menu's row for the page reads the sidekick's version.

### Acknowledgements

Acknowledgements is a short paragraph for each project the README credits, worded as the README words it, and for the map's Natural Earth and the name's Inter.

### Licences

Licences is a page under Help & about, marked by `data-parent`, and its Back reads **‹ Help & about**. micro-FT8's MIT licence is the page's first line, not a row. The page has one row for each project that either firmware image links or the app carries. The row says whose the project is, its licence, and which images hold it. A tap opens the licence's text. The text's line breaks are rewrapped to the phone, while the break of a paragraph or of a list item is kept.

The list is `webapp/app/licences.json`. The page reads it when it first opens, so the app's first load does not carry it.

`tools/licences.py` writes the list from the linker maps of both images and their bootloaders:

- Each project claims libraries by name.
- ESP-IDF claims every library from its tree.
- Mini-FT8 claims every library built from this repository's components. They grew from its code, and its licence file, `tools/Mini-FT8-LICENSE.txt`, is the notice they carry.
- Each text comes from the file its project ships, and is carried once however many projects share it.

After each firmware build, `tools/check.sh` and CI run `tools/licences.py --check` on its maps. The check fails on a linked library that no project claims, so a dependency cannot arrive uncredited. A change of the list is a run of `tools/licences.py` with both images built.

Mbed TLS is offered as Apache-2.0 or GPL-2.0-or-later, and is taken under Apache-2.0.

**In the code**

| What | Where |
| --- | --- |
| The email's link and body | `helpEmail()`, `webapp/app/settings_ui.js` |
| The no-internet note | `renderSettingsMenu()` |
| The share sheet, or a copy | `shareMethod()` |
| Reading the settings file | `loadHelpSettings()` |
| The download's file name | `settingsFileName()` |
| The `report` member | `settingsReport()` |
| The settings the email carries | `emailSettings()`, `HELP_MAIL_MAX` |
| The versions as a report's lines, and copying them | `versionLines()`, `copyVersions()` |
| The pushed app's build id | `FwUpdates.pushedApp()`, `webapp/app/updates.js` |
| Rewrapping a licence's text | `reflowLicence()` |

## Fields

Every text field in the app follows one rule (maintainer, 2026-11-16), and `webapp/tests/test_fields.js` fails on a field that does not. The rule has four parts. The selecting is done by `webapp/app/fields.js`, which every page with a field loads.

### Numbers

**A number is `type=text` with a numeric keypad from `inputmode`, never `type=number`.** The `inputmode` is `numeric`, or `decimal` where a point is allowed.

`type=number` is avoided for five reasons: it has accessibility problems; it gives no feedback on a character it drops; it suits only values stepped up and down; it changes under a mouse wheel; and it exposes no selection to script, which select-all needs. The GOV.UK Design System dropped it for these reasons.

The field's handler checks the text itself, that it is a plain number and within its range, and says what the field takes. `radioSettingRefusal()` and the drawer's frequency field do this.

### Every text input says what a tap does

Every text input carries `data-select`, with one of two kinds of value:

| Value | What a tap does | Used for |
| --- | --- | --- |
| `all` | Selects the whole value, so the first key typed replaces it | A number, and a short code replaced whole: frequency, offset, Min TX delay, Tune power, Max. PA voltage, call, grid, the CQ's modifier |
| `off:<why>`, the reason in one word | Leaves the caret where the tap put it | Prose edited in place (`off:prose`, the comment), a field that starts empty (`off:empty`), a secret (`off:secret`), a name (`off:name`) |

A second tap on a focused field places the caret either way.

### How a tap selects

iOS Safari ignores `select()` from a focus handler and puts the caret at the end (WebKit bug 193040). The selection is therefore set again just after the tap, from focus and from click. On a desktop, the first `mouseup` is cancelled so that it does not clear the selection.

This was checked in Chrome, by mouse and by touch (2026-11-16). On an iPhone it is a field check. If iOS will not hold the selection, the fallback is a field that empties on a tap and shows its value as a placeholder until something is typed.

### A refused value says why, in words

A refusal reads, for example, "Tune power: 0 to 99". Settings resets the field to what the station holds. The SWR sweep keeps a refused value, marked, so that **Run** refuses it and does not sweep at the old one.

## QRZ sync

The QSOs tab's **QRZ logbook** row compares the station's log with the operator's logbook at QRZ, and sends what QRZ lacks on a tap. Which QSOs have gone to QRZ is recorded on the station: each record QRZ holds is marked on the main board, so every browser reads the same answer from the station alone.

The code is in two parts. The sync's logic, called the core in this section, is `qrz_sync_core.js`. It has no page in it, so `webapp/tests/test_qrz_sync_core.js` runs it under node. What the operator sees is `qrz_ui.js` (`QrzUi`; [webapp.md](webapp.md), **Build**, The script by area): the row, the key, the switch and the calls a run makes.

Three words recur in this section. A **run** is one pass of the sync. A **look** is a run that sends nothing and only works out how the two logs compare. The **relay** is a route on the project's site that passes the app's calls on to QRZ ([system.md](system.md), **Third-party services**).

### The row

The row sits above the list (`#qrzRow`) and has the shape of a Settings menu row. It is three buttons side by side (`#qrzLine`):

- **The row.** It says how things stand. A tap leads somewhere only when the fix is there, which is the key or pairing; otherwise a tap does nothing and the row is `aria-disabled`. It needs no other tap, because the app looks without being asked and the gear beside the row goes to Settings (maintainer, 2026-11-26).
- **Send**, shown when there is something to send. It is a text action like **Download ADI**, not a filled button, because sending is mostly automatic and a manual send is the exception (maintainer, 2026-11-20).
- **The gear** (`#qrzGear`), shown once a key is set. It is the CQ row's gear, and it opens Settings › Station at the key and the switch without focusing the field, so no keyboard opens. It is the third of the shortcuts that the opening of [webapp.md](webapp.md), **Screens**, allows.

One pure function, `qrzRowModel()`, decides what the row reads, and `webapp/tests/test_qrz_row.js` tests it under node.

| The row reads | When | A tap on the row |
| --- | --- | --- |
| **Not set up** | No key is set | Opens the key on Settings |
| **Pair this browser to reach QRZ** | This browser is not paired, so it cannot read the key (**The key**) | Opens Pairing |
| **Checking…** | A look is under way | Nothing |
| **Up to date** | QRZ lacks nothing | Nothing |
| **Up to date · sends as you log** | The same, with **Send new QSOs to QRZ** on | Nothing |
| **1 QSO waiting · sends at 9:08** | The switch is on, and QSOs logged since the last run are waiting out the gap between runs | Nothing |
| **55 to send**, with **Send** | QRZ lacks that many QSOs | Nothing |
| **Sending 55…** | A send is under way | Nothing |
| **QRZ refused the key**, in amber | QRZ does not accept the key | Opens the key on Settings |
| **Cannot reach QRZ**, in amber | The relay or QRZ did not answer | Nothing |
| **No reply from the station**, in amber | The station did not answer | Nothing |
| **Try again in 4 min**, in amber | The call budget is spent (**The call budget**) | Nothing |
| QRZ's reason, in amber | QRZ refused the request | Nothing |

Three more rules complete the table:

- The waiting row shows no **Send**, because those QSOs go automatically at the time it names. The row therefore never reads up to date while a QSO waits, a fault found on the bench (2026-11-20).
- A key for another callsign's logbook says whose logbook it is.
- A QSO that QRZ refuses is a toast with QRZ's reason, and it stays counted.

### When a look is made

The app looks without being asked, and sends only on a tap (maintainer, 2026-11-19). A send is a write to the operator's logbook that the app cannot take back, and the first send carries the station's whole history.

A look is made when the QSOs tab opens, and 6 s after a QSO is logged while that tab shows.

A look reads the station first. When the station holds nothing unsent under the logbook's call, the row reads **Up to date** with no call to QRZ. That is true on any browser, paired or not (`webapp/tests/browser/test_qrz_marks.js`). Otherwise the look goes to QRZ, inside the call budget. The first such look after a key is typed or the page loads does not wait out the budget's gap between runs.

### Send new QSOs to QRZ

The switch (`#qrzLive`) is under the key on Settings › Station, and is off until turned on. With it on, the app sends automatically **the QSOs logged from the day it was turned on, and only those.** The day is kept on the station with the key, so turning the switch on never sends what was logged before. Those older QSOs show their count on the row and wait for **Send**. A new key starts with the switch off.

With the switch on, a run is made after each QSO is logged, after the same delay as a look and whichever tab shows. A run is also made when the QSOs tab opens. It is the same run as any other, with the core told the day as `sendFrom`, so it reads QRZ before it writes. A QSO logged inside the gap between runs goes with the run made when the gap ends.

The switch has three limits:

- **Nothing is sent with the page closed or the phone locked.** The browser does the sync, and the next run catches up.
- **Every paired browser with the app open runs the sync,** because the switch is on the station. Two browsers running at once are left alone. Each reads QRZ before it writes, and QRZ refuses an insert of a QSO it already holds (`duplicate`; [system.md](system.md), **Third-party services**). A race therefore costs a refused insert, not a second record, and the next run matches that QSO.
- **A problem while nobody is looking at the row** puts a dot on the QSOs tab (`#tabQrz`), and shows no toast.

Other loggers send each QSO as it is logged behind such a switch (DXLab, Log4OM).

### A run asked for during another

A run reads the log and the station's settings when it starts, so three cases need care:

- **A QSO logged while a run is under way** gets another run after it, because the run under way read the log before the QSO was there.
- **A run asked for while one is under way** is made, as asked, when that one ends (`qrz.queued`). The request is a tap on **Send**, the switch turned on, or a new key, and the run under way may have read the station's settings before they changed. CI showed the fault on 2026-11-22: opening the QSOs tab just after turning the switch on started a look that saw the switch off, and the run the switch asked for was dropped.
- **A phone that slept** runs its check after a logged QSO late. That QSO is not counted as waiting when a run since then has read the log. `qrzQsoSeen()` decides it from the station's time on the transmission that logged the QSO, allowing 10 s for the two clocks to differ. The bench case was "1 QSO waiting" for a QSO sent 15 minutes before (2026-11-20).

### The key

The QRZ logbook key is typed on **Settings › Station**, under QSOs (`#qrzKey`). It is kept on the station as `qrz_key`, beside `qrz_book` and `qrz_live` (**Settings that live on the station**), so it is typed once for every phone at every address.

- **The field shows the key masked,** as the open config read carries it (**The QRZ key is a secret on an open read**). A change that leaves the text as it was is no change.
- **A run reads the whole key once.** It reads `GET /api/qrz_key` with the pairing token, once per key, and holds the key in the page only. A browser that is not paired therefore has nothing to send QRZ, and the row reads **Pair this browser to reach QRZ**.
- **A key set or cleared on another phone** shows at the next config read. It does not reach the field while a key typed here is being checked and saved (`qrzKeyBusy`), because a reply from before that key would wipe it.
- **A changed key is checked.** The app asks QRZ what logbook the key opens and says so under the field: "KB2SLO logbook · 1,310 QSOs", or **QRZ refused this key**. The logbook's callsign is kept with the key, which saves a call on every run.

The sentence under the field says where the key goes: "Kept on the station, and shown here with all but its last four characters hidden. It goes to QRZ through micro-ft8.kalikstein.com, which does not keep it." ([system.md](system.md), **Third-party services**).

### What a run does

**QRZ is read before anything is written to it.** An insert there cannot be taken back by the app, and QRZ's duplicate check is not documented, so a QSO goes up only when none of QRZ's records matches it. The core's `run()` takes these steps:

1. **Read the station.** The run reads the station's own records that QRZ lacks, with `GET /api/log/entries?unsent=1`, newest first. Each page is asked from the last row of the one before, with `before=<date>.<HHMM>.<id>`, until a page comes back empty, since a page can come back short with more to follow. This read is separate from the paging of the QSOs list.
2. **Ask whose logbook the key opens.** The run asks QRZ for the logbook's status, which names its callsign. It skips the call when the callsign is already kept with the key.
3. **Pull QRZ's records** for the days those rows cover, through the relay.
4. **Match** the station's rows against QRZ's records.
5. **Mark** on the station each QSO that QRZ already holds.
6. **Send** what is left, in batches of 10, marking each batch on the station before the next goes. A look stops before this step.

The run also asks for one row of the station's own records (`own=1`), for the `total` that the reply carries. From it the run knows how many records the station already marks as at QRZ (`atQrz`). That count tells a key for another callsign's logbook from a station that has a few QSOs under another call.

A batch is that small because QRZ takes one QSO a call and the relay's free plan limits the CPU time of a request (**Measured**). An hour's allowance of calls then sends about 280 QSOs, and a larger backlog goes up over the next runs.

A run cut short between QRZ taking a QSO and the station marking it is put right by the next run, which matches that QSO.

### A match, and the days asked for

A station's QSO and a QRZ record match when they have the same call, band and mode, compared without regard to case, and times within 30 minutes. The nearest pair is taken first, and each record is used once. QRZ keeps time to the minute, and a record entered there by hand may be some minutes off; LoTW matches within the same window.

Two kinds of QSO are neither matched nor sent:

- A QSO logged under a callsign that is not the logbook's, since at QRZ that is another logbook.
- A QSO dated before 2000, which was logged with the clock unset.

The days asked of QRZ run from the day before the first usable QSO to the day after the last. A record a few minutes off across midnight is then found.

### What a run learns is written back

A run sets fields on the station's record for every QSO it finds at QRZ or puts there:

| The QSO | Fields set on its record |
| --- | --- |
| QRZ already held it | `APP_QRZLOG_LOGID`, and QRZ's confirmation when QRZ gave one: `APP_QRZLOG_STATUS` and `APP_QRZLOG_QSLDATE` |
| QRZ took it in this run | The ID that QRZ gave it |
| QRZ refused it as a duplicate | No ID, because QRZ holds the QSO but names no ID for it |
| Each of the three | `QRZCOM_QSO_UPLOAD_STATUS` Y and `QRZCOM_QSO_UPLOAD_DATE` |

The write is `PATCH /api/log/entries?id=N`, with the pairing token ([sidekick.md](sidekick.md), **Port A**). The store counts a record as sent when it has the ID or the upload mark ([logging.md](logging.md), **The store on the main board**).

A mark that the station does not take stops the run, and the next run matches that QSO again.

A confirmation that reaches QRZ after a QSO is marked is not read again by a run. **Import from QRZ** brings it.

### The call budget

The app spends relay calls deliberately, because the relay is the project's and its free plan has a daily limit ([system.md](system.md), **Third-party services**):

- A run that the app starts without being asked waits 5 minutes after the last run.
- Any run waits after a failure: 1 minute, doubling to an hour.
- An hour sees at most 30 calls.

A run stops at its allowance instead of going over it.

### Import from QRZ

The button (`#qrzImport`) is on **Settings › Station**, under the switch. It brings the logbook's QSOs into the station's log on a tap, never automatically, so relay calls are spent only when asked (maintainer, 2026-11-27). Run again later, it brings what is new and any confirmation since. Its logic is `qrz_import_core.js`, which `webapp/tests/test_qrz_import_core.js` runs under node and `webapp/tests/browser/test_qrz_import.js` runs in a browser.

An import takes four steps:

1. It runs a look. Each of the station's own QSOs that QRZ holds then carries QRZ's ID, so the import updates that record and does not add it a second time.
2. It reads the whole logbook, from 1980 to tomorrow, 250 records a relay call.
3. It sends the records to `POST /api/log/import`.
4. It reads the QSOs list again.

**Only FT8 and FT4 come in** (maintainer, 2026-11-27). A record comes in when its `mode` is FT8, or FT4 in either form QRZ writes: FT4 as a mode, or MFSK with `SUBMODE` FT4. FT4 is stored as MFSK with `SUBMODE` FT4, as the station logs the QSOs it makes. A record of any other mode is counted and left out. So is a record with no date, which has no place in the list.

**What is kept of a record** is its call, date, time, band, mode, frequency, `station_callsign`, grid, reports, QRZ's ID and confirmation, `dxcc`, `cont`, `state`, `cnty`, `cqz` and `ituz`. A missing time, band or frequency is left a gap. **The other operator's name, address and email are never kept:** the station holds no personal data about anyone but its operator, and the callsign card's QRZ.com link has them (maintainer, 2026-11-27).

**A record travels in slices.** A slice is at most 254 bytes, and each names QRZ's ID; the first carries the call. A record is about two slices. The slices go in requests of at most 3,000 bytes, and the sidekick hands them to the main board one at a time.

**On the station,** one of the station's own QSOs takes only QRZ's ID, its confirmation, its region and a grid it lacks ([logging.md](logging.md), **The store on the main board**). Any other record comes in marked imported.

**The line under the button** counts the result: "1,512 imported · 40 not FT8 or FT4 · 3 had no date", or says why the import stopped. A record that the station refused is a toast, and the next import sends that record whole again.

### Measured

| When | What | Result |
| --- | --- | --- |
| 2026-11-19 | From a workstation, with the Worker's code run there as the relay: 147 QSOs on the station | 84 of them at QRZ and matched to the minute, 63 to send, in 2 relay calls |
| 2026-11-19 | A run over two day files, after that | Sent 8 QSOs in 3 calls; the next look found 92 at QRZ and 55 to send |
| 2026-11-20 | One insert batch of 50 QSOs | 20.7 ms of the relay's CPU, against the free plan's 10 ms a request |

On 2026-11-19 the page was also run in a headless browser against the same station and logbook, up to the count and **Send**. Its automatic sending was run with the inserts answered by a stand-in.

**In the code**

| What | Where |
| --- | --- |
| What the row reads, and what a tap on it does | `qrzRowModel()`, `webapp/app/qrz_ui.js` |
| The row's three buttons, and the dot on the QSOs tab | `#qrzLine`, `#qrzRow`, `#qrzGear`, `#tabQrz`, `webapp/app/app.html` |
| A run asked for during another | `qrz.queued`, `qrz_ui.js` |
| Whether a run has read a QSO that the page saw late | `qrzQsoSeen()`, `qrz_ui.js` |
| The key's field, the switch and the import button | `#qrzKey`, `#qrzLive`, `#qrzImport`, `app.html` |
| Reading the whole key | `qrzKeyWhole()`, `qrz_ui.js` |
| A key changed on another phone | `qrzConfigChanged()`, `qrzKeyBusy`, `qrz_ui.js` |
| A run's steps | `run()`, `webapp/app/qrz_sync_core.js` |
| Reading the station's unsent records | `qrzReadRows()`, `qrz_ui.js` |
| The cursor a page is asked from | `logCursorOf()`, `webapp/app/log_ui.js` |
| A match | `match()`, `qrz_sync_core.js` |
| The days asked of QRZ | `range()`, `qrz_sync_core.js` |
| The fields written back | `markFields()`, `qrz_sync_core.js` |
| Writing them to the station | `qrzMark()`, `qrz_ui.js` |
| The call budget | `mayRun()`, `noteRun()`, `callsLeft()`, `qrz_sync_core.js` |
| An import | `qrzImport()`, `qrz_ui.js`; `webapp/app/qrz_import_core.js` |
| Cutting a record into slices, and slices into requests | `slices()`, `batches()`, `qrz_import_core.js` |
| What an import sets on one of the station's own QSOs | `qso_log_store_import()`, `components/qso_log/qso_log_store.cpp` |

## Spotting

The switch **Report what this station hears** sends a spot of each station the station decodes to pskreporter.info, under the station's call and grid, as WSJT-X does. The switch (`#pskr_report`) is on Settings › Station under PSKReporter, is off until turned on, and is kept on the station as `pskr_report`. Turning it on is the operator's consent to publishing those spots, so its text says what it does and nothing more.

The work is split between the page and the site. On the page, `pskr_report_core.js` holds the spots a page has seen and decides when to post them; `webapp/tests/test_pskr_report_core.js` runs it under node. The site's `/pskr/report` route checks the spots, decides which of them go, and sends those to PSKReporter ([system.md](system.md), **Third-party services**).

### A spot

A spot is made from one decode. It holds:

- the call of the decode's sender;
- the sender's locator, when the message ends in one (RR73 is a sign-off, never a locator);
- the frequency in Hz, which is the dial plus the audio offset;
- the SNR;
- the mode, FT8 or FT4, taken from the length of the decode's slot;
- the decode's time.

A decode with no time, because the main board's clock is unset, makes no spot. Neither does a decode with no dial.

A page holds one spot for each sender, the latest. It drops any spot older than 55 minutes, because PSKReporter drops a report past about an hour.

### When a page posts

**Every page open on the station posts what it saw,** and the route makes their posts one report. The route's reply tells a page what to do next:

| The route's reply | What the page does |
| --- | --- |
| The spots went | Drops them, and posts again when the route says the station's next message may go (`retry_in`) |
| Nothing went, because every spot had been reported within the hour | Drops them. The route names no wait, so the page waits one window before it posts again, as after a send |
| The post was too soon | Keeps its spots and posts them when the route says |
| The spots were refused, or lost on the way to PSKReporter | Drops them |
| No reply from the site | Keeps its spots and backs off: 1 minute, doubling to 15 |

Around those replies, the timing is:

- A page posts within 30 s of its first spot.
- It adds up to 20 s to each wait the route names.
- It never posts twice within a minute.
- A post gives up after 15 s. That is the case of no internet, or of a route that goes nowhere.

The station's window is five minutes. Because a post that was too soon keeps its spots, a spot waits at most one window, whichever page saw it, and a station decoded by two pages is reported once. Because a page with nothing new waits a whole window, a band whose senders were all reported costs no more requests than a band where some are new.

While the browser says it is offline (`navigator.onLine`), a page makes no attempt at all, and it posts as soon as the browser is back. On the sidekick's own network the browser counts as online with no internet behind it. There the back-off is what keeps attempts to about four an hour.

### No internet costs the station nothing

A failed post is silent (maintainer, 2026-11-23). A post goes from the browser to the site, never through the sidekick or the main board, and nothing waits on it. It runs beside the station's poll and to another host, so a hung post holds up no read of the station. No toast or banner says that a post failed; only the line under the switch does.

A page posts at most 200 spots, the newest. With the age limit on what it holds, that bounds what hours offline can cost it.

### A page that sleeps or closes

A page that sleeps or closes reports nothing while it does. What a closed page held is lost, because nothing is kept on the station or in the browser's storage (maintainer, 2026-11-23). A page that wakes posts what it holds, less anything past the age limit. A station with no page open is not spotted.

### The line under the switch

This line (`#pskrReportLine`) says how the last post went. It reads one of:

- how many spots were sent, and how long ago;
- up to date;
- waiting for the next report;
- not sent, because the phone is offline;
- not sent, because the site did not answer;
- PSKReporter is not answering;
- the station needs its call and grid.

**In the code**

| What | Where |
| --- | --- |
| The switch and the line under it | `#pskr_report`, `#pskrReportLine`, `webapp/app/app.html` |
| A decode as a spot | `spotOf()`, `webapp/app/pskr_report_core.js` |
| The call of a decode's sender | `extractSenderCall()`, `webapp/app/op_cues.js` |
| What the line under the switch says | `statusLine()`, `pskr_report_core.js` |

## Home Screen

The operator adds the app to a phone's Home Screen from its local address, `http://micro-ft8.local/app.html`, or `192.168.4.1` on the sidekick's own network. It is never added from the HTTPS site, which serves no app ([sidekick.md](sidekick.md), **Web root**). The local origin is not secure ([webapp.md](webapp.md), **A non-secure origin**), so the app has no offline cache and no install prompt: iOS has no API for a prompt, and Android's needs HTTPS.

This section covers what a launch from the Home Screen does have. A script in the head of `app.html` recognises such a launch and marks the page with the class `standalone`, which the header and the loading screen depend on (**The header**, **The loading screen**).

### Full screen, with an icon and a name

Three tags in `app.html`'s head give the app its full screen, its name and its icon:

| Tag | What it gives |
| --- | --- |
| `apple-mobile-web-app-capable`, and `mobile-web-app-capable` | Full screen |
| `apple-mobile-web-app-title` | The name, **micro-FT8**, lowercase like the wordmark |
| `apple-touch-icon` | The icon, `icon-180.png` |

The icon is the wordmark, "micro" over "FT8", in white on `--accent`. A script, `webapp/tools/make_icon.mjs`, renders it in a headless browser from the `.wordmark` rules in `app.html` and from `wordmark.css`, so the icon and the header cannot drift apart. The PNG is committed, and Playwright's Chromium is needed only to regenerate it.

### Every page of the app stays full screen

The app's web manifest is `homescreen.json`, which `app.html` links. It is not `manifest.json`, which is the bundle's asset list. The manifest's `scope` is the app's whole folder, so the pages that Tools opens, Listen and the SWR sweep, open full screen as the app does.

The manifest is needed because the head's tags are not enough. Pinned from the tags alone, an iPhone took only `app.html` for the app, and showed Listen and the SWR sweep in a browser sheet with a close button over them (iPhone, maintainer, 2026-12-24).

Each of those two pages has a top row: the way back, the page's name, and its start and stop. The row is stuck to the top in the page's colour, with the status bar's inset inside it, as the app's header is (**The header**) and for the same reason. Where the page scrolled under the status bar, iOS blurred the row (iPhone, maintainer, 2026-12-24).

iOS reads the manifest when the app is added to the Home Screen. An icon that was added without the manifest is therefore removed and added again, and the app is then paired again.

**Unproven:** whether iOS reads a manifest from an origin that is not secure has not been seen on a phone (TEST_PLAN **Pending**).

### Clear of the status bar and the home indicator

Full screen, the page reaches the screen's edges, so it must keep clear of the status bar at the top and the home indicator at the bottom. The viewport asks for `viewport-fit=cover`, without which iOS reports every safe-area inset as 0, and the edges pad by `env(safe-area-inset-*)`.

The viewport asks for `cover` only on a launch from the Home Screen. The head script adds it when `navigator.standalone` is true or `display-mode: standalone` matches. In a Safari tab, `cover` runs the page under Safari's floating toolbar, and the tab bar padded itself by the whole toolbar (2026-11-22).

The insets pad three things:

- the top row (`.wrap`);
- the tab bar, so that its labels sit above the home indicator;
- the dock's sides.

The tab bar's padded height is measured into `--tabbar-h`, which the page column, the dock and the toast follow. In a browser tab, on Android and on an iPhone with a home button the insets are 0 and nothing moves.

On a launch from the Home Screen, iOS also blurs a band that reaches a little below the status bar, which softened the slot bar's text. The header fills that band. The wordmark sits 8 px below the inset (`--standalone-top`).

The need for the insets was found on the first Home Screen launch, 2026-11-22: the tab bar's labels sat under the home indicator.

### The header

A launch from the Home Screen, and only that, shows a header (maintainer, 2026-11-22). A browser tab has no header, as decided 2026-10-25.

The header is the wordmark, **micro-FT8**, with "micro-" in the text colour and "FT8" in `--accent`. It shows on every tab, above the slot bar and lined up with it (`#appHead`).

The header is sticky at the top, in the page's background colour. As ordinary content under the status bar, iOS blurred it; as a sticky bar, its colour is carried up under the status bar and it reads sharp (iPhone, maintainer, 2026-11-22). The header takes the top inset, so the column below it keeps the top padding it has in a browser.

The wordmark is real text, in Inter Display at two weights, from `wordmark.css`. A script, `webapp/tools/make_wordmark.py`, cuts Inter 4.1 down to the wordmark's nine letters and embeds them, about 4 KB a weight. The release it cuts from is pinned by SHA-256. The font is embedded because the sidekick often has no internet to fetch a font from, and an embedded font also needs no font file type served by the sidekick. Inter is under the SIL Open Font License (`webapp/tools/Inter-LICENSE.txt`).

### The loading screen

A launch from the Home Screen, and only that, shows a loading screen (maintainer, 2026-11-28). A browser tab has the browser's progress bar and no loading screen.

iOS reloads a Home Screen app that it has put away in the background. With no offline cache, the page then comes from the sidekick again. Its scripts and data come from the browser's copy when the browser holds one ([webapp.md](webapp.md), **Build**, **A browser keeps what the page asks for by its content**). Without a loading screen, the screen is blank white until the scripts have arrived and run.

The loading screen is `#bootSplash`, the first thing in the body. It covers the page with the wordmark, which pulses unless the system's reduce-motion setting is on. It goes when the last line of the main script calls `bootDone()`. If that has not happened in 8 s (`BOOT_SLOW_MS`), the screen reads "Taking longer than usual." over **Retry**, which reloads the page.

The loading screen is in the operator's theme. Before anything paints, the head script applies the chosen theme as `data-theme`, as `applyTheme()` does.

The loading screen shows only once the page's first bytes have arrived. A phone that is rejoining the network, or a sidekick that is not answering, shows iOS's white screen until then, and nothing in the page can change that.

`webapp/tests/browser/test_boot_splash.js` tests the loading screen.

### The one-time hint

On an iPhone in a Safari tab, where `navigator.standalone` is false, the app shows a toast for 20 s: "Add to Home Screen: tap Share, then Add to Home Screen." The toast's **Got it** keeps it from coming back on that phone, recorded in `localStorage`. Left to time out, the toast shows again at the next load.

### Pairing again

On iOS the Home Screen app keeps storage apart from Safari's. The app is therefore paired once more, with a press of the sidekick's button, the first time it opens from the Home Screen.

**In the code**

| What | Where |
| --- | --- |
| The head's tags, and the head script that adds `cover`, marks the page `standalone` and applies the theme | `webapp/app/app.html` |
| The icon, and the script that renders it | `webapp/app/icon-180.png`; `webapp/tools/make_icon.mjs` |
| The web manifest | `webapp/app/homescreen.json` |
| Measuring the padded tab bar into `--tabbar-h` | `layoutDock()`, `webapp/app/page.js` |
| The header | `#appHead`, `app.html` |
| The wordmark's font, and the script that cuts it | `webapp/app/wordmark.css`; `webapp/tools/make_wordmark.py` |
| The loading screen | `#bootSplash`, `bootDone()`, `BOOT_SLOW_MS`, `app.html` |
| The theme rule that the head script follows | `applyTheme()`, `page.js` |
| Whether the hint is due | `homeScreenHintDue()`, `page.js`; `webapp/tests/test_home_hint.js` |
