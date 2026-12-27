# The public site

This document describes the public site at micro-ft8.kalikstein.com: the page operators land on, the experiments it publishes, and how it is served. It is one of six files on the web app. The hub, [webapp.md](webapp.md), has the opening for the whole app and a table of where each section is.

Two ideas organise this file:

1. **The site is static files, and it is not the app.** It is kept beside the app's sources but serves no app, and code runs for only three kinds of request.
2. **What the site shows is real.** An experiment is a measurement as it ran, and every screenshot is a capture of a working station with that day's traffic on it.

**Terms.** The shared terms are in [system.md](system.md), **Terms**, and the app's (queue, CQ, reference, spot, PSKReporter, QRZ, callsign card) in the hub's **Terms**. This file also relies on these:

- The **site** is the public website; the **app** is the web app that the sidekick serves to the operator's browser.
- An **experiment** is one measurement the site publishes, and a **run** is one dated recording of it.
- **Static Assets** is the Cloudflare service that serves the site's files. The **Worker** is the site's one script that runs on a request, **R2** is the file store behind the firmware downloads, and **Analytics Engine** is where the Worker writes its counts.
- The **control operator** is the licensed person who must be at the station whenever it transmits.
- An **SWR sweep** measures the antenna's match across bands by keying a carrier on each ([webapp_tools.md](webapp_tools.md), **The SWR sweep**).
- **Operate** and **QSOs** are tabs of the app, and a **slot bar** is Operate's bar for one channel's current slot ([webapp_operate.md](webapp_operate.md), **Operate's pinned regions**).

The flow, end to end: a workflow deploys the `webapp/` directory, less the app, to Static Assets. A visitor's request is answered with a file, unless it is for a download, the QRZ relay or a PSKReporter report, which the Worker answers. The landing page's images and clip are made beforehand by a capture tool driving the app on a real station, and an experiment's run is built by a tool from a recording; both are committed as files.

## Experiments

The public site has a section that holds measurements as they ran ([docs/README.md](../README.md), **The site describes what ships, and what we measured**). It lives in `webapp/experiments/` and belongs to the site, not to the app: the site serves it at `/experiments/` (**Serving the site**), and it is not in the sidekick's image.

### Layout

One page, `experiments/index.html`, lists the experiments as plain HTML. Each experiment is one `<li>` there, holding a title, one line on what it measures, and a link. Adding an experiment is therefore one block in that page and a sibling folder.

Each `<li>` also names its experiment's `runs/index.json`, and the listing fills in the latest run's date from that file. A new run needs no edit to the listing.

Each experiment is a folder with an `index.html`. That page explains the experiment once and draws one run at a time from `runs/<run-id>/`. A run picker chooses the run, as `?run=<id>` in the address, and the newest run is the default. The pages share a stylesheet and a set of chart helpers, and the drawing particular to an experiment is the script in its folder.

**Power draw** (`power/`) has one run and draws nothing, because its numbers are written in its page. Its `runs/index.json` is written by hand, and is there only so that the listing can date it.

### A run is data, built by a tool

A run's folder holds what its page draws, already aggregated. The four-band run is about 100 KB, and a run should stay under about 300 KB. The tool that writes a run also rewrites `runs/index.json` from every run's folder, so publishing a new run is two steps: run the tool, then commit what it wrote.

**Four bands at once** is built by two tools:

1. `tools/decode_bench/sample_jt9.py` decodes one slot in eight of an HL2 recording with `jt9`, WSJT-X's decoder, and writes one JSON line per slot.
2. `tools/decode_bench/build_four_band_run.py` builds the run.

The build's inputs are:

- the recording's manifests;
- the decodes from the first step;
- the station's grid square, because distances are computed in this tool, by haversine, and not in the page;
- the one-band survey corpus that the run is compared with;
- the summaries that `tools/decode_bench/score_ab.py` wrote of the scored windows, of the LNA A/B, and of every stream's bands. They are read through `tools/decode_bench/score_table.py`, which also prints the tables in the corpus README.

The docstring of each of the two tools holds the command that built run 2026-11-05, and the docstring of `score_table.py` holds the one that printed the corpus README's tables. Running the build again on a run that is already committed refreshes it, which is how a run first published while it was still recording is brought up to date.

### Hand-drawn SVG, no framework

The pages draw their charts as hand-written SVG, as the app's map does. There is no library, no CDN and nothing to build, so the site serves the pages from their sources as they are.

- **The map's basemap is a copy.** It is the app's Natural Earth land outline, kept at `/data/ne_110m_land.json`. The site serves no `/app/`, so the page keeps a copy (**Serving the site**).
- **Every chart has tooltips** by hover, by tap and by keyboard, the arrow keys moving over a focused chart.
- **A chart with more than one series has a legend,** and each band keeps one colour everywhere.
- **Light and dark follow the system setting,** as the app's pages do.

### Paths are relative

Every path in a page is relative to that page. The paths resolve because the platform redirects `/experiments/four-band` to `/experiments/four-band/`. That redirect is Static Assets' default, `auto-trailing-slash`, and a local `python3 -m http.server` does the same.

**In the code**

| What | Where |
| --- | --- |
| The listing | `webapp/experiments/index.html` |
| The shared stylesheet and chart helpers | `webapp/experiments/experiments.css`, `webapp/experiments/charts.js` |
| Four bands at once: the page and its drawing | `webapp/experiments/four-band/index.html`, `webapp/experiments/four-band/four-band.js` |
| Power draw: the page and its hand-written run list | `webapp/experiments/power/index.html`, `webapp/experiments/power/runs/index.json` |
| Sampling a recording with `jt9` | `tools/decode_bench/sample_jt9.py` |
| Building the four-band run and its `runs/index.json` | `tools/decode_bench/build_four_band_run.py` |
| The score summaries, and reading them | `tools/decode_bench/score_ab.py`, `tools/decode_bench/score_table.py` |
| The site's copy of the land outline | `webapp/data/ne_110m_land.json` |


## Serving the site

The public site, `micro-ft8.kalikstein.com`, is the `webapp/` directory, deployed by `.github/workflows/pages.yml` to Cloudflare Workers Static Assets. It is almost entirely static files, and this section covers the few places where that needed a decision: which requests run code, which headers the files carry, and what the site counts.

The deploy leaves out what `webapp/.assetsignore` names. `webapp/app/` is among them, because the app ships in the sidekick's image, not on the site. A page of the site that needs the app's data keeps a copy under `/data/`.

### Static by default

Only three routes run the Worker, `worker.js`. The `run_worker_first` list in `wrangler.jsonc` names them:

| Route | What it is |
| --- | --- |
| `/download/*` | the firmware mirror, in R2 ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md)) |
| `/qrz/*` | the relay to QRZ's Logbook API ([system.md](system.md), **Third-party services**) |
| `/pskr/*` | reports to PSKReporter (the same section of system.md) |

