# System architecture: the phone is the UI, the sidekick is a peripheral

micro-FT8 is a headless FT8 and FT4 station: two small boards beside a radio, with a phone's browser as the only screen. This document covers how the boards, the phone and the internet divide the work, who may key the transmitter, and which outside services the station uses. Each area has a doc with the detail: [sidekick.md](sidekick.md), [webapp.md](webapp.md) and the five files it links, [site.md](site.md), [radio.md](radio.md), [hl2.md](hl2.md), [autoseq.md](autoseq.md), [decode.md](decode.md), [ft8_lib.md](ft8_lib.md), [main_board.md](main_board.md), [memory.md](memory.md), [time.md](time.md), [logging.md](logging.md), [updates.md](updates.md), [listen.md](listen.md).

Three ideas organise this area:

1. **The station operates with no internet.** A summit has no cell service and no router, so everything needed to operate runs between the phone and the two boards alone.
2. **The browser is the internet device.** The phone reaches every outside service. The sidekick never speaks TLS, and the only thing it fetches is firmware.
3. **Changing the station takes a token; reading it does not.** A request that can key the transmitter or change a setting carries a pairing token, while decodes, status and the log are open to anyone on the network.

This document also holds the glossary for all the architecture docs, in the **Terms** section below.

The flow, end to end: the operator opens the web app in a phone's browser. The app sends control requests to the sidekick over the local network, and the sidekick passes each to the main board as framed messages over Port A. The main board drives the radio, a QMX over USB or an HL2 over Ethernet. Decodes, status and the log come back the same way, and none of this needs the internet. When the phone is online, the app also fetches extras from outside services, directly or through a route on our Worker. For an update, the app reads the release manifests over TLS, and the sidekick downloads the image over plain HTTP and checks its SHA-256.

```mermaid
flowchart TB
    subgraph net["Internet"]
        host["Release host<br/>micro-ft8.kalikstein.com<br/>firmware · manifests"]
        third["QRZ · solar.w5mmw.net · POTA · SOTA<br/>called directly, CORS open"]
        worker["Worker routes<br/>for sources without CORS"]
    end
    subgraph phone["Phone or computer"]
        app["micro-FT8 web app<br/>served by the sidekick, runs here"]
    end
    subgraph sk["Sidekick — no TLS, no CA bundle"]
        http["HTTP server<br/>control API, pairing token"]
        web["Firmware image<br/>the web app and the setup pages,<br/>the only served origin"]
    end
    subgraph main["Main board — P4"]
        radio["Decode · TX · autoseq · log"]
        qmx["Radio<br/>QMX over USB host · HL2 over Ethernet"]
    end
    host -. "manifests over TLS<br/>this hop authenticates the hashes" .-> app
    third -. "enrichment, when online" .-> app
    worker -. "enrichment, when online" .-> app
    app -- "control · works offline" --> http
    host -. "firmware image, plain HTTP<br/>SHA-256 checked · updates only" .-> http
    web --> http
    http -- "framed protocol over Port A" --> radio
    radio --> qmx
```

Dashed edges need internet; solid edges work without it. The sidekick serves the web app and its setup pages from its firmware image, which is the only origin the app is served from. The services the app calls directly are the ones that allow a cross-origin call, and the TLS fetch of the manifests is the hop that authenticates an image's hash.

## Terms

These are the terms the architecture docs share. Each links to the doc that owns it.

### The boards and the network

