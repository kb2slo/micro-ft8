# Listen (epic awew)

Hear a band from the phone, on either radio: a waterfall of a stretch of it, the signals in it, and the audio of the one tapped. Rows: [c3ks](#c3ks) ([ROADMAP.md](../ROADMAP.md)). The main board's and the sidekick's parts are built: [listen.md](../architecture/listen.md). Taken ahead of the 1.0 backlog (maintainer, 2026-12-23).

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

* **The page asks again every 3 s,** well inside the 20 s after which the main board gives the radio back ([listen.md](../architecture/listen.md)).
* **The page draws and plays;** it makes no spectrum and demodulates nothing.
* **A QMX's `RX outside band` is set from the Listen page,** not from Settings (maintainer, 2026-12-23): what is experimental stays in one place.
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

* <a id="c3ks"></a>**c3ks: the station knows what the QMX hears.** At link-up the main board reads each band's `Frequency min.` and `Frequency max.` and System config's `RX outside band`, sends them with the radio's other settings, and refuses a Listen centre the radio would not hear. **Done-when:** host tests read the rows from both radios' tables and refuse a centre outside them; the **Open** question on a frequency outside every range is answered on the bench and the rule written here follows the answer. **Lands in:** [radio.md](../architecture/radio.md) (**The QMX's settings, read at link-up**); `listen.md` (the QMX's source); TEST_PLAN Pending (a link-up read is not an evening's FT8).
* <a id="u7xf"></a>**u7xf: the station sets the QMX's `RX outside band`.** As shipped a QMX tunes only inside the amateur bands, and the setting that lifts it is three menus down on the radio. It becomes one of the radio's settings the main board writes (`POST /api/radio/setting`, [radio.md](../architecture/radio.md), **The radio's settings in Radio & bands**), which today takes only a plain number: an ON/OFF shape beside it, written and read back the same way, then the radio read again. No row in Settings: the switch is on the Listen page ([gnrd](#gnrd)). `Band limits` is not offered: `None` lifts the transmit limits too. **Done-when:** host tests hold the ON/OFF shape and refuse any other value; a node or browser test writes it through the route against the simulator and reads the new value in the config reply; on the bench the radio's own menu shows what was written, each way (field). **Lands in:** [radio.md](../architecture/radio.md) (**The radio's settings in Radio & bands**); TEST_PLAN Pending for the bench write.
* <a id="gnrd"></a>**gnrd: the Listen page, labelled Experimental.** `listen.html` and its logic, and the Tools row under an **Experimental** heading. On a QMX the page says when the radio is kept to the amateur bands and has the switch that lifts it ([u7xf](#u7xf)), with a line that the radio's knob then tunes without limits and 60 m is no longer channelled. **Done-when:** node tests hold the page's logic and a browser test runs it against the simulator as an HL2 and as a QMX, which is offered only what falls in its radio's ranges ([c3ks](#c3ks)); the maintainer has listened on each radio from a phone and FT8 came back at Stop (field); the site says it in one line, labelled experimental. **Lands in:** `listen.md` (the page); [webapp.md](../architecture/webapp.md) (**Tools**); the site; TEST_PLAN Pending for what an evening's FT8 would not run. This commit deletes this file and its Epics row if the goal holds.

### Later

* **Listening beside FT8** on an HL2, as a second receiver. The HL2's receivers share one sample rate, so a wide one puts FT8's decoder on a stream eight times its usual rate.
* **More modes and tools:** an AM detector, FM, a notch, noise reduction, a squelch, memories, an S-meter, decoders for CW and RTTY.
* **Audio with the screen off:** a browser throttles a hidden page, the requests lapse and FT8 returns.

## Open

* **What a QMX hears outside every band's range,** and whether `RX outside band` OFF refuses such a frequency over CAT as it stops the knob. Read the maintainer's QMX's table and that setting with `tools/qmx_menu_probe/`, then tune outside a range with the setting each way and see which filter the radio uses (its RF sweep shows a filter's shape). It decides whether the limit is the ranges alone or the ranges and that setting. Settle for [c3ks](#c3ks).

## Why not

* **The QMX's own demodulated audio,** which the idea this epic replaces began with: it needs the QMX out of I/Q mode, so FT8's receive path would be rebuilt at each Stop, and the HL2 would share none of it. One DSP on I/Q serves both radios.
* **The DSP in the browser:** a 384 kHz stream is 3 MB/s, and Port A carries about 200 KB/s to a sidekick with 80 KB of heap.
* **Merging the spike whole:** too big to review, and its sidekick fixes found on the way have already gone to `main` on their own.
