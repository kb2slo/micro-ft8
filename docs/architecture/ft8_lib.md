# `ft8_lib`: the vendor boundary

`ft8_lib` is third-party protocol code. We pin it, wrap it, and keep our changes to it in a shape its authors would recognise.

## Layout

* **The pin** is the git submodule `components/ft8_lib/vendor` → [kb2slo/ft8_lib](https://github.com/kb2slo/ft8_lib), a fork of [kgoba/ft8_lib](https://github.com/kgoba/ft8_lib) (Karlis). Its `master` is Karlis's plus our protocol commits, and is what the pin tracks. Clone this repo with `--recurse-submodules`.
* **A change for Karlis** is a topic branch off his `master` holding only that change, opened as a pull request on `kgoba/ft8_lib`, and cherry-picked onto our `master` for the pin.
* **Our wrappers** live in `components/ft8_lib/`, outside the submodule: `common/fft_wrapper`, `common/monitor` (static BSS arenas), the IDF `CMakeLists.txt`, and `common/stpcpy_compat` (Windows host builds only). Do not compile `vendor/common/monitor.c`.
* **Protocol patches** are rebaseable commits on `kb2slo/ft8_lib`: Wei's Field Day (`d8a41e6`, `bb3d94d`, also [kgoba#54](https://github.com/kgoba/ft8_lib/pull/54)) and DXpedition type 0.1 (`5d095f4`). Nonstd is already upstream (`9fec6ca`). Do not push DXpedition onto Wei's `master` or onto #54.

## Rules

* Karlis's files look like Karlis's files. Do not clang-format, re-indent or restructure the tree. ESP glue goes in our wrappers, never into the fork.
* Contribute back only Karlis-shaped fixes (correctness, protocol). Never "make it compile on ESP32-S3".
* **Wei patches his in-tree copy, not `wcheng95/ft8_lib`.** That repo is stale at `bb3d94d` (2026-03) and fully absorbed into the pin; his live protocol work lands in his Mini-FT8's [`components/ft8_lib/ft8/`](https://github.com/wcheng95/Mini-FT8/tree/main/components/ft8_lib/ft8), which has no submodule. His fixes reach us only by porting them by hand into the fork (the first was a telemetry-decode stack overflow, fixed 2026-09-08). The session-start watch in [maintainer/upstream.md](../maintainer/upstream.md) diffs his tree against the pin.

## Bumping the pin

1. `git -C components/ft8_lib/vendor fetch origin`
2. `git -C components/ft8_lib/vendor fetch https://github.com/kgoba/ft8_lib.git master`
3. Diff Wei's in-tree [`components/ft8_lib/ft8/`](https://github.com/wcheng95/Mini-FT8/tree/main/components/ft8_lib/ft8) against the pin ([maintainer/upstream.md](../maintainer/upstream.md)) and port anything of his by hand.
4. Three-way merge Karlis into the fork: `git -C components/ft8_lib/vendor merge FETCH_HEAD`. Keep protocol commits rebaseable.
5. Push the fork, then move the pin: `git add components/ft8_lib/vendor`.
6. **The goldens gate the pin.** `tx_e2e` golden RX, encode and `ft8code_golden` (below) must be green before the pin moves. Goldens fail → no bump.

## Against WSJT-X's `ft8code`

Our decoder and our encoder share the fork's message code, so a packing fault decodes cleanly here and no decode test sees it. `tests/tx_e2e/test_ft8code_golden.cpp` holds both to WSJT-X instead: for each message in `tests/tx_e2e/ft8code_golden/messages.txt`, the 77 bits and the tones we send against what `ft8code` and `ft4code` print, and what we unpack from WSJT-X's bits against what WSJT-X unpacks. The reference output is committed (`ft8code.txt`, from WSJT-X 3.0.0-rc1), so the test needs no WSJT-X; `gen_ft8code_golden.py` beside it writes it again.

* **The messages** are what autoseq sends (a CQ and its modifiers, the five messages of a QSO), calls at the edges of the standard form, `/P` and `/R`, a QSO with a compound call from each side as the WSJT-X User Guide has it, free text, and `ft8code`'s own examples of what we only receive.
* **Where we differ is listed in the test, `kExceptions`,** each with what we do and what it costs; a difference not listed fails, and so does a listed one that has come to match. **None is a decision** ([AGENTS.md](../../AGENTS.md), **WSJT-X is the on-air standard**): each is the fork's, and stands until the fork is fixed or the difference is decided and recorded here.
* **Every message of a QSO between standard calls matches but one: RR73,** which goes out as a report code where WSJT-X sends the grid RR73. Each reads the other's as RR73.
* **What WSJT-X makes of our form** is not something the test can check. `tests/tx_e2e/build/ours_wav "<message>" out.wav` writes a message as we pack it, as audio for `jt9 -8`.

