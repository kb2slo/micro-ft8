# Release 1.0 (epic eu2t)

The first release from which an update keeps the operator's settings and log; the betas before it, `0.x` tags from `v0.1.0` on, promise nothing across an update ([AGENTS.md](../../AGENTS.md), **Before 1.0: do not carry the past**; [RELEASE_PROCESS.md](../RELEASE_PROCESS.md)). Rows: [n75z](#n75z), [dfd7](#dfd7), [pn83](#pn83) ([ROADMAP.md](../ROADMAP.md)).

## Goal

**An operator who is not the maintainer unboxes it, sets up from the printed sheet, completes a QSO, and updates over the air.** Then `v1.0.0` is cut.

## Constraints

* **After 1.0 an update keeps the operator's settings and log.** What an update must keep is [n75z](#n75z)'s.
* **A partition table changes over the air only where a power cut costs no more than a USB flash,** and the stored data is not in the write: the one case is `storage` growing ([main_board.md](../architecture/main_board.md), **Flash layout**).
* **What 1.0 ships, we support.** A feature we will not support is removed before the tag, not shipped quietly.
* **We do not match WSJT-X on decode depth, and the site says so:** size, portability, low power and low cost, traded for decode depth. A number quoted goes in the site's **Experiments**, dated.

## Needs

What 1.0 is not cut without, in the order it is built. Rows other epics and the index own stay where they are: this list names them, it does not own them. What has shipped is not listed; it is in the architecture docs.