- The **station** is the radio, the main board and the sidekick together, on the air under the operator's call; the web app is its UI.
- The **operator** is the person running the station, who holds the licence and answers for what it transmits.
- The **main board**, also called **the P4**, is an ESP32-P4 board with no screen or keyboard. It drives the radio, decodes, transmits, runs autoseq and keeps the log ([main_board.md](main_board.md)).
- The **sidekick** is an M5Stack AtomS3 Lite, an ESP32-S3 board. It provides WiFi and an HTTP server, serves the web app, and relays between the browser and the main board ([sidekick.md](sidekick.md)).
- The **web app** is the station's only UI: pages that the sidekick serves and the phone's browser runs. Its tabs are **Operate**, **QSOs**, **Map**, **Tools** and **Settings** ([webapp.md](webapp.md)).
- **Port A** is the link between the two boards: framed messages over a serial line on a Grove cable ([sidekick.md](sidekick.md), **Port A: the link to the main board**).
- The **pairing token** is the secret a browser must send with any request that changes the station (**Who may key the transmitter**, below).
- **AP mode** and **station mode** are the sidekick's two WiFi modes. In AP mode it runs an access point that the phone joins. In station mode it joins an existing network, such as home WiFi or the phone's hotspot; "station" there is the WiFi term, not the radio station ([sidekick.md](sidekick.md), **The access point**).
- **PSRAM** is external RAM beside a chip's internal RAM. The P4 has 32 MB of it and the sidekick has none ([memory.md](memory.md)).
- The **release host** is `micro-ft8.kalikstein.com`, the project's site, which also serves firmware images and the manifests that list them ([updates.md](updates.md)).
- **The Worker** is the script on the release host, a Cloudflare Worker. It runs only for firmware downloads and for the routes that relay to services a browser cannot call directly ([site.md](site.md), **Serving the site**).
- The **bench push** installs the web app alone on a sidekick from a workstation ([sidekick.md](sidekick.md), **The bench push**).

### On the air

- **FT8** and **FT4** are the two digital modes the station works. Each transmission is one short, fixed-format message, sent as shifting tones that a decoder recovers from signals too weak to hear. FT4 is the faster of the two ([decode.md](decode.md), **FT4**).
- A **slot** is one transmit or receive period: 15 s in FT8 and 7.5 s in FT4, starting on UTC boundaries. The two stations of a QSO transmit in alternate slots ([autoseq.md](autoseq.md), **The slot cycle**; [time.md](time.md)).
- A **call**, or callsign, is the identifier a licensing authority issues a station, such as `K1ABC`. A **grid** is a Maidenhead locator, a short code for a rectangle of the Earth, such as `FN42`. The station's call and grid are settings ([webapp_settings.md](webapp_settings.md), **Settings › Station**).
- A **CQ** is a general call that invites any station to answer, such as `CQ K1ABC FN42`.
- A **QSO** is one completed two-way contact. In these modes it is a fixed exchange: a call with the grid, a report each way, and a sign-off ([autoseq.md](autoseq.md), **States and messages**).
- A **report** is the signal report the two stations exchange: the signal-to-noise ratio each measured for the other, in whole dB on WSJT-X's scale ([decode.md](decode.md), **SNR**).
- A **decode** is one message the decoder recovered from a slot, with its time, its SNR and its audio offset ([decode.md](decode.md)).
- A **band** is a range of frequencies that amateurs may use, named by its wavelength: 20 m is around 14 MHz. Each band has a standard dial for FT8 and another for FT4.
- The **dial** is the radio frequency that a signal's audio offset counts from, such as 14.074 MHz for FT8 on 20 m.
- A signal's **audio offset** is its distance above the dial in Hz: a signal at 1,200 Hz on that dial is on the air at 14.0752 MHz. The **TX offset** is the audio offset the station transmits on ([autoseq.md](autoseq.md), **TX offset**).
- A **channel** is a dial and a mode, such as FT8 at its standard dial on 20 m. The station can listen to several at once, and a QSO stays on the channel it began on ([autoseq.md](autoseq.md), **The queue**; [decode.md](decode.md), **Channels**).
- **Autoseq** is the sequencer on the main board. It decides what the station transmits in each slot ([autoseq.md](autoseq.md)).
- The **queue** is autoseq's ordered list of the QSOs in progress and the CQ, of which only the first entry transmits ([autoseq.md](autoseq.md), **The queue**).

### Radios

- The **QMX** is a small transceiver from QRP Labs; the QMX+ is driven the same way. The main board is its USB host, and one cable carries received I/Q samples in and CAT commands out ([radio.md](radio.md)).
- The **HL2** is the Hermes-Lite 2, a software-defined transceiver. The main board drives it over a private Ethernet cable ([hl2.md](hl2.md)).
- **CAT** is the text command protocol a computer uses to control a radio: `FA` sets the frequency, and `TX;` keys the transmitter ([radio.md](radio.md)).
- **PTT** (push to talk) is the signal that keys a transmitter. A radio's PTT outputs pass it on to an external amplifier ([radio.md](radio.md), **Setting the PTT outputs**).
- **SWR** (standing wave ratio) measures how well the antenna matches the transmitter. A high SWR means power is reflected back, and a radio protects itself against it ([radio.md](radio.md), **SWR protection trips on a QMX**).

