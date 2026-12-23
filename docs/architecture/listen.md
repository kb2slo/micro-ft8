# Listen: a receiver for voice and CW

Listen turns the station into a receiver for the ear: a waterfall of a stretch of a band and the audio of one
signal in it, from a Hermes-Lite 2 or a QMX. It never transmits. The main board makes the stream and the sidekick
serves it; the page that draws and plays it is **not yet built: row [gnrd](../roadmap/listen.md#gnrd)**, so
until then only a program that speaks the two routes hears it (`tools/listen_probe.py`). It ran end to end as a spike on both
radios (bench, 2026-12-22 and 2026-12-23).

**Listen takes the radio.** While it runs the radio's receiver is one wide stream, FT8 and FT4 are not
decoded, and the station refuses a CQ, a reply, Tune, a sweep, and a change of band or channels ("Listen is
on"). It will not start during a transmission, with Tune on, with a CQ or a QSO queued, or during a sweep or
an update. Whoever asks for it asks again every few seconds; twenty seconds without a request
(`PORTA_LISTEN_HOLD_MS`) and the main board gives the radio back to FT8 (`porta_p4_listen_tick()`), so a
listener that vanishes cannot strand the station.

**The work is on the main board.** A 384 kHz stream is 3 MB/s of samples, and Port A carries about 200 KB/s
to a sidekick with 80 KB of heap. So the main board makes the two small things a listener needs, and only
those cross Port A: a waterfall row five times a second (1,024 bytes), and one signal's audio (6,000 bytes a
second). About 11 KB/s in all.

## The stream

**The task is one, the radio's part a source** (`poe_p4/main/listen_task.cpp`). `listen_task()` on core 1
holds what is wanted (`listen_task_want()`), runs `listen_dsp` and sends the rows and audio. A transport
hands it a `ListenSource`, a function that reads I/Q frames as floats and says whether Q is negated, when its
stream begins (`listen_task_stream_began()`) and takes it back when it ends. `porta_host_listen()` picks the
transport by the station's radio and refuses any other radio ("Listen needs a Hermes-Lite 2 or a QMX").

**An HL2** (`poe_p4/main/hl2_transport.cpp`). `listen_stream()` runs in place of `stream()` while Listen is wanted. It asks the HL2 for one receiver at
the rate wanted, sets the N2ADR filters for the centre, and builds its packets with
`hl2_encode_control_packet()` alone, which cannot set MOX: nothing in the Listen path can key the radio. The
receiver's gain starts at +20 dB and steps down while the ADC clips. The centre retunes live as what is asked for moves; a new rate ends the stream and starts another. Samples go through the transport's ring to the task.

**A QMX** (`poe_p4/main/qmx_transport.cpp`). Its I/Q is the 48 kHz stream FT8
already reads over USB, so Listen has one rate, 48 kHz, and a view about 44 kHz wide; the main board refuses any other. The QMX's oscillator sits 12 kHz below its dial
(`kQmxIqLoBelowDialHz`), so the centre is set by tuning the dial to the centre plus 12 kHz, by CAT, each time
the centre moves; a tune the radio does not take ends in "the radio did not tune". While Listen is on, FT8's
ingest goes on reading the stream, decodes nothing, and hands the frames to the task through a ring a third of
a second long, the task's own (`listen_task_feed()`): the USB driver holds 14 ms, a waterfall row takes longer to make, and with
the task reading the radio itself one sample in twenty was lost (bench, 2026-12-23: 71 rows in 15 s for 75,
then 75 and 6,000 audio samples a second with the ring). Stopping puts the dial back on the band's FT8
frequency (`sync_vfo()`). The QMX's own leakage shows as a line at the centre of the waterfall.

A QMX does not tune everywhere, and says nothing when it will not ([radio.md](radio.md), **What a QMX tunes to**),
so a tune is checked twice. Before anything is sent, a centre whose dial the radio's menus say it would not
take is refused, "not a frequency this radio hears" (`radio_config_hears()`). And since a tune is only
commands sent (`qmx_sync_frequency_mode()` reads nothing back), the main board asks the radio where it is
(`IF;`) with each tune, and 1.5 s later compares the dial the radio reports with the one asked
(`porta_p4_listen_tick()`): a radio that says it is anywhere else ends Listen ("Listen off: the radio did not
tune"), and that centre is answered "the radio did not tune", without being sent again, until another centre
or a Stop is asked. The radio's settings are then read again (`radio_control_reread_config()`): what was read
of where it tunes has just been shown not to hold, a setting changed on its own menu since. A radio that has not answered is not judged. So a waterfall is not labelled with a
frequency the radio is not on for longer than that.

## The DSP (`components/listen_dsp`)

Pure C, host-tested (`host_mock/test_listen_dsp.cpp`).

* **Rows.** An 8,192-point Hann FFT, five a second. `listen_spectrum_row()` reduces the bins across the
  view asked for (not the whole stream) to 1,024 bytes, each the strongest bin it covers, in half-decibel
  steps above −135 dBFS, 0 where the stream holds nothing. So a view narrower than the stream is a real
  zoom, down to the FFT's own bin: 47 Hz at 384 kHz, 6 Hz at 48 kHz.
* **Audio.** One `iq_frontend` channel: 150 to 2,850 Hz of one sideband of the carrier asked for, at 6 kHz.
  The lower sideband is the same channel on the mirrored stream. A gain that follows the peak (down at once,
  up over 1.5 s) fills the byte, then G.711 µ-law: 6,000 bytes a second. CW has no path of its own: it is heard as the upper sideband of a carrier asked for 600 Hz below the signal. A carrier moved
  under a running sideband (`listen_audio_retune()`) designs the channel again in place and keeps the level:
  a few milliseconds of empty filter, no jump in gain.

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

Listen's messages bypass the event ring: they go, payload by payload, into two byte rings (each a power of
two, `listen_ring.c`, host-tested), the audio and the status into one of 16 KB and the waterfall's rows into
one of 8 KB, allocated as one block when the first message arrives and freed after 5 s of none. A reader
holds a position in each that only grows, as `/api/events` readers hold a sequence.

* **`GET /api/listen/data?since=<position>&rows=<position>`**, open like the event feed
  (`listen_reply()`): the position to ask each ring from next (two u32, little-endian, the audio's then the
  rows'), a flags byte (1: the reader fell out of the audio's ring, 2: out of the rows'), then records, each
  a length byte and a payload as the main board sent it, the audio's first and the rows' in the room they
  leave. At most 4 KB a reply; a reader that got a full one asks again at once. Served by the sender pool.
* **`POST /api/listen`**, token-guarded: `off`, or
  `on <rate_hz> <center_hz> <view_lo_hz> <view_hi_hz> <carrier_hz> <usb|lsb>`. The reply is the main board's:
  `{"ok":true}` or its refusal.

**Why two rings.** Over WiFi a poll now and then takes a second or more. The rows
are nearly half the stream's bytes, and in one 16 KB ring with the audio, as this first was, a reader 1.5 s
late had lost both: eight holes in the audio in five minutes on the bench. Apart, the audio's ring holds
2.6 s and the rows' 1.4 s (seven rows), so a late reader loses a strip of waterfall and no speech, and
because the audio goes into a reply first it is caught up in a poll or two. A reader later than that loses
the oldest audio and is told.

* **A reply is cut 2 s after its first byte** (`LISTEN_REPLY_DEADLINE_MS`, `http_worker_reply_within()`), not
  the 20 s every other reply is allowed ([sidekick.md](sidekick.md), **Tasks and cores**). A listener gives a
  read up within a second or two, and each read left open held a sender and 6.6 KB until its deadline: with
  frames arriving and none leaving for 12 s (`tools/sidekick_load/tx_stall.py`) three of them were the whole
  sender pool and the heap's low mark was 5,456 bytes. Cut at 2 s, the same stall left 15,808 (bench,
  2026-12-23).
* **The heap** (bench, 2026-12-23, the spike's sidekick, whose Listen code is this). Free at rest 74 KB, and
  48 KB while Listen runs: the rings are 24 KB of that, taken at start and given back within 4 s of Stop. Six
  sessions one after another each left the same free, 780 bytes fewer than a fresh start, once.

## The simulator

`host_mock/sim_listen.cpp` gives `sim_station` both routes, with a made-up band (two voices and a keyed
carrier on 20 m, a steady carrier, a voice and CW on 40 m) run through the real `listen_dsp`, the real
message codec and the sidekick's own rings. It listens as an HL2 or, at 48 kHz alone, as a QMX.
`webapp/tests/test_sim_listen.js` starts and stops it through both routes. As a QMX the simulator also holds the radio's `RX outside band`, OFF to begin with, and takes a write of it (`POST /api/radio/setting`, refused by the main board's own check), which the same test makes each way.

## What it costs a station that never listens

Two builds of one tree, with and without this (ESP-IDF v5.5.6, 2026-12-23):

* **Image:** 988,880 bytes against 977,088, 11,792 more (1.2%).
* **PSRAM held from boot: none.** `.ext_ram.bss` is 17,955,744 bytes either way. Listen and FT8 never run
  together, so neither holds memory for the other (maintainer, 2026-12-23): everything a stream works in
  (`ListenWork`, about 116 KB: the FFT's block and tables, the audio channel, a read's frames) is taken from
  the PSRAM heap when the stream begins and freed when it ends, and so is the QMX's ring, 96 KB more. A stream
  that cannot have it logs so and asks again each second. On a QMX ten streams in a row each took 211,520
  bytes and left 15,589,856 free when they ended, the same figure every time (bench, 2026-12-23). FT8's own buffers stay where they are while Listen
  runs: they are static, and Listen needs a seventieth of the PSRAM they leave free.
* **Internal RAM held from boot:** 104 bytes more of static DRAM (76,964 against 76,860; the budget is
  85,000).
* **Nothing runs:** the task is created at the first Listen, with a 6,144-byte stack from the internal heap,
  and is kept, waiting, between streams. On a QMX FT8's ingest tests one flag at each read, and no more; the decode
  recall check (`tools/decode_recall`) passes unchanged.
