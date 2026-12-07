# Release 1.0 (epic eu2t)

The first release from which an update keeps the operator's settings and log; the betas before it, `0.x` tags from `v0.1.0` on, promise nothing across an update ([AGENTS.md](../../AGENTS.md), **Before 1.0: do not carry the past**; [RELEASE_PROCESS.md](../RELEASE_PROCESS.md)). Rows: [w4hc](#w4hc), [xksa](#xksa), [n75z](#n75z), [dfd7](#dfd7), [pn83](#pn83) ([ROADMAP.md](../ROADMAP.md)).

## Goal

**An operator who is not the maintainer unboxes it, sets up from the printed sheet, completes a QSO, and updates over the air.** Then `v1.0.0` is cut.

## Constraints

* **After 1.0 an update keeps the operator's settings and log.** What an update must keep is [n75z](#n75z)'s.
* **A partition table changes over the air only where a power cut costs no more than a USB flash,** and the stored data is not in the write: the one case is [xksa](#xksa).
* **What 1.0 ships, we support.** A feature we will not support is removed before the tag, not shipped quietly.
* **We do not match WSJT-X on decode depth, and the site says so:** size, portability, low power and low cost, traded for decode depth. A number quoted goes in the site's **Experiments**, dated.

## Needs

What 1.0 is not cut without, in the order it is built. Rows other epics and the index own stay where they are: this list names them, it does not own them. What has shipped is not listed; it is in the architecture docs.

1. **Tries, a CQ's count apart from a QSO message's:** [xra8](../ROADMAP.md#xra8), first, so its keys exist before the settings file is settled.
2. **The settings format:** [mtd6](../ROADMAP.md#mtd6), so the first update after 1.0 is not a migration.
3. **`storage` grown to the rest of the flash, over the air:** [xksa](#xksa).
4. **What an update must keep:** [n75z](#n75z).
5. **The libraries 1.0 ships on:** [w4hc](#w4hc), before the bench work below.
6. **A main board restart clears what the page held:** [tuj3](../ROADMAP.md#tuj3).
7. **The CQ row:** [k6ke](../ROADMAP.md#k6ke).
8. **The map as a tab, then Tools as a menu of pages:** [h7zx](../ROADMAP.md#h7zx), [f8xf](../ROADMAP.md#f8xf), so the sheet, the site's screenshots and the walk-through show the navigation 1.0 ships.
9. **A queued station brought to the top from its row:** [m7kp](smart-queue.md#m7kp).
10. **Why a reconnected QMX leaves its first queries unanswered:** [zybt](../ROADMAP.md#zybt)'s capture, and a fix decided from it.
11. **Field checks:** no [TEST_PLAN.md](../TEST_PLAN.md) Pending row on a path 1.0 claims (row [swsu](../ROADMAP.md#swsu)). Sorted 2026-12-07, these gate: on a phone along the setup path, a factory reset keeping the app, the sidekick's own network's name, password and button reset, the AP's eight clients, `micro-ft8.local` in both WiFi modes, the Saved page's **Open the app**, the browser keeping the app's scripts, Settings as a menu, and Main board not connected; the sidekick under load, its two rows; a QMX+ logging as QMX+; and the main board's USB host stack, whose owed steps [w4hc](#w4hc)'s check takes over. Not gating, and still owed: the HL2's two rows, the PROG console, the landing page's capture tool, the sidekick's batching measurement, and the activation cues' step at a real activation.
12. **Bug reports from operators:** **Open**, below.
13. **The walk-through and the cut:** [dfd7](#dfd7), [pn83](#pn83).

**Wanted, not gating:** [qauk](../ROADMAP.md#qauk), [kkap](../ROADMAP.md#kkap), [ks5m](../ROADMAP.md#ks5m).

**Not in 1.0:** HL2 transmit and the park ([abkw](hl2-support.md#abkw), [kgyh](hl2-support.md#kgyh)); epic [I18](activator-mode.md) ([rrsp](activator-mode.md#rrsp) included); epic [qxy5](smart-queue.md) past [m7kp](smart-queue.md#m7kp); epic [u8mc](several-channels.md) past the channel chips (more than two channels, the CQ on any channel, a CQ on each of two channels); band conditions ([B80](../ROADMAP.md#B80), [znhm](../ROADMAP.md#znhm), [qdje](../ROADMAP.md#qdje)); a limit in front of the Worker's routes; [nxyk](ideas.md#nxyk), [syb2](ideas.md#syb2).

## Decided

* **1.0 is `v1.0.0`,** after the `0.x` betas that began at `v0.1.0` ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Cutting a versioned release**).
* **1.0 leads with FT8 and FT4 at once on a QMX** (epic [u8mc](several-channels.md), **FT8 and FT4 on one QMX**).
* **The HL2 ships receive only and labelled experimental;** the site pass says so ([pn83](#pn83)).
* **The space-weather card ships as it is** (maintainer, 2026-12-07); per-band conditions ([B80](../ROADMAP.md#B80)) replace it after 1.0.
* **No limit stands in front of the Worker's routes** (maintainer, 2026-12-07): the downloads, the QRZ relay and PSKReporter reporting share the free plan's 100,000 requests a day ([system.md](../architecture/system.md), **Third-party services**), the busiest day so far used 5,030 (2026-11-18), and the plan is raised if use grows. What is wanted is word when it nears: an alert on the account, not yet set (**Open**).
* **Port A may keep changing after 1.0.** Both boards update together, version pairing refuses a mismatched pair ([webapp.md](../architecture/webapp.md), **Settings › Software update**), and the `FW_*` messages are frozen ([updates.md](../architecture/updates.md), **Decided**). So a Port A message, the QSO row's 255 bytes included ([syb2](ideas.md#syb2)), is not part of [n75z](#n75z).

## Children

In order. Only the next is a row in the index.

* <a id="w4hc"></a>**w4hc: the libraries 1.0 ships on.** `espressif/usb_host_uac` to 1.5.1 (ours 1.5.0; released 2026-12-04: an abort when a device open fails, stream-start requests retried, two descriptor-parsing faults, a read past the sample-rate list; none matches a failure seen on our bench). `joltwallet/littlefs`'s changelog since 1.23.1 read (1.23.4 is out; its changelog page was a 404 on 2026-12-07), then bumped or the reason not to recorded: it holds the settings and the log an update must keep. ESP-IDF stays at v5.5.6 ([B65](ideas.md#B65)). The audio ring buffer stays in internal RAM: 1.5.1's option to put it in PSRAM would move 4,000 bytes (`kUacBufferSize`, `poe_p4/main/qmx_transport.cpp`) into memory the USB callback fills more slowly; worth trying only if the heap figures logged after a QMX disconnect ([memory.md](../architecture/memory.md)) show the largest block shrinking. Before the bench work 1.0 rests on, so each check runs once. **Done-when:** both boards build and the host tests pass; a station on the new libraries decodes, transmits and reconnects a QMX switched off and on, and reads back a settings file and a log written before the bump (field). **Lands in:** [main_board.md](../architecture/main_board.md) (**USB host stack**); [upstream.md](../maintainer/upstream.md)'s date line; TEST_PLAN Pending.
* <a id="xksa"></a>**xksa: `storage` takes the rest of the main board's flash, over the air.** `storage` grows from 3 MB to 7.9 MB, the 4.9 MB after it now unallocated (`poe_p4/partitions.csv`): about 34,000 QSOs for 13,000 ([logging.md](../architecture/logging.md), **Sizes**). The firmware carries the table; at start it compares the one on flash, and once its image is marked good and the radio is off, as an update's restart leaves it, rewrites the one 4 KB sector that holds it and restarts; the file system grows on mount (`grow_on_mount`, `esp_littlefs.h`); the journal's limit is read from the partition at runtime, its buffer static at the larger size ([memory.md](../architecture/memory.md)), so a board not yet rewritten runs the same build. ESP-IDF supports the rewrite as unsafe (its `examples/system/ota/partitions_ota`): a power cut inside the sector's erase and write leaves a board that needs the USB flasher, its `storage` untouched, which is the reflash every tester would otherwise be asked for. **First:** how a write to the table's region passes ESP-IDF's guard (`SPI_FLASH_DANGEROUS_WRITE`); if only by unguarding the bootloader too, back to the maintainer. No spare partition, no crash-dump partition, no factory image, and no slots for a second app: another mode is a mode in the one image, since changing apps is a restart, which strands a QMX ([qdcm](declined.md#qdcm)). After [mtd6](../ROADMAP.md#mtd6). **Done-when:** host tests hold the journal's limit at both sizes and the decision to rewrite; on a bench board the rewrite runs with a real log, which survives and reports the larger size; the sector's erase and write timed; a board whose table sector is deliberately corrupted is recovered with the USB flasher, its log intact; [main_board.md](../architecture/main_board.md) says how the table changes and what a power cut then costs. **Lands in:** [main_board.md](../architecture/main_board.md) (**Flash layout**, **Firmware updates**); [updates.md](../architecture/updates.md) (**Decided**); [memory.md](../architecture/memory.md); [logging.md](../architecture/logging.md) (**Sizes**); TEST_PLAN Pending.
* <a id="n75z"></a>**n75z: settle what an update must keep.** For each format an update reads (`station.json`, the QSO journal, the download manifest an older web app reads, the `FW_*` messages), its rule after 1.0, written beside the format in the doc that describes it; among them what an older build does with a journal larger than its buffer, once `storage` has grown ([xksa](#xksa)). The tables are not this row's: the main board's is [xksa](#xksa)'s, and the sidekick's is final, two 4,032 KB slots and no filesystem ([sidekick.md](../architecture/sidekick.md), **Hardware**). Nothing prints a build's sizes against its limits ([b5bh](ideas.md#b5bh)). After [mtd6](../ROADMAP.md#mtd6), which sets the settings file. **Done-when:** each format has its rule in its architecture doc; a host test reads a settings file and a log the previous build wrote. **Lands in:** [logging.md](../architecture/logging.md) and the doc that describes `station.json`; [RELEASE_PROCESS.md](../RELEASE_PROCESS.md) (what a release must keep).
* <a id="dfd7"></a>**dfd7: a stranger's walk-through.** After every row in **Needs** except the wanted ones. Someone who is not the maintainer, with the printed sheet and nothing else: flash, set up, a QSO, an OTA update. Each snag is fixed or becomes a row before [pn83](#pn83). **Done-when:** one run end to end with no step needing help (field). **Lands in:** [Getting started](../../webapp/getting-started.md) and the site where the run shows a gap; TEST_PLAN.
* <a id="pn83"></a>**pn83: cut v1.0.0.** The site pass (the tradeoff stated, the HL2 marked experimental and receive only, **Coming soon** and **Verified on the air** matching what ships); AGENTS.md's section on not carrying the past removed; `python3 tools/cut_release.py 1.0.0`; **Done-when:** the tag is published and the site says 1.0. **Lands in:** README (status), the site, AGENTS.md, RELEASE_PROCESS.md. This commit deletes this file and its Epics row.

## Open

* **Bug reports from operators** (before [dfd7](#dfd7)): the issue template (`.github/ISSUE_TEMPLATE/bug_report.yml`) already asks for both boards' versions, and the app's Help & about links to it, and emails them filled in ([webapp.md](../architecture/webapp.md), **Settings › Help & about**); left: whether it asks for an offloaded log, and whether a report sent from the web app through the Worker to a GitHub issue is wanted at all. The Worker path needs a token on the Worker and spam protection, and an issue is public, so the app shows the operator exactly what it will send. Settled in its own session; becomes a child when designed.
* **Word when the Worker nears its quota** (before [pn83](#pn83)): an email alert on the Cloudflare account at 70,000 requests in any 7 days, under the daily quota so one exhausted day trips it, and five times the busiest week so far (14,090). Account configuration, not code; not created on 2026-12-07, since the request for a rolling 7-day count was not found. Once it exists, [maintainer/README.md](../maintainer/README.md) says so.