Every other request is a static file, served without running the Worker, and it costs none of the free plan's daily Worker requests. A Worker route added later goes in that list too.

A path with no matching file gets `webapp/404.html` with status 404, by `not_found_handling: "404-page"`. That also happens without the Worker, so stray URLs and bot scans cost nothing either.

### Response headers

Static responses get their headers from `webapp/_headers`, which has one rule per path pattern. Its comments carry the reasons too. Static Assets reads the file from the root of the deployed directory and never serves it. Wrangler leaves it, `_redirects` and `.assetsignore` out of the upload by default. The file applies to nothing that `worker.js` returns, so the Worker's routes set their headers themselves.

**`Access-Control-Allow-Origin: *` is on every file,** redirects and 404s included. The sidekick's app, served over plain HTTP, reads `/data/ne_10m_places.json` cross-origin for the map's finer place names, and Static Assets sends no CORS header by default. The release manifests that the app and `/update` read come from `worker.js`, which sets the header on them.

**`Cache-Control: public, max-age=31536000, immutable` is on `/geo` only.** `geo.html` ([webapp.md](webapp.md), **A non-secure origin**) is the one page whose point is working with no network: an operator who reaches it has already crossed the hard part, getting internet once. Static Assets' default, `public, max-age=0, must-revalidate` (measured 2026-09-22), forces a revalidation round trip on every visit. Immutable with a long max-age lets a browser that holds a fresh copy skip the network outright. Every other file changes on every deploy and keeps the default.