### Logs, awards and online services

- **ADIF** is the text format that loggers and award sites exchange: a record is a run of `<tag:length>value` fields ending in `<eor>` ([logging.md](logging.md)).
- **POTA** (Parks on the Air) and **SOTA** (Summits on the Air) are award programmes. An operator **activates** a park or a summit by making QSOs from it, and that outing is an **activation**.
- A **reference** names the park or summit of an activation, such as `US-1234` or `W7O/CC-001` ([logging.md](logging.md), **What POTA and SOTA require**).
- A **spot** is a notice that a station was heard or is on the air: a reception report on PSKReporter, or an activator's listing on POTA or SOTA.
- **QRZ** is a callsign directory and an online logbook that operators upload QSOs to ([webapp_settings.md](webapp_settings.md), **QRZ sync**).
- **LoTW** (Logbook of The World) is the ARRL's online logbook, which confirms QSOs for awards ([logging.md](logging.md)).
- **PSKReporter** collects reception reports from stations worldwide and maps who hears whom (**Third-party services**, below; [webapp_tools.md](webapp_tools.md), **Who hears me** and **Spotting**).

### Other software

- **WSJT-X** is the reference program for FT8 and FT4, and the standard for what the station puts on the air. Its decoder, `jt9`, is the one ours is scored against ([decode.md](decode.md), **Recall against jt9**).
- **Mini-FT8** is Wei Cheng's FT8 firmware, which micro-FT8 began as a fork of. "Upstream" in these docs means Mini-FT8, and a deliberate difference from it is marked so that nobody ports it back ([maintainer/upstream.md](../maintainer/upstream.md)).
- **`ft8_lib`** is the third-party library that encodes and decodes the two modes ([ft8_lib.md](ft8_lib.md)).

## The station

The daily station is headless and has three parts.

| Part | What it is | What it does |
| --- | --- | --- |
| Main board | An ESP32-P4 board, the P4 | Decode, TX, autoseq, the log, and the radio: a QMX over USB host, or an HL2 over Ethernet |
| Sidekick | An AtomS3 Lite | WiFi, the HTTP server, the web root |
| Phone browser | Any phone or computer | The only UI |

How either board is updated is in [updates.md](updates.md).

## Constraints

Three requirements shape everything else in this document.

1. **Offline field operation is a requirement.** Summits have no cell service and no router, so the only path from the phone to the sidekick there is the sidekick's access point. **The whole application runs over AP mode.** Station mode, on home WiFi or the phone's hotspot, is the convenience case. Nothing may treat AP mode as a transient setup state.
2. **Internet may be required for updates, never for operating, and not for setup.** The app is part of the sidekick's firmware image, so a sidekick flashed over USB serves it with no network ([sidekick.md](sidekick.md), **Web root**). What an update needs of the network is under **The inversion**, below.
3. **No dependency on a board's keyboard or screen.** The protocol between the sidekick and the main board is specified against the application (decode, transmit, autoseq, config, log), never against board hardware.

## The inversion: the browser is the internet device

This section covers which device talks to the internet, and the one exception. The phone already has a cellular radio, a TLS stack, a trust store, a screen and a browser. The sidekick has none of those, and would grow them at a cost in flash, maintenance and failure modes. So **third parties are reached by the phone, never by the device**, and **the sidekick never speaks TLS**.

### Firmware is the one thing the sidekick fetches itself

An update runs in three steps ([sidekick.md](sidekick.md), **Firmware updates**):

1. When the operator starts an update, the web app reads the release manifest over HTTPS, which authenticates it.
2. The app hands the sidekick the image's URL and SHA-256, in a request that carries the pairing token.
3. The sidekick downloads the image from our release host over **plain HTTP** and refuses it unless the hash matches. It then installs the image if it is the sidekick's, or passes a main board's image down Port A.

This keeps the rules above intact, for three reasons:

- The release host is ours, not a third party.
- There is no TLS on the device.
- Trust comes from the browser's HTTPS fetch, because tampering in transit can only make the download fail.

Because the phone only makes a short request, a locked screen does not interrupt an update, and a multi-megabyte image never passes through the browser.

The cost is that an update needs the sidekick on a network with internet, which means home WiFi or the phone's hotspot. An update is refused in AP mode.

