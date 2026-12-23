# Listen (epic awew)

Hear a band from the phone, on either radio: a waterfall of a stretch of it, the signals in it, and the audio of the one tapped. Every child is on `main`, and no row is left: how it works is [listen.md](../architecture/listen.md). What is owed is the first part of the goal on hardware: the maintainer listening on each radio from a phone ([TEST_PLAN.md](../TEST_PLAN.md), **Pending**, Listen, with each radio and a phone). When that passes, the commit that records it deletes this file and its Epics row, each **Later** slice going to [ideas.md](ideas.md) or being dropped. Taken ahead of the 1.0 backlog (maintainer, 2026-12-23).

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

## Later

* **Listening beside FT8** on an HL2, as a second receiver. The HL2's receivers share one sample rate, so a wide one puts FT8's decoder on a stream eight times its usual rate.
* **More modes and tools:** an AM detector, FM, a notch, noise reduction, a squelch, memories, an S-meter, decoders for CW and RTTY.
* **Audio with the screen off:** a browser throttles a hidden page, the requests lapse and FT8 returns.

## Why not

* **The QMX's own demodulated audio,** which the idea this epic replaces began with: it needs the QMX out of I/Q mode, so FT8's receive path would be rebuilt at each Stop, and the HL2 would share none of it. One DSP on I/Q serves both radios.
* **The DSP in the browser:** a 384 kHz stream is 3 MB/s, and Port A carries about 200 KB/s to a sidekick with 80 KB of heap.
* **Merging the spike whole:** too big to review, and its sidekick fixes found on the way have already gone to `main` on their own.
