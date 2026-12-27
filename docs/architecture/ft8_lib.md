# `ft8_lib`: the vendor boundary

micro-FT8 does not implement the FT8 protocol itself: a third-party C library, `ft8_lib` by Karlis Goba, encodes every message the station sends and decodes every message it hears. It is code we merge from and contribute back to, so we pin it, wrap it, and keep our changes to it in a shape its authors would recognise.

**Terms.** FT8, FT4, QSO and autoseq are defined in [system.md](system.md), **Terms**. This document adds four:

- **The fork** is our fork of Karlis's repository, and **the pin** is the commit of the fork that this repository's git submodule records.
- **Wei** (Wei Cheng) wrote [Mini-FT8](https://github.com/wcheng95/Mini-FT8), which micro-FT8 began as a fork of and which carries a copy of the library.
- **WSJT-X** is the reference FT8 program and the on-air standard. `ft8code` and `ft4code` are its tools that print how a message is packed, and `jt9` is its command-line decoder.
- A **standard call** fits the usual packed form (`K1ABC`), and a **compound call** has a prefix or a suffix across a slash (`PJ4/K1ABC`).

## Layout

The library is a git submodule, `components/ft8_lib/vendor`, and our wrappers sit beside it in `components/ft8_lib/`. Clone with `--recurse-submodules`, because a plain clone leaves the submodule empty.

### The pin

The submodule points at the fork, [kb2slo/ft8_lib](https://github.com/kb2slo/ft8_lib), a fork of Karlis's [kgoba/ft8_lib](https://github.com/kgoba/ft8_lib). The pin tracks the fork's `master`, which is Karlis's `master` plus these commits:

| Commits | What they add |
| --- | --- |
| `d8a41e6`, `bb3d94d` | **Protocol patch.** Wei's support for ARRL Field Day, a contest whose exchange has a separate message type. Also pull request [kgoba#54](https://github.com/kgoba/ft8_lib/pull/54). |
| `5d095f4` | **Protocol patch.** DXpedition type 0.1, a message that signs off one caller and sends a report to the next. |
| `f211146` | The C library's `stpcpy` in place of a Mini-FT8 compatibility header. |
| `754d217` | Wei's fix for a stack overflow in decoding a telemetry message, which carries raw data as hex digits. |
| `3124b50` | A count of LDPC error-correction iterations, the unit of the decode's budget ([decode.md](decode.md)). |

A protocol patch adds a message type, and is kept as a rebaseable commit on `kb2slo/ft8_lib`. Non-standard callsigns need no patch: they are already in Karlis's `master` (`9fec6ca`). Do not push the DXpedition commit onto Wei's `master` or onto pull request #54.

### A change for Karlis

A change meant for Karlis is a topic branch off his `master` that holds only that change. It is opened as a pull request on `kgoba/ft8_lib`, and cherry-picked onto the fork's `master` for the pin.

### Our wrappers

Our wrappers are four files outside the submodule that fit the library to our boards and our build. One replaces a file of the library: the monitor, which turns audio into the waterfall (a spectrogram) that the decoder searches. The library's monitor allocates from the heap, and ours works in buffers its caller hands it, static ones on the device ([memory.md](memory.md), **A channel's buffers**). Do not compile the library's monitor, `components/ft8_lib/vendor/common/monitor.c`.

**In the code**

| What | Where |
| --- | --- |
| The FFT wrapper | `components/ft8_lib/common/fft_wrapper.c` |
| Our monitor | `components/ft8_lib/common/monitor.c` |
| The build file for ESP-IDF | `components/ft8_lib/CMakeLists.txt` |
| `stpcpy`, for host builds on Windows only | `components/ft8_lib/common/stpcpy_compat.c` |

## Rules

These rules govern what goes into the fork, `kb2slo/ft8_lib`, and what goes back to Karlis.

- **Karlis's files look like Karlis's files.** Do not run clang-format on the tree, re-indent it or restructure it. ESP glue, the code that fits the library to our ESP32 boards, goes in our wrappers and never into the fork.
- **Only Karlis-shaped fixes go back.** Contribute back a fix of correctness or of the protocol, the kind Karlis would make himself. Never a change of the kind "make it compile on ESP32-S3".

### Wei patches his in-tree copy, not `wcheng95/ft8_lib`

Wei's fork, `wcheng95/ft8_lib`, is stale: it stops at the later of the two Field Day commits above (2026-03), and the pin has absorbed all of it. His live protocol work lands in Mini-FT8's copy, [`components/ft8_lib/ft8/`](https://github.com/wcheng95/Mini-FT8/tree/main/components/ft8_lib/ft8), which has no submodule.

His fixes therefore reach us only by a port by hand into the fork. The first was the telemetry fix, on 2026-09-08. The watch that starts each maintainer session diffs his tree against the pin ([maintainer/upstream.md](../maintainer/upstream.md)).

## Bumping the pin

Bumping the pin moves the station to a newer commit of the fork, and tests in `tests/tx_e2e` gate the last step.

1. Fetch the fork: `git -C components/ft8_lib/vendor fetch origin`
2. Fetch Karlis's `master`, which git leaves in `FETCH_HEAD`: `git -C components/ft8_lib/vendor fetch https://github.com/kgoba/ft8_lib.git master`
3. Diff Wei's in-tree [`components/ft8_lib/ft8/`](https://github.com/wcheng95/Mini-FT8/tree/main/components/ft8_lib/ft8) against the pin, as [maintainer/upstream.md](../maintainer/upstream.md) describes, and port anything of his by hand.
4. Three-way merge Karlis into the fork: `git -C components/ft8_lib/vendor merge FETCH_HEAD`. Keep the protocol commits rebaseable.
5. Push the fork.
6. Move the pin, subject to the gate below: `git add components/ft8_lib/vendor`

### The goldens gate the pin

A golden is a committed reference that a test compares against. Three tests must be green before the pin moves: the decode of the committed golden WAV files, the encoder test, and the comparison with WSJT-X in the next section. Their ctest names are `golden_rx`, `l1_encoder` and `ft8code_golden` (`tests/tx_e2e/CMakeLists.txt`). If one fails, the pin stays.

## Against WSJT-X's `ft8code`

One test, `tests/tx_e2e/test_ft8code_golden.cpp`, holds the library's message packing to WSJT-X. Our decoder and our encoder share the fork's message code, so a packing fault decodes cleanly here and no decode test sees it.

For each message in a committed list, the test compares the 77 bits the message packs into, and the tones we send for them, with what `ft8code` and `ft4code` print. It also compares what we unpack from WSJT-X's bits with what WSJT-X unpacks. The reference output is committed, as WSJT-X 3.0.0-rc1 wrote it, so the test needs no WSJT-X. The script that writes it again does.

### The messages

The list starts with what autoseq sends: a CQ and its modifiers, such as `CQ POTA`, and the five messages of a QSO. It adds calls at the edges of the standard form, the portable and rover suffixes `/P` and `/R`, a QSO with a compound call from each side as the WSJT-X User Guide has it, free text, and the examples `ft8code` prints of messages we only receive.

### Where we differ from WSJT-X

Every difference is listed in the test, in `kExceptions`, with what we do and what it costs. An unlisted difference fails the test, and so does a listed one that has come to match.

**None is a decision** under the repo's rule that we differ from WSJT-X on the air only by a recorded one ([AGENTS.md](../../AGENTS.md), **WSJT-X is the on-air standard**). Each is the fork's behaviour, and stands until the fork is fixed or the difference is decided and recorded here.

Every message of a QSO between standard calls matches but one: RR73, which acknowledges a report and signs off. Ours goes out as a report code, where WSJT-X sends the grid RR73. Each reads the other's as RR73.

### What the test cannot check

The test cannot check what WSJT-X makes of a message in our form. A small tool writes a message as we pack it, as audio for `jt9 -8`: `tests/tx_e2e/build/ours_wav "<message>" out.wav`.

**In the code**

| What | Where |
| --- | --- |
| The messages | `tests/tx_e2e/ft8code_golden/messages.txt` |
| The reference output | `tests/tx_e2e/ft8code_golden/ft8code.txt` |
| The script that writes it | `tests/tx_e2e/ft8code_golden/gen_ft8code_golden.py` |
| The audio tool | `tests/tx_e2e/ft8code_golden/ours_wav.cpp`, built as `ours_wav` |