### The property to defend

In the diagram at the top of this document, **everything the station needs to operate is solid**, and keeping it that way is the property to defend. The one dashed edge into the sidekick is the firmware download, which serves updates only and is plain HTTP. Why the sidekick has no TLS, in either direction, is in [sidekick.md](sidekick.md), **Why the sidekick has no TLS**.

## Connectivity

The phone has to reach the sidekick, and for some features the internet as well. This section covers the two networks that can join the phone to the sidekick, and what each means for a feature that needs the internet.

### On the sidekick's access point

**On the sidekick's AP, the phone's cellular internet is unreliable: design as though AP mode has none.** The AP is not a captive portal, so iOS can treat it as WiFi without internet, send internet traffic over cellular, and still reach `micro-ft8.local`. In the field it has done that at some times and not at others (**What was seen**, below).

Two rules follow:

- In a tradeoff, a feature that needs the internet while operating counts as unavailable in the field, not as degraded.
- Every internet call the app makes must fail fast and leave the page usable.

### On the phone's hotspot

The phone's hotspot is the other route. The sidekick joins it, and the phone has cellular internet on the same LAN. An iPhone's hotspot needs *Maximize Compatibility* on, because the sidekick's radio is 2.4 GHz only.

### With no cell signal

With no cell signal at all, the operator is offline on either route. What works then is the offline-derived tier ([webapp_tools.md](webapp_tools.md), **Tools**).

### What was seen

These are the sessions on the sidekick's AP that the rule rests on. Android is unchecked ([TEST_PLAN.md](../TEST_PLAN.md), **Unverified**).

| Date | What happened |
| --- | --- |
| 2026-09-23 | An iPhone had cellular internet while on the AP |
| 2026-10-06 | The same, during the app install |
| 2026-10-09 | During the first POTA activation, on an iPhone, internet worked at some times and not at others. The same phone with WiFi off had internet there |
| 2026-10-10 | The likely cause was removed: an AP lease that offered a router with no route out ([sidekick.md](sidekick.md), **The access point**). A 30-minute session on the AP then had internet throughout |

One good session does not lift the rule under **On the sidekick's access point**.

## Who may key the transmitter

A headless radio driven by a local HTTP API means any device on the network could start a transmission, and the licensee answers for it. This section covers the control that prevents that: a pairing token, with each route's policy declared where the route is registered, by `pairing_http_register()`. The control is **authorization, not authenticity**: nothing may change the device merely by being on the LAN.

### The pairing token

The token is minted on the sidekick's first boot. The sidekick stores it in NVS, the ESP32's key-value store in flash, and a paired browser stores it in `localStorage`.

Every state-changing request carries the token, and a request without it is refused. One read carries it too, because it returns a secret: `GET /api/qrz_key`, which returns the QRZ logbook key whole.

The token is a nuisance control, scoped to accidents on a home LAN and not to a targeted attacker. Nothing rotates it. Re-provisioning keeps it, and only erasing the sidekick's NVS mints a new one.

### Reads are open on principle

Anyone may listen to amateur transmissions, and Part 97, the FCC's rules for amateur radio in the US, forbids obscuring their meaning. So decodes, status and the log are open to anyone who can reach the device. This principle is the reason reads are open, not convenience, and it rules out a read-scoped token: a watch-only guest needs no credential.

What needs authorization is *changing* the device:

- transmit control;
- firmware updates;
- a bench push of the app;
- every config write, WiFi credentials included, in AP mode as in station mode;
- the clock sync, which is a write even though it is idempotent.

### The carve-out: a credential is not radio data

A read that would return the WiFi password or the token stays guarded. For that reason each route's policy is a required argument where the route is registered, and is not derived from the HTTP method. "GET is open" is silently wrong for the first route that returns a secret. A route with no declared policy is a build error.

### Retrieving the token is a button press

The token must be readable on demand, not merely resettable, because a browser can lose it. A new phone, cleared storage, or Safari evicting script-writable storage after seven days unused all do.

The AtomS3's user button (GPIO41, active low) opens a **one-shot** disclosure window. The first successful read claims the token and closes the window, and otherwise the window times out after a couple of minutes. Every page loads `/pairing.js`, which polls for the window and stores the token.

