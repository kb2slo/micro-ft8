# Listen: a receiver for voice and CW

Listen turns the station into a receiver for the ear: a waterfall of a stretch of a band and the audio of one
signal in it, from a Hermes-Lite 2 or a QMX. It never transmits. This is the main board's part, which nothing
reaches yet: the sidekick's routes and the page are **not yet built: rows
[n8a5](../roadmap/listen.md#n8a5) and [gnrd](../roadmap/listen.md#gnrd)**. It ran end to end as a spike on both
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
frequency (`sync_vfo()`). The QMX took a dial of 9,512, 27,197 and 1,012 kHz by CAT without complaint (same
bench, QMX on 40 m), and the main board does not yet know what the radio hears: **not yet built: row
[c3ks](../roadmap/listen.md#c3ks)**. The QMX's own
leakage shows as a line at the centre of the waterfall.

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