The rule is on `/geo` and not on `/geo.html`. The `.html` form is answered with a 307 to the extensionless URL first, so a header on it lands on the redirect (confirmed live 2026-09-22). For the same reason `geo_handoff.js` links straight to `/geo`, which is one round trip fewer.

### Every HTML page declares its charset

Every HTML page carries `<meta charset=utf-8>`, before anything else in its head, so its encoding never depends on the host. Static Assets has served `text/html` with no charset (measured 2026-09-22), while the sidekick always sends `text/html; charset=utf-8`. Without either, the browser guesses, and it guesses better the more UTF-8 it sees.

That is why the app's dense pages, tens of KB each, looked fine, and the few-hundred-byte `geo.html`, with one non-ASCII character, showed mojibake on a real phone (2026-09-22). It was not a defect of that page, which was only the first page small enough to expose the problem.

A new page carries the tag too, the template in `getting_started.mjs` included. The minifier keeps it.

### Download counts

The Worker writes one Workers Analytics Engine data point for each file that `/download/` serves. One function, `countDownload()`, writes it through the `DOWNLOAD_COUNTS` binding to the dataset `micro_ft8_downloads`. A point holds two things:

- the file's key;
- how the file was fetched: `usb` when **Flash in browser** on the downloads page fetched it, which `downloads.html` marks by asking with `?via=usb`, and `download` for anything else.

A station's update is a `download` of a key under `ota/`, and a dated dev name there also says which build it was.

Some requests write nothing: a manifest, a `.sha256`, a `HEAD`, and a refused or missing key. Pages and stations read the manifests to see what is published, which is not a download.

**Nothing about who asked is written:** no address, no user agent, no country. A count is therefore of requests, not of people or stations. A retry, a script and a crawler each count, and `?via=usb` is only what the request says.

