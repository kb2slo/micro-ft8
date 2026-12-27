# Updates

After the first install over USB, every update of either board is over the air, started from the web app. This document records the decisions that bind the whole update. How each part does its share is in that part's document, listed in the table below.

Three ideas organise this area:

1. **One update, started by the operator:** the web app and both boards update together, from one tap.
2. **The browser provides the trust:** it reads the published hashes over HTTPS, and the sidekick checks each image against them.
3. **A failed step leaves a working station:** the main board goes first, and a new image is kept only once it has proved itself.

**Terms.** Shared terms such as main board, sidekick and Port A are defined in [system.md](system.md), **Terms**. This document adds six:

- A **channel** here is a release channel, stable or dev, not the dial-and-mode channel of system.md.
- A board's flash has two **firmware slots**. An update is written to the spare slot, the one not running.
- A **manifest** is the file a channel publishes, naming each board's current build with its version, size and SHA-256.
- A new image runs **on trial**: unless it is marked good, the bootloader **rolls back** to the image before it at the next restart.
- **HELLO** is the Port A message in which each board announces its build's version to the other.
- A **bench build** is a local build from a checkout, on no channel. A **bench push** sends the web app alone to a sidekick ([sidekick.md](sidekick.md), **The bench push**).

The flow, end to end: the browser reads the manifest of the station's channel over HTTPS and compares it with the version each board reports. When the operator taps **Update**, the browser hands the sidekick a plan: each image's address, size, hash and version. The sidekick tells the main board an update is running, downloads that board's image over plain HTTP into its spare slot, checks it against the plan and sends it down Port A. The main board checks it, restarts into it, and keeps it once it has heard from the sidekick. Last, the sidekick downloads its own image, which carries the web app, checks it and restarts into it on trial.

| Part | What its document covers | Where |
| --- | --- | --- |
| The sidekick | The request, the download, the checks, staging, the trial, and the transfer down Port A; `/update`, the way back when the app will not load | [sidekick.md](sidekick.md), **Firmware updates** |
| The sidekick's flash | Its flash layout | [sidekick.md](sidekick.md), **Hardware** |
| The main board | HELLO, the receiver, what `FW_END` checks, the trial, and the hold on transmit | [main_board.md](main_board.md), **Firmware updates** |
| The web app | Settings › Software update, from the plan to the result | [webapp_settings.md](webapp_settings.md), **Settings › Software update** |
| Publishing | The channels, the manifests, the images and release notes | [RELEASE_PROCESS.md](../RELEASE_PROCESS.md) |
| First install and recovery | The Web Serial flasher on the downloads page, which writes a full merged image over USB | [sidekick.md](sidekick.md), **First install**; [main_board.md](main_board.md), **Two USB-C ports** |

## Constraints

Every update works within four constraints.

- **No TLS and no signing on the device.** Trust comes from the browser's HTTPS fetch of the manifest ([system.md](system.md), **The inversion** and **Why not signing**).
- **An update starts only by an operator's action in the app,** never remotely and never by itself (maintainer, 2026-11-12).
- **One update, as the operator sees it** (maintainer, 2026-11-12). The app, the main board and the sidekick are parts of it. They are named in its progress and in a failure, and nowhere else are they offered or described apart.
- **The main board has no network.** Its Ethernet port is used only as a private cable to an HL2 radio ([main_board.md](main_board.md), **Ethernet**), so its image reaches it over Port A.

## Decided

These are the decisions the update is built on, grouped by what they govern. Whatever starts an update, it is one request to the sidekick, `POST /api/fw/start`.

### How an update runs

**The sidekick downloads images itself,** not the phone. That keeps one download path, not two (**Why not**, The phone relays the image).

**Nothing transmits during any step of an update** (maintainer, 2026-11-12). The decision followed a bench session in which a CQ, a general call for contacts, went out through a 79 s transfer. From the operator's tap to the end, the main board holds transmit off and ends its queue of contacts in progress and waiting. Reception is not stopped, though the main board decodes nothing while its own image is written to flash ([main_board.md](main_board.md), **Firmware updates**). The operator starts again afterwards.

