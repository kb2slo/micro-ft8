# Listen: a receiver for voice and CW

Tools › **Listen** turns the station into a receiver for the ear: a waterfall of a wide stretch of a band,
the signals in it found and offered with their mode, and the audio of the one tapped. It is a first cut,
built off the roadmap as an experiment (2026-12-22), for a Hermes-Lite 2, with a QMX added the next day. It never transmits.

**Listen takes the radio.** While it runs the radio's receiver is one wide stream, FT8 and FT4 are not
decoded, and the station refuses a CQ, a reply, Tune, a sweep, and a change of band or channels ("Listen is
on"). It will not start during a transmission, with Tune on, with a CQ or a QSO queued, or during a sweep or
an update. The page asks again every 3 s; twenty seconds without a request (`PORTA_LISTEN_HOLD_MS`) and the main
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
  p4 -- "Port A: LISTEN status, row, audio" --> sk["Sidekick<br/>two rings: audio 16 KB, rows 8 KB"]
  sk -- "GET /api/listen/data" --> page["listen.html<br/>waterfall, signals, sound"]
  page -- "POST /api/listen, every 3 s" --> sk -- "LISTEN action" --> p4
```

## The stream

**The task is one, the radio's part a source** (`poe_p4/main/listen_task.cpp`). `listen_task()` on core 1
holds what the page wants (`listen_task_want()`), runs `listen_dsp` and sends the rows and audio. A transport
hands it a `ListenSource`, a function that reads I/Q frames as floats and says whether Q is negated, when its
stream begins (`listen_task_stream_began()`) and takes it back when it ends. `porta_host_listen()` picks the
transport by the station's radio and refuses any other radio ("Listen needs a Hermes-Lite 2 or a QMX").

**An HL2** (`poe_p4/main/hl2_transport.cpp`). `listen_stream()` runs in place of `stream()` while Listen is wanted. It asks the HL2 for one receiver at
the rate wanted, sets the N2ADR filters for the centre, and builds its packets with
`hl2_encode_control_packet()` alone, which cannot set MOX: nothing in the Listen path can key the radio. The
receiver's gain starts at +20 dB and steps down while the ADC clips. The centre retunes live as the page
pans; a new rate ends the stream and starts another. Samples go through the transport's ring to the task.

**A QMX** (`poe_p4/main/qmx_transport.cpp`). Its I/Q is the 48 kHz stream FT8
already reads over USB, so Listen has one rate, 48 kHz, and a view about 44 kHz wide; the page offers no
other (`maxRate`), and the main board refuses one. The QMX's oscillator sits 12 kHz below its dial
(`kQmxIqLoBelowDialHz`), so the centre is set by tuning the dial to the centre plus 12 kHz, by CAT, each time
the centre moves; a tune the radio does not take ends in "the radio did not tune". While Listen is on, FT8's
ingest goes on reading the stream, decodes nothing, and hands the frames to the task through a ring a third of
a second long (`s_listen_ring`): the USB driver holds 14 ms, a waterfall row takes longer to make, and with
the task reading the radio itself one sample in twenty was lost (bench, 2026-12-23: 71 rows in 15 s for 75,
then 75 and 6,000 audio samples a second with the ring). Stopping puts the dial back on the band's FT8
frequency (`sync_vfo()`). The QMX took a dial of 9,512, 27,197 and 1,012 kHz by CAT without complaint (same
bench, QMX on 40 m); what it hears so far from its band's filter is not measured. The QMX's own
leakage shows as a line at the centre of the waterfall.

## The DSP (`components/listen_dsp`)

Pure C, host-tested (`host_mock/test_listen_dsp.cpp`), shared with the simulator.

* **Rows.** An 8,192-point Hann FFT, five a second. `listen_spectrum_row()` reduces the bins across the
  view asked for (not the whole stream) to 1,024 bytes, each the strongest bin it covers, in half-decibel
  steps above −135 dBFS, 0 where the stream holds nothing. So a view narrower than the stream is a real
  zoom, down to the FFT's own bin: 47 Hz at 384 kHz, 6 Hz at 48 kHz.
* **Audio.** One `iq_frontend` channel: 150 to 2,850 Hz of one sideband of the carrier asked for, at 6 kHz.
  The lower sideband is the same channel on the mirrored stream. A gain that follows the peak (down at once,
  up over 1.5 s) fills the byte, then G.711 µ-law: 6,000 bytes a second. CW has no path of its own: the page
  asks for the upper sideband of a carrier 600 Hz below the signal, and narrows it itself. A carrier moved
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
  leave. At most 4 KB a reply; a page that got a full one asks again at once. Served by the sender pool.
* **`POST /api/listen`**, token-guarded: `off`, or
  `on <rate_hz> <center_hz> <view_lo_hz> <view_hi_hz> <carrier_hz> <usb|lsb>`. The reply is the main board's:
  `{"ok":true}` or its refusal.

**Why two rings.** Over WiFi a poll now and then takes a second or more (**Measured**, the soak). The rows
are nearly half the stream's bytes, and in one 16 KB ring with the audio, as this first was, a reader 1.5 s
late had lost both: eight holes in the audio in five minutes on the bench. Apart, the audio's ring holds
2.6 s and the rows' 1.4 s (seven rows), so a late reader loses a strip of waterfall and no speech, and
because the audio goes into a reply first it is caught up in a poll or two. A reader later than that loses
the oldest audio and is told.

## The page (`webapp/app/listen.html`, `listen_core.js`)

Logic in `listen_core.js`, tested under node (`webapp/tests/test_listen_core.js`, which reads the firmware's
constants from its headers); markup, polling, drawing and sound in `listen.html`. Reached from Tools, whose
row turns amber while Listen has the radio; Operate's slot bar reads **No audio ·
Listen has the radio**.

* **Four groups** head the page (`groups()`): **Ham**, **Broadcast**, **Utility** and **Parks**. Under one are its
  bands, and under a band its stretches. A group remembers the band it was on; a group not yet visited opens by
  the hour on the browser's clock, the band nearest 6 MHz from 18:00 to 06:00 and nearest 12 MHz by day
  (`groupOpens()`, `sectionOpens()`): rough, and right more often than a fixed choice.
* **Channelled bands** (`CHANNELLED`): medium wave (10 kHz channels, as in the Americas), the shortwave
  broadcast bands from 90 m to 11 m (5 kHz; 41 m starts at 7,300, where 40 m ends here), and under Utility
  **CB 11 m**, forty channels 10 kHz apart from 26,965. Their stations are AM, and there is no AM detector: one
  is heard as its upper sideband from its carrier, which is the same programme, and exact because the dial
  sits on the channel. So a tap there lands on the nearest channel, the step buttons move a channel, and
  stations are found by channel and not by shape (`findSignals()`, kind `am`): a channel is listed when its
  carrier, averaged over the hold, is over the floor and 8 dB over what is 1.5 and 2.5 kHz to each side, which
  a carrier is over its own sidebands and a strong neighbour's splatter is not. On CB a voice with no carrier
  is also looked for, as the lower sideband its sideband users keep to, and a channel is named by its number
  (`channelName()`).
* **Places** (`PLACES`), the rest of Utility: single frequencies by kind, **Time signals** (WWV, CHU),
  **Aviation** (the New York and Shannon weather broadcasts, the Atlantic and Caribbean air routes),
  **Military** (the US Air Force's HF network, and the Buzzer), **Marine** and **Beacons & nets** (the NCDXF
  beacons, W1AW's code practice, the maritime and hurricane nets). A place's chip opens 24 kHz about it at
  48 kHz, the finest waterfall, and tunes it at once. Outside the ham bands a voice is taken as the upper
  sideband whatever the frequency (`modeAt()`), as aircraft, ships and the military use. The list is from
  published frequency lists and memory, not from a schedule: what is on a place at a given hour is the
  ionosphere's to say, and the Coast Guard weather entries in particular were not confirmed as still on
  the air.
* **Parks** is who is activating now: POTA's and SOTA's spots (`parseSpots()`; the two feeds `callinfo.js`
  reads for Operate), the voice and CW ones on the HF ham bands from the last half hour, each a
  place: its chip, "K1ABC 14,285 SSB · US-VA", opens 24 kHz about the spot and tunes it, CW as CW and phone as
  the band's sideband. The page asks both when it opens and every two minutes while it is in front, from the
  phone and not through the station, so a phone on the sidekick's own network gets none and the group says so.
  A spot is what somebody typed: where to start looking. They are the world's, not what this station
  can hear, so with the station's grid set they are nearest first and each says how far, in the station's
  unit (`dist_unit`): nearest is not heard, on HF least of all, but it puts the other side of the world at
  the far end of the row.
* **Scan**, beside the list's heading, steps through the signals in use by itself (`scanNext()`): six seconds
  on each one on the air, in the list's order, round and round, passing over the ones gone quiet. Anything
  tapped ends it: a signal (the one playing, to stay there), the dial, the waterfall, a band, or Scan again.
* **Kept frequencies.** The star beside the frequency keeps what is tuned, frequency and mode, as a chip in
  a **Kept** row over the readout, in order of frequency; a tap on a chip goes back there, and the star again
  lets it go (`keptToggle()`; within 100 Hz is the same one). They are this browser's (`localStorage`), up to
  24, and the station knows nothing of them: another phone has its own.
* **Save last 30 s**, beside the volume, downloads what was just heard as a sound file. The page keeps the
  last half minute of the audio as it arrives (`newTape()`, 180 KB), so the button works after the thing
  worth keeping was heard. A retune empties it, so a file is one frequency, and it is named for it:
  `listen-14285.0kHz-usb-20261223-031507Z.wav`, 16-bit mono at 6 kHz (`tapeWav()`), the time UTC. It is the
  audio as the station sent it: CW is saved 2.7 kHz wide, before the page's CW filter.
* **Names on the waterfall** (`labelsIn()`): over its top edge, the call of an activator spotted there, then
  a place's name ("WWV", "Maritime net"), then, with 150 kHz or less in view, CB's channel numbers. One that
  would overlap another already written is left out.
* **A frequency typed.** **kHz…** beside the zoom buttons, or a tap on the frequency, opens a box: kilohertz
  ("14285", "7047.5"), or megahertz under 100 ("7.2") (`parseFreq()`). The view goes there at its present
  width if the frequency is not in it, the band's chips follow where a band holds it (`bandFor()`) and none is lit
  where none does, and it is tuned in the mode that place uses (`modeAt()`).
* **On the bench** (2026-12-23, 02:30 UTC): medium wave listed 14 stations in its first 350 kHz, 49 m nine,
  41 m five, 31 m six, and 25 m, closed at that hour, none; WWV on 5 MHz and CHU on 3,330 were found and
  played from one tap. CB was closed, and listed a few voices 10 dB over the noise that were not there.
  Whether a sideband of a fading AM signal sounds good enough is the ear's to say (TEST_PLAN, **Pending**,
  Listen, step 9).
* **Where to listen.** A band, then one of its stretches: **Phone**, or **CW & data** below it
  (`PHONE_FROM`, the US band plan's edges: a guide to where to look and what a tap means, never a limit).
  `planSection()` picks the slowest rate whose flat part (92% of it: the edges fall into the decimating
  filter) holds the stretch, for the finest waterfall: 384 kHz for 20 m phone, 192 kHz for 40 m's. A stretch
  wider than any stream (10 m, 80 m phone) opens on its low end; dragging moves the view, and the receiver
  retunes only when the view leaves the stream's flat part.
* **What is there.** `findSignals()` looks at each bin's peak over the last three seconds of rows, which
  holds a voice between syllables, and takes runs 7 dB over the floor (a low quantile, which a crowded band
  does not lift), joined across dips of 350 Hz. In a phone stretch a run as wide as speech is a **voice**. A
  run's edges are a strong signal's skirts as much as the signal, so the voice's own edges come from its
  average over the hold, where it falls 14 dB under its top, placed between bins by the slope there. Its
  sideband is the band's (lower below 10 MHz but for 60 m, upper above), and its carrier
  (`voiceCarrier()`) the whole kilohertz, where nearly every station sits, that the near edge points at from
  250 Hz away; where that falls between two, the one the far edge, 2.8 kHz from a carrier, agrees with. Below
  the phone stretch a narrow run is **CW**, tuned on its strongest bin, and a wide one is **data**, heard as
  the upper sideband from the kilohertz below. A narrow run in a phone stretch is a carrier and is not
  offered. On 40 m one evening the same voices came out on the same kilohertz from one 15 s window to the
  next (2026-12-22); whether each was the right kilohertz was not checked against the ear.
* **The list is of frequencies in use** (`trackSignals()`), not of what the last second showed, which would
  jump under the finger: a voice stops between overs and its estimate moves with what is said. One found is
  kept, by frequency, for 90 s after it was last heard (CW 20 s, data 30 s), dimmed with how long ago, since a
  QSO's other side is about to answer there; its frequency changes only when three looks running agree on
  another; fourteen at most. The rows are changed in place, so a row built again under a finger does not lose
  the tap. The same list marks the waterfall's axis.
* **A tap** on the list tunes that signal; on the waterfall, the signal under it, or failing one, the
  band's mode there with the tap taken as the middle of a voice. LSB, USB and CW override the mode.
* **The dial brings it in.** Under the frequency, which reads to 10 Hz, is a scale with a fixed pointer,
  swiped as a slide rule is: the frequencies move with the finger, so a swipe to the right tunes down
  (`dialDrag()`; 5 Hz a pixel for a voice, 2 for CW, in 10 Hz steps), with a button at each end for a
  kilohertz (200 Hz for CW). A drag that starts on what is heard, on the waterfall, tunes too, at the
  waterfall's scale; anywhere else it moves the view. While a drag lasts the request goes out at most eight
  times a second, the queue of audio is not emptied (it is for a move over 1.5 kHz or a new mode), and the
  main board moves the carrier under the running audio (`listen_audio_retune()`), keeping its level, so the
  ear hears the pitch move about half a second behind the finger, the audio's queue, and no thump.
* **The sound.** The sidekick serves plain HTTP ([sidekick.md](sidekick.md), **Why the sidekick has no
  TLS**), where a browser offers no AudioWorklet, so samples are handed over in a ScriptProcessorNode's
  callback. Between the polls' bursts and that callback is a queue (`newPlayer()`): it plays once 0.45 s is
  held, its target, which rides out an ordinary poll. When a late poll runs it dry, the audio missed arrives
  at once, late and whole (**The sidekick**, why two rings), and playing starts again with it; the target
  grows to what that pause needed and a fifth more, 2 s at most, so the next pause like it is not heard, at
  the cost of that much more delay between the dial and the ear. It eases back toward 0.45 s over a few
  minutes with none (a 180 s time constant). A backlog more than 1.15 s over the target is cut back to it.
  One windowed-sinc
  interpolator takes 6 kHz straight to the browser's rate, trimmed by up to 1% toward keeping the queue at
  its target, the queue averaged over four seconds so the trim does not follow each burst. CW goes through a
  300 Hz band-pass at 600 Hz and a levelling of its own, since the main board levelled the whole 2.7 kHz.
* **Starting** passes over what the rings still hold, the last run's, before asking. **Leaving** sends
  `off`; a page that cannot is covered by the hold.

## Measured (bench, 2026-12-22, HL2 gateware 74.2 with the N2ADR board, 20 m)

`tools/listen_probe.py` is the workstation's client: it runs Listen for a time and reports rows, audio,
gaps and the main board's load, and can keep the audio as a WAV and a trace of its reads. Like the page it
gives a read up after 0.8 s and asks again.

| Stream | Rows | Audio | Lost packets | DSP, of core 1 |
| --- | --- | --- | --- | --- |
| 192 kHz, 45 s | 5.0/s | 5,956 samples/s, no gap | 0 | 39% |
| 384 kHz, 62 s | 5.0/s | 5,945 samples/s, one gap (a 1.1 s poll) | 0 | 62% |

The audio of 14.074 MHz USB from the 192 kHz stream, resampled and given to `jt9`, decoded 63 FT8 signals
in one slot: the sideband's sense, the tuning and the audio chain are right. The page in Chrome against the
same station found and played voices on 20 m and 40 m (lower sideband) and CW on 20 m.

### The soak: where the audio went (2026-12-22, 40 m phone at 192 kHz, the sidekick's WiFi at −80 dBm)

The first build dropped out often on a phone. `tools/listen_probe.py --trace` writes a line a read (when it
ended, how long it took, what it brought, what was missing), and that trace played through `newPlayer()`
says what a listener would have heard. Pings ran beside it, four a second.

* **Nothing is lost before the sidekick.** In every run the HL2's packets, the main board's ring and the
  status's `lost` read 0. Port A dropped a frame or two (250 samples, a click) about once in two minutes.
* **The sidekick's WiFi is the cause.** With Listen off it lost 90 of 1,332 pings, mostly one or two at a
  time, while the router lost 6 of 2,475; and two or three times in ten minutes it was out of reach for 5 to
  12 s. A lost packet of a reply waits a second or more to be sent again, so reads took over a second 5 to
  23 times in each run.
* **And the cause of that was one access point's radio, not the sidekick.** The sidekick was joined at
  -80 dBm to a node of the bench's mesh a room away while it heard the node beside it at -63 dBm, the one it
  had used at -56 to -68 dBm a week before. Told to join only the near one, it was never answered through an
  association or its key exchange (reasons 4, 4, 2, then 15, 2, 2; twelve tries in a minute; under another
  hardware address as well), and each join by signal ended on the far one. A laptop put on the near node's
  2.4 GHz radio, at -37 dBm, lost 16 pings of 40 to the router with the node sending to it at 2 Mbit/s and 18
  of its frames unacknowledged; on the far node's, at -57 dBm, it lost 2 of 40 at 287 Mbit/s with none; on the
  near node's 6 GHz radio it loses none. All three nodes share channel 11. So the figures above are a link
  at -80 dBm, there because the radio that should serve the bench does not hear its clients.
* **One ring, as first built:** five minutes, 8 holes, 2.5 s of audio lost, each at a read over 1.4 s; through
  the page's queue as it then was, 24 pauses heard.
* **Two rings:** ten minutes, audio lost only in the two outages over 5 s. The same trace through the old
  queue is 34 pauses, through the one that grows its target 8.
* **A lost message** on Port A (`sk_crc_errors` counts them) was about one in two minutes: 250 samples, 42 ms.
  The page fills a gap of up to half a second so that what follows is on time, with the sound before it
  played backwards and faded out over 50 ms, and fades what follows in over 5 ms (`playerPush()`), since
  silence cut in mid-wave is a click.
* **Reads given up at 0.8 s:** replies more than 1.5 s apart went from 12 in ten minutes to 5.
* **The sidekick's heap** (2026-12-23, a sidekick built from its defaults). Free at rest 74 KB, and 48 KB
  while Listen runs: the rings are 24 KB of that, taken at start and given back within 4 s of Stop. Six
  sessions one after another each left the same free, 780 bytes fewer than a fresh start, once. The main
  board holds Listen's working memory statically, in PSRAM, and its heap reads the same before, during and
  after. The lowest the sidekick's heap goes in a session without a fault is its start, a page load with the
  rings taken behind it: 19 to 27 KB (`sk_heap_min`).
* **About once in 40 minutes it fell to almost nothing for under a second, and no longer does.** In two
  soaks of 40 and 45 minutes the mark went to 3,296 and 1,216 bytes with allocations of 1,700 bytes failed,
  beside no stall and no lost link. It was the WiFi driver holding what it had just received: a burst of
  frames sent to every station on the network, each copied into the heap, up to 32 of them
  ([sidekick.md](sidekick.md), **Tasks and cores**, what the WiFi driver may hold). Listen did not cause it;
  its rings left the least room for it. With the driver held to six, 40 minutes of the same soak bottomed at
  22,328 with none failed, and the page was silent 20 s of them in 19 pauses, against 28 to 49 s before.
* **A WiFi stall took it much lower, and no longer does.** With frames arriving and none leaving for 12 s
  (`tools/sidekick_load/tx_stall.py`, with a page listening and nothing else asking), the mark fell to 5,456
  bytes, and to 11,556 when only frames over 200 bytes were dropped. Each read the page had given up was
  still open at the sidekick, a sender blocked in its 4 KB reply until the 20 s every reply is allowed
  ([sidekick.md](sidekick.md), **Tasks and cores**): 6.6 KB each, and with three the whole pool of senders,
  so nothing else was answered either. A Listen reply is now cut 2 s after its first byte
  (`LISTEN_REPLY_DEADLINE_MS`, `http_worker_reply_within()`), since its page gives it up sooner than that
  (`giveUpAfter()`): the same two stalls left 15,808 and 15,264, and at 25 s 14,552 and 18,796, each no
  lower than that run's own start, with no allocation failed in any. Reads given up in a row also wait
  longer, 0.8 s, 1.6, then 3.2, so fewer are left to cut.
* **After a long stall the sound came back, and went again for half a minute.** Through 25 s of nothing
  leaving the sidekick the page's request, the one that keeps the main board listening, sat unanswered: its
  reply was lost, the sidekick sends a lost reply again only after a wait that doubles each time, and the
  page sent no other request until that one was answered. The main board heard none for 20 s and gave the
  radio back, so when the stall ended the page played the 2.6 s the sidekick's ring held and then nothing for
  26 s more. The request is now given up after 2.5 s and sent again (`POST_GIVE_UP_MS`), and no answer stops
  Listen only after 90 s of it (`QUIET_STOP_MS`), where three in a row once did.
* **The page itself**, in Chrome on the bench for ten minutes with 18 swipes of the dial: 5 pauses after the
  start, 15 s of silence in all, 12 of them one outage of the WiFi; Listen was not stopped by it (at a hold of
  ten seconds an outage of eight had stopped it, in two runs of three).

What is left is the outages themselves, which are the sidekick's link and not Listen's: nothing here plays
through 12 s of no network. The runs of 2026-12-22 above were also on a sidekick built from a stale
`sdkconfig`, its WiFi transmit buffers taken from the heap as frames were sent and not set aside
([sidekick.md](sidekick.md), **Tasks and cores**); the heap figures were taken again without that, and the
counts of pauses were not.

## The simulator

`host_mock/sim_listen.cpp` gives `sim_station` both routes, with a made-up band (two voices and a keyed
carrier on 20 m, a steady carrier, a voice and CW on 40 m) run through the real `listen_dsp`, the real
message codec and the sidekick's own rings. `tools/serve_webapp_local.py --sim` therefore runs Listen with no
radio, as an HL2 or, at 48 kHz alone, a QMX, and `webapp/tests/browser/test_listen.js` holds the page to it.

## Not built

* **An AM detector, FM, a notch, noise reduction, a squelch, memories, a signal meter in S-units.** Another
  band or place is a line in `CHANNELLED` or `PLACES`.
* **What other receivers have that this has not**, noted from KiwiSDR and OpenWebRX+ (read for what they do;
  both are GPL and none of their code is here): memories, a squelch, an S-meter, a recording, a schedule that names the
  broadcaster on a channel (EiBi), and decoders for CW, RTTY, fax and SSTV.
* **Audio in the background or with the screen off.** A browser throttles a hidden page's timers; the
  stream then lapses and FT8 returns.
* **Decoding beside listening** (above).