Retrieval does not rotate the token, because that would log out every paired browser.

The gate is the button and not AP mode, and that is the point. AP mode is normal operation (constraint 1), so "disclosed only in AP mode" would be no gate at all.

### The token is kept per address

`localStorage` is per origin, and `192.168.4.1` and `micro-ft8.local` are two origins. A phone paired at one address is therefore not paired at the other.

One link carries the token across. The Saved page, shown after **Save and join**, links to `micro-ft8.local` with the token in the link's fragment, which no request sends. On the page that opens, `pairing.js` stores the token and clears it from the address before the app reads its hash routes.

Any other address takes a press of the button, or the token pasted in Settings › Pairing.

### One operator, many screens

Every paired browser holds the same token and is an equal controller; the last command wins. That fits a single licensee. An update locks every browser out of transmitting ([updates.md](updates.md), **Decided**). Reopen this if a second operator ever shares a station.

### The HL2 is keyed over Ethernet with no authentication

The HL2's wire protocol, Protocol 1, has no authentication at all, so the pairing token guards our API but not the radio. What protects the radio is where it sits: on a private cable to the P4, with nothing else on it ([hl2.md](hl2.md), **The link**). The station keys it only from the scheduler, behind the same token as a QMX ([hl2.md](hl2.md), **Safety**).

### Honest limit

The token travels in clear over plain HTTP, so anyone who can read the traffic can replay it. WPA2/WPA3 per-station encryption makes that materially harder; an open network does not. The sidekick's AP is open unless the operator sets a password ([sidekick.md](sidekick.md), **The access point**), so by default the token crosses the air in clear.

Raising the bar would need a certificate for a name that resolves on one LAN, which the design declines ([webapp.md](webapp.md), **A non-secure origin**).

### Why not signing

Signed images, verified against a key pinned in firmware, were rejected on 2026-09-12, for four reasons:

* **The source is already authenticated one hop earlier**, by the browser's HTTPS fetch from the release host. A signature would re-prove what TLS proved.
* **Every inbound path passes through the operator's browser**, or, for the sidekick's firmware download, is checked against a hash that did.
* **A CI-held key shares the host's trust domain.** Anyone who can push a workflow can use the secret, so whoever can serve a malicious image can sign it. An independent key means offline custody and a manual signing step on every release.
* **The cost is permanent.** A pinned key with no revocation path is a liability for the life of every device.

Two things are kept, and are easy to mistake for signing. A **SHA-256 per asset** catches a corrupted upload, not an adversary. **Version pairing** is about skew, not trust.

Physical possession remains the trust anchor: first install and recovery are over USB.

**Reopen** when content can reach a device by a path that is not the owner's TLS-authenticated browser: built sidekicks distributed to other operators, or an unattended update path.

**In the code**

| What | Where |
| --- | --- |
| The token's rules and the policy a route declares | `sidekick/main/pairing_token.h` |
| Registering a route with its required policy | `pairing_http_register()`, `sidekick/main/pairing_http.h` |
| The script every page loads | `/pairing.js`, the file `sidekick/main/web/pairing.js` |
| The link that carries the token to `micro-ft8.local` | `carryLink()`, `pairing.js`, applied by `sidekick/main/web/provision.html` |
| The test of the carried token | `webapp/tests/test_pairing_carry.js` |

## Third-party services

This section covers each outside service the station uses: how the app reaches it, what the service asks of its clients, and what was measured. The Worker's routes all live in one file, `webapp/worker.js`.

### Called directly from the browser when the source sends CORS

QRZ's XML API sends `Access-Control-Allow-Origin: *` (measured 2026-09-10). Each operator's QRZ credentials therefore go from their browser to QRZ and never touch our infrastructure, which is right for terms of service, privacy and liability. The same holds for solar.w5mmw.net, which serves band conditions worked out from NOAA SWPC's data, and for POTA and SOTA ([webapp_tools.md](webapp_tools.md), **Tools**).

### A Worker route only when a source has no CORS

A Worker route **filters rather than relays**. It re-serves the small subset the app needs as JSON, because a phone on cellular must not pay for a full upstream payload: one PSKReporter query returned 1.25 MB of XML.

Each route is also named in the site's `run_worker_first` list, and those are the only paths that run the Worker ([site.md](site.md), **Serving the site**).

### QRZ's Logbook API

