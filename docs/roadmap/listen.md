# Listen (epic awew)

Hear a band from the phone, on either radio: a waterfall of a stretch of it, the signals in it, and the audio of the one tapped. Rows: [wnw6](#wnw6) ([ROADMAP.md](../ROADMAP.md)). Taken ahead of the 1.0 backlog (maintainer, 2026-12-23).

## Goal

1. **Tools › Listen works on a Hermes-Lite 2 and on a QMX,** from the phone, with the station as it ships: nothing to install, no second program.
2. **It ships labelled Experimental,** in the app and on the site, and may change or go.
3. **A station that never opens it is unchanged:** FT8 and FT4 decode as before, and what Listen costs in image and in memory held while it is off is measured and written down.

The epic ends when all three hold on `main`. More modes, or listening beside FT8, are **Later** slices, each an idea of its own once this file is gone.

## Constraints

* **It never transmits.** Nothing in the Listen path can key the radio, on either radio, and the station refuses a CQ, a reply, Tune and a sweep while it runs.
* **Not in the getting-started sheets,** and not a reason to hold 1.0 ([release-1-0.md](release-1-0.md)): if a child is not done by then, 1.0 ships without the Tools row.
* **No GPL code.** KiwiSDR, OpenWebRX and Quisk were read for what a receiver offers; none of their code is copied.

## Decided

* **Listen takes the radio.** While it runs FT8 and FT4 are not decoded. The page asks again every 3 s, and the main board gives the radio back 20 s after the last request, so a page that vanishes cannot strand the station.
* **The work is on the main board;** the page draws and plays. Only a waterfall row five times a second and one signal's audio at 6 kHz cross Port A and WiFi, about 11 KB/s.
* **One task, a source for each radio:** the HL2 gives one receiver at 48 to 384 kHz; the QMX gives its 48 kHz I/Q, tuned by CAT with the dial 12 kHz above the centre.
* **The label is "Experimental",** a heading in Tools over the row, with a line saying Listen stops FT8 while it runs.

## Design

Built as a spike, off the roadmap, and run on both radios (bench, 2026-12-22 and 2026-12-23): branch `listen-spike`, whose `docs/architecture/listen.md` is the design and holds what was measured. Each child brings its part of that branch to `main` in a pull request of its own, with the part of that doc that describes it. The spike is not merged as it is: it is 6,500 lines over 59 files, more than one review holds.

### What a QMX hears, and what it says of it

From the QMX's operating manual for firmware 1_04_003 (read 2026-12-23) and the bench; none of it is built on.

* **The band table gives each band a range:** `Frequency min.` and `Frequency max.`, "the lower limit" and "the upper limit of this band definition" for a frequency commanded over CAT (manual 8.5). A band's column also names its band-pass filter (`BPF number`, 0 to 3) and its gain, so a frequency inside a range is heard through that band's filter. The table has 16 columns and the operator may add one: a broadcast band, say, with Transmit disabled, through whichever filter passes it. The main board reads the table's band names at link-up, not these rows ([radio.md](../architecture/radio.md), **The QMX's settings, read at link-up**).
* **System config has `RX outside band`,** OFF as shipped: the tuning knob then stops at the edges of the bands that `Band limits` allows, and 60 m is channelled. ON, or `Band limits` at None, and "you can tune without limits". `Band limits` itself stops only transmitting: "Reception is still possible" (manual, System config).
* **Over CAT the radio took a dial of 9,512, 27,197 and 1,012 kHz** and read each back (bench, 2026-12-23, a QMX 60-15 m on 40 m, 1_04_010, its `RX outside band` not read). The manual does not say which band's filter a frequency outside every range is heard through.

## Children

In order. Only the next is a row in the index.

