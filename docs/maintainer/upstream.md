# Upstream watches (maintainer sessions)

Four watches, different cadences. Network fail → skip (any of them); do not interrupt an in-progress coding task.

## `ft8_lib` pin — every maintainer session

Scoped to the submodule pin ([architecture/ft8_lib.md](../architecture/ft8_lib.md)) only. General micro-FT8 firmware drift is the separate watch below, not this one. The pin has **two** parents and both need watching. `kb2slo/ft8_lib` is forked from Karlis; GitHub **Sync fork** stays off, since our `master` carries commits his does not.

**Karlis** — protocol upstream:

```bash
git ls-remote https://github.com/kgoba/ft8_lib.git refs/heads/master
git -C components/ft8_lib/vendor merge-base --is-ancestor <kgoba-sha> HEAD
```

If the submodule is missing, skip. If Karlis’s SHA **is** an ancestor of the pin, we already have him. If it is **not**, he moved.

**Wei** — the other parent. Do **not** watch `wcheng95/ft8_lib`: that repo is stale at `bb3d94d` (2026-03) and already fully absorbed into the pin. His protocol fixes land in Mini-FT8’s *in-tree* [`components/ft8_lib/ft8/`](https://github.com/wcheng95/Mini-FT8/tree/main/components/ft8_lib/ft8) instead, and reach us only by hand — his tree has no submodule, so merging `upstream/main` cannot move our pin:

```bash
git fetch https://github.com/wcheng95/Mini-FT8.git main
for f in $(git ls-tree -r --name-only FETCH_HEAD components/ft8_lib/ft8/ | sed 's|.*/ft8/||'); do
  diff -q <(git show FETCH_HEAD:components/ft8_lib/ft8/$f) \
          <(git -C components/ft8_lib/vendor show HEAD:ft8/$f) >/dev/null 2>&1 || echo "DIFFERS $f"
done
```

Expect `message.c` and `message.h` to differ by our own changes: the `stpcpy_compat` removal (`f211146`), and his telemetry-buffer fix (`491e757`) ported with named sizes; and `decode.c`, `decode.h`, `ldpc.c` and `ldpc.h` by the LDPC iteration count our decode budget reads (`3124b50`). Anything else is his.

**Why both.** Karlis’s master has not moved since **2025-08-23**, while the protocol fix worth having since then came from Wei (`491e757`). Watching only Karlis watches the quiet parent.

Then draft a Backlog row in chat. Do not commit it yet. Do not merge, bump the submodule, or open a kgoba PR in that turn. Done-when: written take (sync now / wait / drop). Sync uses [architecture/ft8_lib.md](../architecture/ft8_lib.md) **Bumping the pin** and is a separate Now. Goldens gate the pin. If a row for that SHA already exists, remind; do not duplicate.

## Wei's Mini-FT8 (`wcheng95/Mini-FT8`) — at least weekly

Watched, not tracked: no `upstream` remote exists, so the check below fetches Wei's `main` straight from its URL into `FETCH_HEAD` rather than a persistent remote-tracking branch.

**Last checked:** 2026-12-07 — nothing new on Wei's `main` since 2026-09-07 (`491e757`, ported by hand); his in-tree `ft8/` differs from our pin only by our own changes. No row drafted.

General drift, not just the `ft8_lib` files this repo shares with Wei's tree (that's the watch above).

```bash
git fetch https://github.com/wcheng95/Mini-FT8.git main
git log --oneline main..FETCH_HEAD
```

If the date above is more than **7 days** old, run it even though it repeats what might be a no-op week to week, and update the date (and the one-line finding) regardless of outcome — that line is the only record of when this last actually ran. Something worth taking → draft an Ideas/Backlog row in chat citing the commit, same discipline as the pin watch: do not merge, do not commit the date bump silently — say what you found first.

## QMX panadapter project (`SteffenLav/qmx-panadapter`) — at least weekly