**The main board switches the radio off before it restarts, and nothing checks for one.** A QMX left on through the restart may not connect again until it is switched off and on. The board therefore sends the QMX its power-off command, `PS0;`, before restarting, and the operator switches the radio back on (maintainer, 2026-11-27). Nothing checks whether a radio is attached, because such a check was built twice and both times cost more than it was worth ([main_board.md](main_board.md), **Firmware updates**).

### Two boards, one update

**The boards update together** (maintainer, 2026-11-12). **Update** is offered only when a main board is linked and the sidekick has internet, and it takes every part that differs to the published build. Nothing is offered for part of a station. A sidekick with no main board is not updated over the air at all, and USB is the way out.

The app enforces this rule, not the sidekick. The sidekick itself takes a request for one board, which is how the bench tool installs a bench build.

**When both boards need updating, the main board goes first,** while the sidekick still speaks its protocol. The order also settles what a failure costs. Two boards cannot be made atomic, since each installs and restarts by itself:

- If the main board's update fails, nothing has changed.
- If the sidekick's update then fails, the next **Update** finishes it.

**The `FW_*` messages are frozen across `PORTA_PROTO_VERSION` bumps,** together with HELLO, the action that says an update is running, and the frame itself. Any two builds from protocol version 15 on, the version that defines these messages, can therefore carry an update between them.

**A main-board image counts as good** once the Port A handshake with the sidekick completes after its restart, which is when the sidekick's HELLO reaches the new image. Otherwise the bootloader rolls back. The update is reported done only when the version the board then reports equals the manifest's.

### Channels and versions

**Two channels, stable and dev.** A version carries its commit after a `+`:

| Build | What it is | Its version | Example |
| --- | --- | --- | --- |
| Stable | A `v*` tag, cut by hand | Semver, then the commit | `0.1.0+ab12cd3` |
| Dev | Every firmware build CI publishes from `main` | `b` and `main`'s commit count, then the commit | `b1234+ab12cd3` |
| Local | A bench build | The commit's SHA alone | |

A local build reports its SHA alone even at a tagged commit, so a bench build is never taken for a release. The boards compare versions as opaque strings, so the version scheme asks nothing of them.

**A station's channel is read from its main board's version,** with no stored setting: a semver version is stable, and anything else is dev. Within a channel only a newer build is offered. A part running something from outside the channel, such as a bench build, is offered the channel's build.

**An operator switches channel from Settings,** to an older build included. Settings names the station's channel and offers the other, for example "Switch to Stable (0.1.0)". A switch is the one Update, run against the other channel's manifest whatever its build number, and the review says when that build is older. Because the main board updates first, a switch that fails halfway already reads as the new channel, and the next Update finishes it.

**Each channel has its own manifest file,** owned by one CI job, so no job rewrites part of another's. The stable manifest records its commit's build number, which orders versions across the channels, and it carries the release notes.

**Every release has a note for operators, shown before they update** (maintainer, 2026-11-14 and 15). An update can remove or change what an operator uses, and a version number says nothing of that ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Release notes**).

**A stable tag goes only on a commit whose dev build was published:** both boards' dated OTA images for it are on the mirror, the host CI publishes to. The release script refuses first, and the tag's CI job refuses before it publishes, so a tag pushed by hand cannot pass. A stable release is then code that could be run as a dev build first.

**A field result is recorded by commit, and counts for every build of that commit:** local, dev or stable. A field result is the outcome of a check run on hardware. No check needs a build from CI except the check of the stable channel itself, which runs on real tags.