* <a id="wnw6"></a>**wnw6: the Listen stream on the main board.** The DSP (`components/listen_dsp`), the Port A message and action, the task, the HL2's and the QMX's source, and what the station refuses while it runs. Nothing reaches it until [n8a5](#n8a5). **Done-when:** host tests hold the DSP (a carrier's row and its audio, each sideband) and the message's codec; the firmware's size with and without it, and the memory it holds while off, are in `listen.md`; `decode_recall` is unchanged. **Lands in:** a new `architecture/listen.md` (the stream, the DSP, the wire); [main_board.md](../architecture/main_board.md) (Tasks, memory); [hl2.md](../architecture/hl2.md) and [radio.md](../architecture/radio.md) (each radio's source); README, site: no change, nothing an operator can reach.
* <a id="n8a5"></a>**n8a5: the sidekick carries Listen.** Its two rings, held only while Listen is on, `POST /api/listen` behind the pairing token and `GET /api/listen/data`, and the simulator's Listen (`host_mock/sim_listen.cpp`). **Done-when:** host tests hold the rings (overflow drops the oldest and says so); a node or browser test starts and stops Listen against the simulator through both routes; the sidekick's free heap with Listen on and off is in `listen.md`. **Lands in:** `listen.md` (the sidekick, the simulator); [sidekick.md](../architecture/sidekick.md) (routes, heap); TEST_PLAN: none yet, no page.
* <a id="c3ks"></a>**c3ks: the station knows what the QMX hears.** At link-up the main board reads each band's `Frequency min.` and `Frequency max.` and System config's `RX outside band`, sends them with the radio's other settings, and refuses a Listen centre the radio would not hear. **Done-when:** host tests read the rows from both radios' tables and refuse a centre outside them; the **Open** question on a frequency outside every range is answered on the bench and the rule written here follows the answer. **Lands in:** [radio.md](../architecture/radio.md) (**The QMX's settings, read at link-up**); `listen.md` (the QMX's source); TEST_PLAN Pending (a link-up read is not an evening's FT8).
* <a id="gnrd"></a>**gnrd: the Listen page, labelled Experimental.** `listen.html` and its logic, and the Tools row under an **Experimental** heading. **Done-when:** node tests hold the page's logic and a browser test runs it against the simulator as an HL2 and as a QMX, which is offered only what falls in its radio's ranges ([c3ks](#c3ks)); the maintainer has listened on each radio from a phone and FT8 came back at Stop (field); the site says it in one line, labelled experimental. **Lands in:** `listen.md` (the page); [webapp.md](../architecture/webapp.md) (**Tools**); the site; TEST_PLAN Pending for what an evening's FT8 would not run. This commit deletes this file and its Epics row if the goal holds.

### Later

* **Listening beside FT8** on an HL2, as a second receiver. The HL2's receivers share one sample rate, so a wide one puts FT8's decoder on a stream eight times its usual rate.
* **More modes and tools:** an AM detector, FM, a notch, noise reduction, a squelch, memories, an S-meter, decoders for CW and RTTY.
* **Audio with the screen off:** a browser throttles a hidden page, the requests lapse and FT8 returns.

## Open

* **Do the two boards' halves merge apart?** A Port A version mismatch is logged, not refused ([sidekick.md](../architecture/sidekick.md), **Port A**), so a main board that speaks Listen beside a sidekick that does not must be harmless, or the version changes with [n8a5](#n8a5). Settle for [wnw6](#wnw6).
* **What a QMX hears outside every band's range,** and whether `RX outside band` OFF refuses such a frequency over CAT as it stops the knob. Read the maintainer's QMX's table and that setting with `tools/qmx_menu_probe/`, then tune outside a range with the setting each way and see which filter the radio uses (its RF sweep shows a filter's shape). It decides whether the limit is the ranges alone or the ranges and that setting. Settle for [c3ks](#c3ks).

## Why not

* **The QMX's own demodulated audio,** which the idea this epic replaces began with: it needs the QMX out of I/Q mode, so FT8's receive path would be rebuilt at each Stop, and the HL2 would share none of it. One DSP on I/Q serves both radios.
* **The DSP in the browser:** a 384 kHz stream is 3 MB/s, and Port A carries about 200 KB/s to a sidekick with 80 KB of heap.
* **Merging the spike whole:** too big to review, and its sidekick fixes found on the way have already gone to `main` on their own.