1. **The settings format:** `station.json` ([main_board.md](../architecture/main_board.md), **The settings file**), built, so the first update after 1.0 is not a migration.
2. **What an update must keep:** [n75z](#n75z).
3. **Tools as a menu of pages,** after the map became a tab: [f8xf](../ROADMAP.md#f8xf), so the sheet, the site's screenshots and the walk-through show the navigation 1.0 ships.
4. **A queued station brought to the top from its row:** [m7kp](smart-queue.md#m7kp).
5. **Why a reconnected QMX leaves its first queries unanswered:** [zybt](../ROADMAP.md#zybt)'s capture, and a fix decided from it.
6. **Field checks:** no [TEST_PLAN.md](../TEST_PLAN.md) Pending row on a path 1.0 claims (row [swsu](../ROADMAP.md#swsu)). Sorted 2026-12-07, these gate: on a phone along the setup path, a factory reset keeping the app, the sidekick's own network's name, password and button reset, the AP's eight clients, `micro-ft8.local` in both WiFi modes, the Saved page's **Open the app**, the browser keeping the app's scripts, Settings as a menu, and Main board not connected; the sidekick under load, its two rows; a QMX+ logging as QMX+. Not gating, and still owed: the HL2's two rows, the PROG console, the landing page's capture tool, the sidekick's batching measurement, and the activation cues' step at a real activation.
7. **The walk-through and the cut:** [dfd7](#dfd7), [pn83](#pn83).

**Wanted, not gating:** [qauk](../ROADMAP.md#qauk), [kkap](../ROADMAP.md#kkap), [ks5m](../ROADMAP.md#ks5m).

**Not in 1.0:** HL2 transmit and the park ([abkw](hl2-support.md#abkw), [kgyh](hl2-support.md#kgyh)); epic [I18](activator-mode.md) ([rrsp](activator-mode.md#rrsp) included); epic [qxy5](smart-queue.md) past [m7kp](smart-queue.md#m7kp); epic [u8mc](several-channels.md) past the channel chips (more than two channels, the CQ on any channel, a CQ on each of two channels); band conditions ([B80](../ROADMAP.md#B80), [znhm](../ROADMAP.md#znhm), [qdje](../ROADMAP.md#qdje)); a limit in front of the Worker's routes; [nxyk](ideas.md#nxyk), [syb2](ideas.md#syb2).

## Decided

* **1.0 is `v1.0.0`,** after the `0.x` betas that began at `v0.1.0` ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Cutting a versioned release**).
* **1.0 leads with FT8 and FT4 at once on a QMX** (epic [u8mc](several-channels.md), **FT8 and FT4 on one QMX**).
* **The HL2 ships receive only and labelled experimental;** the site pass says so ([pn83](#pn83)).
* **The space-weather card ships as it is** (maintainer, 2026-12-07); per-band conditions ([B80](../ROADMAP.md#B80)) replace it after 1.0.
* **No limit stands in front of the Worker's routes** (maintainer, 2026-12-07): the downloads, the QRZ relay and PSKReporter reporting share the free plan's 100,000 requests a day ([system.md](../architecture/system.md), **Third-party services**), the busiest day so far used 5,030 (2026-11-18), and the plan is raised if use grows. What is wanted is word when it nears, which an alert on the account gives ([maintainer/README.md](../maintainer/README.md), **Hosted services**).
* **Bug reports stay as they are** (maintainer, 2026-12-07): the issue template, which asks for both boards' versions, and the link and the email filled in with them on Help & about ([webapp.md](../architecture/webapp.md), **Settings › Help & about**). No report sent from the app through the Worker: it needs a token on the Worker and spam protection, and opens a public issue for the operator.
* **Port A may keep changing after 1.0.** Both boards update together, version pairing refuses a mismatched pair ([webapp.md](../architecture/webapp.md), **Settings › Software update**), and the `FW_*` messages are frozen ([updates.md](../architecture/updates.md), **Decided**). So a Port A message, the QSO row's 255 bytes included ([syb2](ideas.md#syb2)), is not part of [n75z](#n75z).

## Children

In order. Only the next is a row in the index.

* <a id="n75z"></a>**n75z: settle what an update must keep.** For each format an update reads (`station.json`, the QSO journal, the download manifest an older web app reads, the `FW_*` messages), its rule after 1.0, written beside the format in the doc that describes it; among them what an older build does with a journal larger than its buffer, now that `storage` has grown ([logging.md](../architecture/logging.md), **Sizes**), and with a band's channel list holding entries it does not read: it takes the first FT8 and the first FT4 entry (`band_lines()`, `station_file.cpp`), and a later build may write a second of either ([btnc](several-channels.md#btnc)). The tables are not this row's: the main board's grows only as [main_board.md](../architecture/main_board.md) (**Flash layout**) says, and the sidekick's is final, two 4,032 KB slots and no filesystem ([sidekick.md](../architecture/sidekick.md), **Hardware**). Nothing prints a build's sizes against its limits ([b5bh](ideas.md#b5bh)). **Done-when:** each format has its rule in its architecture doc; a host test reads a settings file and a log the previous build wrote. **Lands in:** [logging.md](../architecture/logging.md) and the doc that describes `station.json`; [RELEASE_PROCESS.md](../RELEASE_PROCESS.md) (what a release must keep).
* <a id="dfd7"></a>**dfd7: a stranger's walk-through.** After every row in **Needs** except the wanted ones. Someone who is not the maintainer, with the printed sheet and nothing else: flash, set up, a QSO, an OTA update. Each snag is fixed or becomes a row before [pn83](#pn83). **Done-when:** one run end to end with no step needing help (field). **Lands in:** [Getting started](../../webapp/getting-started.md) and the site where the run shows a gap; TEST_PLAN.
* <a id="pn83"></a>**pn83: cut v1.0.0.** The site pass (the tradeoff stated, the HL2 marked experimental and receive only, **Coming soon** and **Verified on the air** matching what ships); AGENTS.md's section on not carrying the past removed; `python3 tools/cut_release.py 1.0.0`; **Done-when:** the tag is published and the site says 1.0. **Lands in:** README (status), the site, AGENTS.md, RELEASE_PROCESS.md. This commit deletes this file and its Epics row.

## Open

* **When the conversion of daily files comes out** (`convert_or_create()`, `qso_log_store.cpp`; [logging.md](../architecture/logging.md), **The store on the main board**): it accepts a state only a beta before the store had. For [n75z](#n75z).