**The first stable tag, `v0.1.0`, is the first beta.** A beta is a named build for testers. It does not promise that an update keeps settings or a log, in either direction. That promise starts at 1.0 ([release-1-0.md](../roadmap/release-1-0.md#n75z)), so until then an older build may meet files a newer one wrote.

### Flash, and where the app lives

**A partition table changes over the air in one case: `storage` takes more of the main board's flash.** `storage` is the partition that holds the station's settings and log. The firmware carries the table and writes its one sector once the image is kept. A power cut inside that write costs a table written over USB, with the log untouched ([main_board.md](main_board.md), **Flash layout**). The sidekick's table is final ([sidekick.md](sidekick.md), **Hardware**).

**A USB flash is a full wipe** (maintainer, 2026-11-15). It is for a new setup or a full recovery ([sidekick.md](sidekick.md), **First install**). Every other update is over the air.

**The web app is part of the sidekick's image** (maintainer, 2026-11-15). The two are one artifact that updates, confirms and rolls back together, and a first install needs no internet ([sidekick.md](sidekick.md), **Web root**). **An app change therefore reaches a dev station as a sidekick update.** It reflashes the main board too, since every board whose version differs is offered. The cost is accepted until it bites.

**A bench push replaces the image's app only on the image it was pushed onto, and never on a release,** so any firmware change returns a station to its image's app ([sidekick.md](sidekick.md), **The bench push**).

**The sidekick has no filesystem:** it has two firmware slots, and its settings in NVS, ESP-IDF's key-value store ([sidekick.md](sidekick.md), **Hardware**). The station's data is the main board's.

**In the code**

| What | Where |
| --- | --- |
| The bench tool, which sends a one-board request | `webapp/tools/install_firmware.py` |
| The frozen messages, and the note that freezes them | `PORTA_MSG_FW_BEGIN`, `PORTA_MSG_FW_CHUNK`, `PORTA_MSG_FW_END` and the v15 note above `PORTA_PROTO_VERSION`, `components/porta_proto/include/porta_proto.h` |
| Keeping a main-board image or rolling back | `porta_fw_confirm_decide()`, `components/porta/porta_fw_rx.c` |
| Reading a station's channel from the main board's version | `channelOf()`, `webapp/app/updates.js` |
| The release script, which refuses a commit with no published dev build | `tools/cut_release.py` |

## Why not

Approaches turned down, and why, with what would reopen each where something would.

### The phone relays the image

The browser would download each image and upload it to the sidekick, which would let an update run wherever the phone has cellular, even in AP mode, when the sidekick serves an access point of its own and has no internet.

Size is not what stops it. Safari cannot stream a request body, so the page would hold the image as a Blob, and at about 1 MB it can. The page could read the image from `/download/*`, which already allows CORS, and the manifest's hash would still authenticate it. Uploading it into the spare slot takes seconds, as the bench push already does with the app's pack, the built app as one file. After that a main board's transfer runs without the page.

What stops it is the second image. There is one spare slot, so the page must stay alive through the main board's transfer and restart, about two minutes, before it can send the sidekick's image, and iOS suspends a page when its screen locks. Whether Safari's Screen Wake Lock keeps a Home Screen app awake that long has not been measured. It would also be a second download path to maintain.

In the field, the way is the phone's hotspot. Joining it replaces the home network's credentials, since the sidekick stores only one network (several saved networks is idea [B77](../roadmap/ideas.md#B77)).

Reopen after a field session where the hotspot was not enough. The first slice is relaying one image into the spare slot, with the two-board sequence tested on an iPhone before anything more.

### Other ways to reach an image

- **IP over Port A** (PPP, NAPT on the sidekick, lwIP and HTTP on the main board): a redesign of Port A that costs RAM on the main board and runs slower than raw chunks on the same wire. It would also let a main board download for itself, which is the unattended-update trigger for reopening signing. Reopen if a main board needs the network for something continuous that cannot be handed down over Port A.
- **The P4 on its own Ethernet:** not a path this project uses ([main_board.md](main_board.md)). The port carries only an HL2 radio.
- **TLS on the sidekick:** not needed while the host serves plain HTTP ([sidekick.md](sidekick.md), **Why the sidekick has no TLS**). Reopen if the host ever forces HTTPS, and measure the handshake's heap cost first, since the sidekick has no PSRAM.

### Other homes for the app and its data

- **The sidekick downloads the app bundle and switches it in after the firmware confirms:** that takes a downloader, staging and a second copy to roll back to, all of which the bootloader gives an app inside the image.
- **A data partition on the sidekick,** for the app or for a store of park and summit references: with the app in the image it would exist for the store alone. The station's data is the main board's ([activator-mode.md](../roadmap/activator-mode.md), **Decided**).
- **App-only publishes sent to dev stations through the bench push,** to spare them a sidekick update: it would bring back a relay through the phone and the app's publishing. Each published app would also have to name the one firmware build it goes with.

### What the app shows

- **An "Update available" line on Operate, the operating screen, or a banner:** Operate has none (operator decision 2026-10-25). The Settings tab's dot is the notice, and the progress sheet covers the radio bar on a phone following an update.
- **A time left on the transfer:** the progress shows a percentage only.
