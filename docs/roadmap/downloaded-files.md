# Files the operator downloads (epic ybb9)

A station keeps files its operator chose to download: published beside the releases, fetched as an update is, stored on the main board, listed with their size and deleted from Settings. The first is a list of US AM broadcast stations, which lets Listen name what it hears and show a band it cannot see whole. Asked for by the maintainer, 2026-12-23, after an evening on medium wave: a strong local station went unlisted until tuned to, and the band is three times wider than one HL2 receiver.

## Goal

1. **The station stores a file the operator asked for,** downloaded as firmware is, and every phone that opens the station reads the same copy, with no internet at the time.
2. **Listen uses the US AM station list when it is there:** a station's call and city beside its carrier, the whole band as a list, and channels known to be occupied shown though weak. Without the file Listen works as it does today.
3. **Settings › Manage storage shows what the station holds and lets the operator delete it:** each downloaded file and its size, and the QSO log.

The epic ends when all three hold on `main` and the maintainer has downloaded the list, used it and deleted it on a station.

## Constraints

* **Nothing downloads by itself.** A file arrives because the operator tapped its download, and is replaced because they tapped again.
* **The QSO log is never crowded out.** Downloaded files have a cap of their own on the main board's `storage`, and a download that would pass it is refused before it starts.
* **The firmware stores and serves bytes.** It checks a file's size and hash and knows nothing of what is inside; the page reads the list and does the matching. A new kind of file needs no new firmware.
* **No TLS on the device,** as for firmware ([updates.md](../architecture/updates.md)): the page reads the manifest over HTTPS, the sidekick fetches the file over HTTP and the hash is checked.
* **Experimental with Listen.** Not in the getting-started sheets and not a reason to hold 1.0 ([release-1-0.md](release-1-0.md)).
* **The list is facts from a public record,** built by a script committed here; no other project's database is copied.

## Decided

* **A general store, not one for this list** (maintainer, 2026-12-23): files have a name, a date, a size and a hash, and the store treats them alike.
* **On the main board,** not in the browser: a browser's storage is one phone's, and in the field the phone on the sidekick's own network has no internet to fetch a copy with.
* **The download is an action on the Listen page** ("Download US AM stations"), where the list is used; deleting is in Settings › Manage storage (maintainer, 2026-12-23).
* **Manage storage covers the QSO log too** (maintainer, 2026-12-23). What it offers for the log is **Open**.
* **The list is rebuilt quarterly and on demand,** by a workflow of its own, not by a release: stations change slowly, and a list must not wait on firmware. A build publishes only if it passes its checks: every row parses, the count is within a few percent of the last published, and long-lived stations are present (WSM on 650 kHz, WLW on 700 kHz).
* **A published file's name carries its date,** so a manifest never points at bytes that changed under it. The file carries the same date inside, and Listen says when the manifest has a newer one; the operator chooses whether to fetch it.

## Design

**The published file.** A script reads the FCC's public AM records and writes one compact file: per station its frequency, call, city and state, coordinates, day and night power, and whether it is licensed for the night. The workflow publishes it to the release host with a manifest entry (name, date, size, SHA-256), as an image is published ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md)). The file's size, measured, sets the store's cap.

**The store.** A directory on the main board's `storage`. The page reads the manifest and asks the sidekick to fetch a file; the sidekick streams it to the main board over Port A in chunks, as an image goes; the main board writes it under a temporary name, checks size and hash, then renames it over the old copy, so a failed download leaves the old file. Open reads list the files and return one's bytes; a download and a delete are token-guarded writes.

**Listen with the list.** The page fetches the file once when Listen opens and keeps it for the session. From the station's grid it works out which stations are near enough to be heard by day and which by night. A carrier in the waterfall takes the name of the nearest-listed station on its channel; a channel with a listed station nearby is listed at a lower threshold than an unknown one; scanning visits listed channels first; a list of the whole band, sorted by frequency or by distance, tunes on a tap, which is how a band wider than the receiver is browsed.

**Manage storage.** A Settings page: the space in use and free, each downloaded file with its date, size and a Delete, and the QSO log's size.

## Children

In order. [u2hu](#u2hu) is the row in the index.

* <a id="u2hu"></a>**u2hu: the US AM station list is built and published.** The script, its checks, the workflow and the manifest entry of **The published file**; its first job is choosing which FCC source to read and what one row holds. **Done-when:** a host test builds a list from a committed sample of the source and refuses a sample that fails each check; the workflow has published a dated file and its manifest entry to the release host, and the file's size is written into this epic. **Lands in:** [RELEASE_PROCESS.md](../RELEASE_PROCESS.md) (publishing a file), `tools/` beside the script (the format).
* <a id="btqb"></a>**btqb: the main board stores a downloaded file.** **The store**, with its cap. **Done-when:** host tests store a file, refuse a wrong hash and a file over the cap keeping the old copy, read it back and delete it; a browser test downloads from a simulated host, sees the file listed and deletes it; on a station, a download with the network pulled mid-way leaves the old file (field). **Lands in:** [main_board.md](../architecture/main_board.md) (the store and its cap), [sidekick.md](../architecture/sidekick.md) (the routes), [updates.md](../architecture/updates.md) (what the download shares with an update).
* <a id="eb5a"></a>**eb5a: Listen uses the station list.** The download action and **Listen with the list**. **Done-when:** node tests name a carrier, order a scan and pick day or night from a sample list and a grid; browser tests show Listen unchanged without the file, the download action, names after it, and the note when the manifest is newer; the maintainer hears named stations on medium wave by day and by night (field). **Lands in:** [listen.md](../architecture/listen.md), the site's Listen text.
* <a id="y9ph"></a>**y9ph: Settings › Manage storage.** **Manage storage**, and for the log what **Open** settles. **Done-when:** a browser test shows the sizes, deletes a file and sees the space return; [webapp.md](../architecture/webapp.md) and the site updated. **Lands in:** [webapp.md](../architecture/webapp.md) (**Settings**), [logging.md](../architecture/logging.md) (what managing the log does).

## Later

* **Shortwave broadcast schedules:** they change twice a year and by the hour, so a file fetched each season, or read live by the page when the phone has internet.
* **Other countries' medium wave lists,** each a file of its own.
* **Other files:** a callsign prefix table, POTA and SOTA references for an activation with no internet ([activator-mode.md](activator-mode.md)).
* **A survey that steps the receiver across a band** and lists what it found, with or without the list.

## Open

* **What Manage storage does for the QSO log** (maintainer): show its size only, delete days already exported, delete all behind a confirmation, or a limit that drops the oldest. The log is the one thing on the station that cannot be fetched again.
* **The cap,** once the file's size is known, and whether it is fixed or a share of what the log leaves free.
* **Whether the file is compressed,** and by what the page can undo without a library.
* **Day and night:** from the station's clock and grid alone, or shown both ways and left to the ear.

## Why not

* **In the firmware image:** every station would carry it, a correction would wait on a release, and the app's size budget would pay for a list most operators never open.
* **In the browser's storage:** see **Decided**; each phone would need its own copy, fetched where there may be no internet.
* **Matching on the main board:** it would put the list's format in firmware, and the page already has the grid and the carriers.
* **Fetching the FCC's records from the page as needed:** it needs internet at the moment of listening, and the FCC's service is not ours to load.