A write that fails is dropped, and the file is still served. Analytics Engine keeps three months of data, and its free plan takes 100,000 points a day (read 2026-11-18). Reading the counts is in [RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Download counts**.

**In the code**

| What | Where |
| --- | --- |
| The deploy | `.github/workflows/pages.yml` |
| What the upload leaves out | `webapp/.assetsignore` |
| The Worker's routes and the 404 page | `run_worker_first` and `not_found_handling`, `webapp/wrangler.jsonc`; `webapp/404.html` |
| Headers on static files | `webapp/_headers` |
| The Worker | `webapp/worker.js` |
| The `/geo` page and the link to it | `webapp/geo.html`; `webapp/app/geo_handoff.js` |
| The sidekick's `Content-Type` | `sidekick/main/app_serve.c` |
| The getting-started pages' template | `webapp/tools/getting_started.mjs` |
| Counting a download | `countDownload()`, `worker.js` |
| Marking a browser flash | `?via=usb`, `webapp/downloads.html` |

## The landing page

The landing page, `webapp/index.html`, is the site's front door for operators ([docs/README.md](../README.md), **Doc types**). What it leads with was decided on 2026-11-24 (maintainer):

- **Three messages, in this order:** operating over Wi‑Fi, with the phone as the remote and not the decoder; FT8 and FT4 at once; and use on a summit or in a park, where the SWR sweep leads. Summit use is addressed before the home station. Size, power and cost support these messages and are not the headline.
- **A limit that a claim depends on is said beside the claim.** "At once" carries the 15 m and 10 m exception, and says that a transmission in one mode mutes the other ([decode.md](decode.md), **Deaf by overlap**).
- **No comparison with other apps or radios, and no list of what is not done yet.** The page says what the station does and lists what was checked on the air. The one limit it keeps stating is decode depth against WSJT-X ([release-1-0.md](../roadmap/release-1-0.md), **Constraints**), under **Coming soon**.
- **Transmit safety is not a selling point.** The radio protects itself, and a licensed operator knows the equipment, so the transmit watchdog and the SWR stops are not headlines.
- **The page loads nothing from another host.** Its clip is a file of ours, made by the capture tool (**The landing page's screenshots**). The older narrated walkthrough is a link, marked as showing an earlier version of the app.
- **Each board has one name across the site: the main board and the sidekick.** The hardware (M5Stack Unit PoE-P4, AtomS3 Lite) is named only where a reader buys or flashes it: the parts table, the downloads page, and the opening of each Getting started sheet.
- **A newcomer's terms are defined once.** The hero's **New to FT8?** paragraph covers FT8 and FT4, CQ, QSO, RR73, WSJT-X, POTA and SOTA, and an activation, and the page uses them bare after it.
- **How it is built is one block under the parts.** It is for a developer: which chip does what, and a link to [system.md](system.md). It holds no detail of its own.
- **The drawing beside the first section is inline SVG.** It is a sketch and not a photo, so nothing claims a place we were not.

### The landing page's screenshots

Every `webapp/img/ui-*.jpeg`, and the clip `webapp/img/reply-clip.mp4`, is a capture of the app the sidekick serves, on a real station. One tool, `webapp/tools/site_shots.mjs`, makes them all, and its header lists the options. It opens the app in headless Chrome, paired with the station, at a phone's size: 402 × 874 pt, and twice that in pixels, which is the size the page's `width` and `height` name.

The tool has six commands, described in turn: `watch`, `bands`, `reply`, `tour`, `clip` and `sweep`.

#### `watch`: the QSOs list and a summit

`watch` reads only. It makes two images:

- `webapp/img/ui-qsos.jpeg` is the QSOs list, scrolled to the first place where two neighbouring contacts differ in mode.
- `webapp/img/ui-summit.jpeg` is Operate with a summit reference.

The summit is **staged in that browser alone**. The station's config and today's log are read as they are, and a reference and the three newest contacts logged at it are added on the way to the page. Nothing is set on the station, because every contact logged while a reference is set carries it. The default reference, `9N/KH-001`, is made up, and the page's caption says so.

#### `bands`: several bands at once

`bands` reads only. `webapp/img/ui-bands.jpeg` is Operate on a station listening to more than one band, with one slot bar for each channel.

The command takes a frame every 2.5 s for a minute and keeps them all. It considers only the frames in which every bar has a count, so that no bar is muted, on the air or waiting on its first slot. Among those it picks the frame whose bars count the most signals.

#### `reply --transmit`: a contact on the air

`reply --transmit` answers CQs on the air. It answers the strongest plain CQ in the newest FT8 slot, then the strongest in FT4's, and at most three in all (`--replies`). It never answers a call with a modifier or one already worked.

It saves a frame of Operate about three times a second until the queue is empty, and picks four of them by rule:

| Image | The frame picked |
| --- | --- |
| `webapp/img/ui-reply-1.jpeg` | the last before the first tap |
| `webapp/img/ui-reply-2.jpeg` | the one 2.5 s after the first tap |
| `webapp/img/ui-reply-3.jpeg` | the first whose queue row reads SIGNOFF |
| `webapp/img/ui-operate.jpeg` | the first after the last tap with a message to us, two queue rows and nothing being sent |

A second page listens to PSKReporter's feed throughout, and becomes `webapp/img/ui-heard.jpeg`.

**Every frame is kept** (`--frames`), together with what the queue read at each. A rule cannot tell a good moment from a dull one, so a better frame is copied over a pick by hand.

#### `tour`: a walk for the clip

`tour` is a walk through the app for the clip, and it reads only unless asked for more. The walk visits:

1. The QSOs list.
2. The card of the newest contact's station, and a tap on its QRZ.com link.
3. The map, opened with who hears us on it. Then two fingers zoom in, a drag, the PSKReporter layer turned off, and a tap on a QSO's pin.
4. Operate, with the Replyable filter and the Farthest sort.

Two options add to the walk:

- `--band 40m` adds a change to that band from the radio drawer, and its first two slots of decodes. **It leaves the station on that band.**
- `--sweep --transmit` ends the walk on an SWR sweep as it runs.

A dot is drawn at each touch. The map's gestures are real touches, sent with `Input.dispatchTouchEvent`, because the map's canvas pans on one finger and zooms on two. Frames are taken as fast as Chrome gives them, about twenty a second, each with its time and how fast its stretch is to play.

Three details of the walk were each chosen for a reason:

- **The QRZ.com tab is shut unseen and unloaded** (maintainer, 2026-11-24, after seeing it in a take). That page carries the licensee's name and address and QRZ's advertisers, none of them ours to put in a clip.
- **The QSOs list is opened as it is found.** Before the UTC day's first contact, the newest day is yesterday's, shut under its heading, with its rows in the page but covered. The walk opens it by the heading. It then scrolls the callsign clear of the pinned bars before tapping, because a tap on the slot bar goes to Operate.
- **The pin it taps is one low on the map, where the card will cover it.** In Chrome the click that follows a touch lands on whatever is under the finger by then. Above the card that is the backdrop, which closes the card at once (seen in headless Chrome, 2026-11-24; not checked on a phone).

#### The clip

The clip is built by `buildClip()`, through `ffmpeg`. It has two parts:

1. The contact that `reply` kept, from just before the first tap to its end. It plays at ten frames a second, about four times real time.
2. The tour, at 1.25 times real time. Its waits on the station, for a band's decodes or a sweep's points, play at five times real time, and any still stretch is cut to 1.5 s.

`tour` builds the clip from the kept contact, so the walk can be redone without answering a CQ. The `clip` command builds it again from the kept frames, with no station.

#### `sweep --transmit`: the SWR sweep

`sweep --transmit` runs one SWR sweep in landscape, of the bands Settings has and any named with `--bands`. It makes `webapp/img/ui-swr.jpeg`.

#### What the capture browser may send

The capture browser reads the station freely. What it may write, and which other hosts it may reach, depends on the command. Every other write is refused and listed when the command ends, and so is every request to another host. A capture therefore never posts spots or syncs a logbook.

| Command | Writes to the station | Other hosts |
| --- | --- | --- |
| every command | the clock sync the app sends by itself; a stop | none |
| `reply` | the replies | the PSKReporter feed; the site's map data |
| `tour` | the radio read the drawer asks for as it opens | the PSKReporter feed; the site's map data; the POTA and SOTA spot reads its card and map make |
| `tour --band` | also the one config line of a band change, the channel list, at most twice | as `tour` |
| `tour --sweep` | also one sweep start | as `tour` |
| `sweep` | the one sweep start | none |

The band change is sent twice where the station refuses both modes on the new band and FT8 alone follows.

**A sweep is refused while Settings › Amplifier is on** (`refuseSweepThroughAmp()`). A sweep keys a carrier on every band it is given, whatever an amplifier in line is set for.

The two transmitting commands, `reply` and `sweep`, and a tour that ends on a sweep, need the control operator at the station. An agent runs them only on that person's word in that turn ([AGENTS.md](../../AGENTS.md), **Read the station before asking about it**).

#### Real traffic is shown

The callsigns in these images are stations heard on the air that day, as they were in the screenshots before them (maintainer, 2026-11-24).

The planned alternative draws the same screens from the simulator instead of a station. It is **not yet built: row [cfr9](../roadmap/ideas.md#cfr9)**. The simulator scripts one QSO and decodes no FT4, so it cannot draw a busy band or two slot bars.

**In the code**

| What | Where |
| --- | --- |
| The landing page | `webapp/index.html` |
| The capture tool and its options | `webapp/tools/site_shots.mjs` |
| Building the clip | `buildClip()`, `site_shots.mjs` |
| Refusing a sweep through an amplifier | `refuseSweepThroughAmp()`, `site_shots.mjs` |