**Last checked:** 2026-12-07 — v1.25.0 to v2.3.0 (2026-11-09 to 12-06), v2.1.0 on read from a summary of its notes, not the notes: v2.2.0 has its link-up wait for each radio answer, the ground of our row [zybt](../ROADMAP.md#zybt); v2.1.2 fixes a restart when the radio is unplugged during a USB reconnect; v2.2.0 adds USB hub support; v2.1.0 a second FT8 decode pass, about 20% more decodes by its count; v2.0.0 an RTTY page, and receive audio that broke up on a busy band (its rate was measured from what was read, not what arrived); nothing on POTA or SOTA. Earlier: v1.23.0 to v1.24.2 (to 2026-11-04): a CW page and CW TX offset, a WSPR fix; nothing on USB or heap. Its CW offset drives QMX split (`SP1;`, `FB`), measured on hardware: `FB` is refused once split is off, `SP0;` leaves the VFO mode at Split until `FR0;`, and `FB;` read back answers `FA`-prefixed per the manual ([radio.md](../architecture/radio.md), **TX timing on a QMX**). It runs FT8, FT4 and JS8 one at a time, retuning to each mode's dial. Earlier: v1.19.0 to v1.22.0 (2026-10-15 to 10-28): nothing on USB reconnect or heap; v1.19.0 asserts receive over CAT on every reconnect to the radio, in case it restarted keyed. Earlier: v1.16.9 to v1.18.0 (2026-09-30 to 10-12). **Its licence changed from MIT to GPL-3 on 2026-10-09**, for JS8's coding tables, which exist only in JS8Call. What it says about QMX CAT is in [architecture/radio.md](../architecture/radio.md). It is a shipping FT8/FT4 station on the **M5Stack Tab5 (ESP32-P4)**: QMX as a USB host (UAC audio + CAT), on-device FT8/FT4 decode and TX, a browser-streamed panadapter UI, ADIF logging with upload to QRZ/eQSL/LoTW/Cloudlog/Wavelog, POTA/SOTA activation logging, and live PSK Reporter/DX-cluster/POTA spotting. So much of it overlaps open roadmap work that what it finds is worth the maintainer's attention rather than an agent's judgment call.

Check for anything new via the repo's own version history ([`docs/version-history.md`](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/version-history.md) in that repo) rather than a git remote — it is not a fork parent, just a project worth watching for ideas:

```bash
gh repo view SteffenLav/qmx-panadapter --json pushedAt,description
```

If the date above is more than **7 days** old, look at what changed since the last check (the linked version history is newest-last) and update the date and one-line finding regardless of outcome. Insight, not code — do not port or copy from it without the maintainer's own read of the license and the code.

## Dependencies (`tools/dep_watch.py`) — every maintainer session

**Last checked:** 2026-12-07 — `espressif/usb_host_uac` 1.5.1 is out (ours 1.5.0) and `joltwallet/littlefs` 1.23.4 (ours 1.23.1); both bumped the same day. littlefs's registry changelog page was a 404, so its GitHub releases were read: 1.23.2 to 1.23.4 are fixes only (a `close()` that failed leaked heap and left the file busy; a closed descriptor read past the table; `readdir_r`'s error), LittleFS core and on-disk format unchanged, 2.11 and 2.1. Only the main board uses it (`components/storage_service`). The rest current; ESP-IDF stays on the 5.5 line; the 6.x line is row [B65](../roadmap/ideas.md#B65)'s. 2026-11-14: every pin current, `espressif/usb` 1.6.1 and `espressif/mdns` 1.15.1 included; a newer ESP-IDF 5.5 patch release is still out (the watch prints it), notes not read. 2026-11-13: `espressif/usb` 1.6.1 is out, released that day (ours 1.6.0, vendored): it fixes an assertion in `_buffer_parse()` on a channel error interrupt with no buffer executing, "seen on device disconnect on ESP32-P4", our QMX unplug path, and the guard we carried as a patch; bumped the same day, the patch dropped ([main_board.md](../architecture/main_board.md), **USB host stack**). A newer ESP-IDF 5.5 patch release is still out (the watch prints it), notes not read. 2026-11-12: nothing new since 2026-11-08: `espressif/mdns` 1.15.1 is out (ours 1.14.1); 1.15.0's fixes are on our responder; bumped 2026-11-13. A newer ESP-IDF 5.5 patch release is still out, notes not read. Otherwise current. 2026-11-01: first run, and everything behind was bumped the same day: `espressif/usb` 1.6.0 (vendored), `usb_host_cdc_acm` 2.4.1 (also in `test_apps/atoms3_qmx_host_poc`), `usb_host_uac` 1.5.0, `espressif/mdns` 1.14.1, `joltwallet/littlefs` 1.23.1 (sidekick and `components/storage_service`; LittleFS core and on-disk format unchanged, 2.11 and 2.1). Not bumped: ESP-IDF has a newer 5.5 patch release than ours (the watch prints it), release notes not yet read; a toolchain bump is its own decision.

The libraries we ship, watched the way the peer projects above are. Run it every maintainer session; `tools/roadmap_rows.sh health` counts the days since the date above and goes over budget past 14.

```bash
python3 tools/dep_watch.py
```

It lists every pin in our `idf_component.yml` files (a vendored copy by the version its manifest names), the ESP-IDF version in `tools/check.sh`, and the submodules, against the newest release, with the changelog link for each pin that is behind. For each one behind, read the changelog's Fixed entries since our pin. A fix on a path we use (USB, WiFi, mDNS, the file system, Port A) → draft a row in chat citing the entry. Anything else goes in the date line above as seen, not needed. Never bump a pin in the same turn as the check: a bump is its own change, proved on the hardware it runs on. An ESP-IDF bump is a toolchain change and its own decision.

Update the date and the one-line finding every run, whatever the outcome.

