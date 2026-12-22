# Listen: a receiver for voice and CW

Tools › **Listen** turns the station into a receiver for the ear: a waterfall of a wide stretch of a band,
the signals in it found and offered with their mode, and the audio of the one tapped. It is a first cut,
built off the roadmap as an experiment (2026-12-22), for a Hermes-Lite 2 only. It never transmits.

**Listen takes the radio.** While it runs the HL2's receiver is one wide stream, FT8 and FT4 are not
decoded, and the station refuses a CQ, a reply, Tune, a sweep, and a change of band or channels ("Listen is
on"). It will not start during a transmission, with Tune on, with a CQ or a QSO queued, or during a sweep or
an update. The page asks again every 3 s; ten seconds without a request (`PORTA_LISTEN_HOLD_MS`) and the main
board gives the radio back to FT8, so a page that vanishes cannot strand the station. Running FT8 beside it,
as two receivers, was not built: the HL2's receivers share one sample rate, and a wide one would put FT8's
decoder on a stream eight times its usual rate.

**The work is on the main board; the page only draws and plays.** A 384 kHz stream is 3 MB/s of samples,
and Port A carries about 200 KB/s to a sidekick with 80 KB of heap. So the main board makes the two small
things a listener needs, and only those cross Port A and WiFi: a waterfall row five times a second (1,024
bytes), and one signal's audio (6,000 bytes a second). About 11 KB/s in all.

```mermaid
flowchart LR
  hl2["HL2<br/>one receiver, 48 to 384 kHz"] -- "I/Q, Ethernet" --> p4["Main board<br/>listen_dsp: rows, one sideband's audio"]
  p4 -- "Port A: LISTEN status, row, audio" --> sk["Sidekick<br/>16 KB ring"]
  sk -- "GET /api/listen/data" --> page["listen.html<br/>waterfall, signals, sound"]
  page -- "POST /api/listen, every 3 s" --> sk -- "LISTEN action" --> p4
```

## The stream (`poe_p4/main/hl2_transport.cpp`)

`listen_stream()` runs in place of `stream()` while Listen is wanted. It asks the HL2 for one receiver at
the rate wanted, sets the N2ADR filters for the centre, and builds its packets with
`hl2_encode_control_packet()` alone, which cannot set MOX: nothing in the Listen path can key the radio. The
receiver's gain starts at +20 dB and steps down while the ADC clips. The centre retunes live as the page
pans; a new rate ends the stream and starts another. Samples go through the transport's ring to
`listen_task()` on core 1.

## The DSP (`components/listen_dsp`)

Pure C, host-tested (`host_mock/test_listen_dsp.cpp`), shared with the simulator.

* **Rows.** An 8,192-point Hann FFT, five a second. `listen_spectrum_row()` reduces the bins across the
  view asked for (not the whole stream) to 1,024 bytes, each the strongest bin it covers, in half-decibel
  steps above −135 dBFS, 0 where the stream holds nothing. So a view narrower than the stream is a real
  zoom, down to the FFT's own bin: 47 Hz at 384 kHz, 6 Hz at 48 kHz.
* **Audio.** One `iq_frontend` channel: 150 to 2,850 Hz of one sideband of the carrier asked for, at 6 kHz.
  The lower sideband is the same channel on the mirrored stream. A gain that follows the peak (down at once,
  up over 1.5 s) fills the byte, then G.711 µ-law: 6,000 bytes a second. CW has no path of its own: the page
  asks for the upper sideband of a carrier 600 Hz below the signal, and narrows it itself.

## The wire (Port A v35, `components/porta_proto`)

* **`PORTA_ACT_LISTEN`**, from the sidekick: off, or the whole of what is wanted, every time: rate, centre,
  the view's edges, the carrier (0 for no audio) and the sideband. The same message is the keep-alive.
* **`PORTA_MSG_LISTEN`**, from the main board, its first byte a kind: **status** (once a second and on a
  change: a generation, what is being heard, the row's bins, the audio's level, the receiver's gain, overload
  and audio flags, packets lost), a **row** part (generation, row number, offset, up to 249 bytes: a row is
  five messages) and **audio** (the count of samples before these, so a lost message is a gap of known
  length, then up to 250 µ-law bytes). The generation changes when the view does, so a row is drawn in the
  view its status gave.

## The sidekick (`sidekick/main/host_link.c`, `listen_ring.c`)

Listen's messages bypass the event ring: they go, payload by payload, into a byte ring of 16 KB (a power of
two, `listen_ring.c`, host-tested), allocated when the first arrives and freed after 5 s of none. A reader
holds a position that only grows, as `/api/events` readers hold a sequence.

* **`GET /api/listen/data?since=<position>`**, open like the event feed: the position to ask from next
  (u32, little-endian), a flags byte (1: the reader fell out of the ring), then records, each a length byte
  and a payload as the main board sent it. At most 4 KB a reply; a page that got a full one asks again at
  once. Served by the sender pool.