QRZ's Logbook API goes through a Worker route, `/qrz/*`. This is the one place an operator's credential passes through our infrastructure, as an exception to the direct-call rule above (maintainer, 2026-11-19).

The app cannot call the Logbook API as it calls the XML API, for two reasons. The API sends no CORS header, with a valid key or with none. It also asks each application to identify itself in its User-Agent, which a page cannot set.

**What the route does.** It makes three calls for the app and no others: status, fetch and insert. It never sends `REPLACE`, which overwrites confirmed QSOs, and never `DELETE`. The logbook key and the QSOs pass through and are neither stored nor logged, and no reply repeats the key.

**What a fetch passes on.** Before a fetched record is passed on, it is cut down to what a sync matches on and an import keeps:

- the contact's call, date, time, band, mode, frequency, grid and reports;
- QRZ's ID and confirmation;
- the region QRZ works out for the contact: `dxcc`, `cont`, `state`, `cnty`, `cqz`, `ituz`.

QRZ sends about 1,250 bytes a record, with the other operator's name, email, town and coordinates in it. None of those is passed on, and a record cut down is about 300 bytes. The fields passed on keep QRZ's field names and come from one list, `QRZ_PASS`. If the app comes to need another field, a name is added there and the reply's shape does not change.

**Why not the sidekick.** It would mean a TLS handshake on a board with about 87 KB free and no PSRAM, and the sidekick has no uplink at all on its AP ([sidekick.md](sidekick.md), **Why the sidekick has no TLS**).

**What it costs.** The route is public and nothing tells our app from another caller. Anyone can therefore spend the free plan's 100,000 Worker requests a day, which `/download/*` and `/pskr/report` share. Past that limit all three routes answer 429 until midnight UTC, so updates and spotting stop with the sync. No rate limit stands in front of the route yet. The app holds itself to a budget of calls ([webapp_settings.md](webapp_settings.md), **QRZ sync**). The way out, when a peak day passes 50,000 requests, is the paid plan: 10 million requests a month and no daily limit.

**What QRZ does.** These were read from a logbook on 2026-11-19; QRZ's [API page](https://www.qrz.com/docs/logbook/QRZLogbookAPI.html) says less.

- A reply is `NAME=value` pairs in no fixed order. The ADIF of a fetch is HTML-escaped, and a field's length counts characters.
- Time is kept to the minute.
- FT4 comes back as `MODE` FT4 with no `SUBMODE`, and a frequency comes back without its trailing zeros.
- Every record carries `APP_QRZLOG_LOGID`, ascending, and `QRZCOM_QSO_UPLOAD_STATUS` Y.
- A range with no record in it answers `RESULT=FAIL` with a `COUNT` of 0.
- A fetch takes a date range, a page size and `AFTERLOGID`, which includes the ID given.
- An insert that QRZ takes answers `RESULT=OK`, `COUNT=1` and the record's `LOGID`.
- QRZ stores a record sent as `MODE` MFSK with `SUBMODE` FT4 as FT4. It keeps the comment, grids and reports sent, and adds the other station's entity, state and zones itself.
- An insert of a QSO that QRZ holds is refused, with `REASON=Unable to add QSO to database: duplicate`, and names no ID for it.
- One logbook belongs to one callsign, `/P` included.

### PSKReporter