* **`POST /api/listen`**, token-guarded: `off`, or
  `on <rate_hz> <center_hz> <view_lo_hz> <view_hi_hz> <carrier_hz> <usb|lsb>`. The reply is the main board's:
  `{"ok":true}` or its refusal.

16 KB is about a second and a half of stream. A reader slower than that loses the oldest and is told.

## The page (`webapp/app/listen.html`, `listen_core.js`)

Logic in `listen_core.js`, tested under node (`webapp/tests/test_listen_core.js`, which reads the firmware's
constants from its headers); markup, polling, drawing and sound in `listen.html`. Reached from Tools, whose
row shows only for an HL2 and turns amber while Listen has the radio; Operate's slot bar reads **No audio ·
Listen has the radio**.

* **Where to listen.** A band, then one of its stretches: **Phone**, or **CW & data** below it
  (`PHONE_FROM`, the US band plan's edges: a guide to where to look and what a tap means, never a limit).
  `planSection()` picks the slowest rate whose flat part (92% of it: the edges fall into the decimating
  filter) holds the stretch, for the finest waterfall: 384 kHz for 20 m phone, 192 kHz for 40 m's. A stretch
  wider than any stream (10 m, 80 m phone) opens on its low end; dragging moves the view, and the receiver
  retunes only when the view leaves the stream's flat part.
* **What is there.** `findSignals()` looks at each bin's peak over the last three seconds of rows, which
  holds a voice between syllables, and takes runs 7 dB over the floor (a low quantile, which a crowded band
  does not lift), joined across dips of 350 Hz. In a phone stretch a run as wide as speech (1.2 to 4.5 kHz)
  is a **voice**: the band's sideband (lower below 10 MHz but for 60 m, upper above), its carrier put 250 Hz
  outside the run's edge and rounded to a whole kilohertz, where nearly every station sits. Below the phone
  stretch a narrow run is **CW**, tuned on its strongest bin, and a wide one is **data**, heard as the upper
  sideband from the kilohertz below. A narrow run in a phone stretch is a carrier and is not offered. The
  eight strongest are listed, with bars, and marked on the axis. **This is a suggestion, not a measurement:**
  at 200 kHz across a byte is 195 Hz wide, so a voice's carrier can be a kilohertz out, and the −100/+100
  buttons are there for it.
* **A tap** on the list tunes that signal; on the waterfall, the signal under it, or failing one, the
  band's mode there with the tap taken as the middle of a voice. LSB, USB and CW override the mode.
* **The sound.** The sidekick serves plain HTTP ([sidekick.md](sidekick.md), **Why the sidekick has no
  TLS**), where a browser offers no AudioWorklet, so samples are handed over in a ScriptProcessorNode's
  callback. Between the polls' bursts and that callback is a queue (`newPlayer()`): it plays once 0.45 s is
  held, waits for that again after running dry, and cuts a backlog over 1.6 s back to it. One windowed-sinc
  interpolator takes 6 kHz straight to the browser's rate, trimmed by up to 1% toward keeping the queue at
  its target, the queue averaged over four seconds so the trim does not follow each burst. CW goes through a
  300 Hz band-pass at 600 Hz and a levelling of its own, since the main board levelled the whole 2.7 kHz.
* **Starting** passes over what the ring still holds, the last run's, before asking. **Leaving** sends
  `off`; a page that cannot is covered by the hold.

## Measured (bench, 2026-12-22, HL2 gateware 74.2 with the N2ADR board, 20 m)

`tools/listen_probe.py` is the workstation's client: it runs Listen for a time and reports rows, audio,
gaps and the main board's load, and can keep the audio as a WAV.

| Stream | Rows | Audio | Lost packets | DSP, of core 1 |
| --- | --- | --- | --- | --- |
| 192 kHz, 45 s | 5.0/s | 5,956 samples/s, no gap | 0 | 39% |
| 384 kHz, 62 s | 5.0/s | 5,945 samples/s, one gap (a 1.1 s poll) | 0 | 62% |

The audio of 14.074 MHz USB from the 192 kHz stream, resampled and given to `jt9`, decoded 63 FT8 signals
in one slot: the sideband's sense, the tuning and the audio chain are right. The page in Chrome against the
same station found and played voices on 20 m and 40 m (lower sideband) and CW on 20 m.

## The simulator

`host_mock/sim_listen.cpp` gives `sim_station` both routes, with a made-up band (two voices and a keyed
carrier on 20 m, a steady carrier, a voice and CW on 40 m) run through the real `listen_dsp`, the real
message codec and the sidekick's own ring. `tools/serve_webapp_local.py --sim` therefore runs Listen with no
radio, once the station is set to an HL2, and `webapp/tests/browser/test_listen.js` holds the page to it.

## Not built

* **A QMX.** Its I/Q is 48 kHz wide, so the same DSP would serve, but its transport has no Listen stream.
* **AM, FM, a notch, noise reduction, a squelch, memories, a signal meter in S-units.**
* **Audio in the background or with the screen off.** A browser throttles a hidden page's timers; the
  stream then lapses and FT8 returns.
* **Decoding beside listening** (above).