PSKReporter is used the way its author asks ([pskdev.html](https://pskreporter.info/pskdev.html)). The author's page says three things that shape the design:

- Clients record its live MQTT feed and do not query `retrieve.pskreporter.info`, whose load is growing.
- Reports for many receivers may arrive over TCP from one address, each receiver's stream under a separate observation domain ID.
- Reports older than about an hour are dropped.

**Listening.** The app listens to the feed and never queries it ([webapp_tools.md](webapp_tools.md), **Who hears me**). It connects as `micro-FT8-<call>-<random>`, the form of client id the feed's terms ask for: the program's name first, then a callsign ([mqtt.pskreporter.info](https://www.mqtt.pskreporter.info/), Terms of use).

**Sending.** The station's receptions go to PSKReporter through a Worker, over TCP (**Reporting**, below). The ingest takes IPFIX, a binary export format, on `report.pskreporter.info:4739`, over UDP or over TCP, which is WSJT-X's `use_tcpip`. Its rules for a sender are:

- at most one message every five minutes unless the message is full, and not on the clock;
- each call at most once per five minutes, and ideally once an hour while nothing about it changes;
- `informationSource` 1;
- the header's send time within a minute of arrival.

The ingest caches a sender's templates by source address and port. Its test listener, `pskreporter.info:14739`, resolves to Cloudflare addresses, which a Worker cannot connect to.

**Being counted.** PSKReporter's [statistics page](https://pskreporter.info/stats#software_in_use) lists, for the last seven days, each decoding software name and version with the receivers that sent it. A new name appears once its reports arrive, with nothing to register.

### Reporting

The Worker's `/pskr/report` route takes the decodes a page saw and sends PSKReporter what is new in them. The page's side is in [webapp_settings.md](webapp_settings.md), **Spotting**.

**The post.** A page posts `{ call, grid, app, spots }` as JSON in plain text, which makes it a simple request. The route's check keeps the valid spots, one per sender, and refuses a post with no call or locator.

**The gate.** A Durable Object, Cloudflare's small stateful instance, exists for each receiving station, named by its call, and decides what goes. It holds three things and no spots: when the station last sent, how many records it has sent, and the senders it reported in the last hour, keyed by call, band and mode. Its decision is one of three:

- Inside five minutes of the station's last message, it answers wait, with the time left. The page posts again then.
- A sender reported within the hour on that band and mode is dropped.
- The rest goes at once.

So every page open on a station can post, and a sender goes once, at most one window after a page heard it.

The gate's state is one value, written once a message. An idle object leaves memory after 70 to 140 s, and posts come minutes apart, so nothing can be kept in memory between them.

**The send.** The Worker, not the object, opens the TCP connection, because an open socket would keep the object in memory, and billed, for up to 15 minutes. The Worker sends one message and closes the connection once it is written. The message carries both templates every time, because a fresh connection from Cloudflare never repeats the address and port that PSKReporter cached them by.

A whole send is one message of at most 200 spots, about 6 KB. That is far inside IPFIX's 65,535 bytes, which is WSJT-X's ceiling over TCP; over UDP WSJT-X's is 952 bytes.

The message's observation domain is the station's, an FNV-1a hash of its call. Its software field is `micro-FT8` and the build's version, so every build counts under one name.

A message that PSKReporter does not take is not sent again. The gate has counted it sent, and it is lost as a UDP report would be.

**How it was built and checked.** The message is encoded from pskdev.html, not from any program's code. A test holds the message to bytes written out by hand and reads it back as IPFIX. The route ran in `wrangler dev` against a local listener on 2026-11-23. On the bench the same day, PSKReporter took every send that was checked against its map, messages of 1.2 to 2.5 KB among them. What looked like lost sends was the MQTT feed (**The MQTT feed drops whole batches**, below).

### What reporting costs and records

**Cost.** Each page posts about once a window, whether or not the window brings a sender not yet reported. A station with two pages open therefore costs about 30 Worker requests an hour and as many Durable Object requests, with one stored write per message ([webapp_settings.md](webapp_settings.md), **Spotting**). The limit that binds is the Worker's daily requests, at about 3,000 station-hours a day. The route shares them with `/download/*` and `/qrz/*`, and what happens past them is under **QRZ's Logbook API**, above.

**Record.** Each post that passes the check is one data point in Cloudflare's Analytics Engine, in the dataset `micro_ft8_pskr_reports`. It holds:

- the station's call;
- its locator's square;
- the app's version;
- the bands and modes in the post;
- what came of the post: `sent`, `wait`, `none`, `empty`, `send_failed` or `gate_failed`;
- how many spots it offered and how many were sent.

All of this is what PSKReporter publishes once a report goes, so the switch that publishes it is the consent to it. The record is how we see who reports, on which builds, and what the route costs. It is kept three months, which is Analytics Engine's retention.

### The MQTT feed drops whole batches

A spot missing from the MQTT feed is not a spot PSKReporter lacks. This bears on **Who hears me** ([webapp.md](webapp.md)) as much as on checking our reports: check the map before blaming a sender. The feed is M0LTE's, not PSKReporter's.

A batch that the feed carries arrives whole. Each of its spots arrives 19 to 319 s after the slot it was heard in, the spot's `t`.

**Measured.** On 2026-11-23 the station's reports were watched on `pskr/filter/v2/+/+/+/KB2SLO/#` for three hours, and for the last 40 minutes on `pskr/filter/v2raw/…` beside it. They were then compared with PSKReporter's map of what KB2SLO received.

| What | Result |
| --- | --- |
| Sends | 31 |
| Sends that never reached the feed | 10, each missing whole |
| Share of a send's spots that the map held | 80 to 100%, for every send checked, the 10 missing ones among them |

The map thins what it shows: sends that the feed carried show the same share there.

A send missing from `v2` was missing from `v2raw` too, so the cause is not the validity filter that `v2` documents. No spot of ours on `v2raw` had a part `UNKNOWN`.

### A grid's feed

This is what the feed carries for one grid.

The topic's locator levels are 4 characters, so two topics filter on the broker: `pskr/filter/v2/+/FT8/+/+/EM10/#` for spots sent from the grid, and `…/+/+/+/EM10/#` for spots heard in it. The feed keeps no history: a subscriber sees only what is published after it subscribes.

The data comes in bursts. Receivers upload in batches, so a window of the feed fills slowly: the table's last two rows give the share of the run's stations that a 15-minute window held.

**Measured** with `webapp/tools/pskr_grid_measure.py EM10 20 --skip <call>`, from 15:55 UTC on 2026-11-20, on the two topics together.

| What | Result |
| --- | --- |
| Spots in 20 minutes | 2,118, or 1.8 a second |
| Data | about 23.5 KB a minute, or 1.4 MB an hour |
| The busiest minute | 69 KB |
| A spot's delay from its transmission to the feed, median | 93 s |
| The same, 90th percentile | 245 s |
| The same, longest | 559 s |
| The run's stations in a 15-minute window, at minute 5 | 23–30% |
| The same, at minute 15 | 78–84% |

Few stations make the numbers:

- Five EM10 stations were spotted transmitting, one of them ours. Ours was 439 of the 1,141 spots sent from the grid, and 34 of the 37 receivers beyond 3,000 km on 20 m.
- Ten EM10 receivers made every report heard in the grid, and one of them made 578 of the 977.

### CORS headers are observed behaviour, not policy

Any of these headers can disappear without notice. A refused request is therefore a missing optional service, shown as such, and never a fatal error. Re-check a source with:

```bash
curl -sS -D - -o /dev/null -H 'Origin: http://micro-ft8.local' <url> | grep -i access-control
```

**In the code**

| What | Where |
| --- | --- |
| The Worker's routes | `webapp/worker.js` |
| The paths that run the Worker | `run_worker_first`, `webapp/wrangler.jsonc` |
| The QRZ relay, and the fields it passes on | `/qrz/*` and `QRZ_PASS`, `worker.js` |
| The MQTT client id | `clientIdFor()`, `webapp/app/pskr_core.js` |
| The report route | `/pskr/report`, `worker.js`; `webapp/pskr_report.js` |
| Checking a post | `checkReport()`, `pskr_report.js` |
| The gate | `PskrGate`, `pskr_report.js` |
| Counting a post | `countPskr()`, `worker.js` |
| The test of the message's bytes | `webapp/tests/test_worker_pskr.js` |

## Why not

Approaches turned down, and why.

### Why a browser, not BLE or a native app

iOS Safari has no Web Bluetooth, an Apple-wide platform limit. A companion that needs no install on both iPhone and Android therefore cannot use BLE at all. A page that the sidekick serves works on any phone, with no app store, no review, and one codebase. Decided 2026-09-05. Reopen only if a native-app phase is opened on purpose.

### Local network only

Reaching the station from the internet, by port forwarding, dynamic DNS or a cloud tunnel, is out of scope (decided 2026-09-05). A licensed station's control surface is not internet-reachable by default, and the project takes on none of that exposure. An operator who wants remote access sets up a VPN.

### Why the sidekick cannot be the main board

The main board must be a USB host to the radio. An AtomS3 Lite bench-tested as a QMX host on 2026-09-05 never changed the radio's frequency, even with 5 V supplied to it over Grove: its USB-C is device mode only.

The lesson is to **bench-test USB host on the specific board** before relying on it, and not to trust a vendor description or a chip family. The P4 was first accepted on another project's production use of the same chip, then proven on our board in daily use ([main_board.md](main_board.md), **P4**).
