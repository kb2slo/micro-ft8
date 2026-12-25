# Listen: a receiver for voice and CW

Listen turns the station into a receiver for the ear: a waterfall of a stretch of a band and the audio of one
signal in it, from a Hermes-Lite 2 or a QMX. It never transmits. The main board makes the stream, the sidekick
serves it, and a page of the app draws and plays it (**The page**, below). It is **experimental**: Tools holds
its row under a heading of that name, with a line that it may change or go and that it stops FT8, and the
getting-started sheets do not mention it. `tools/listen_probe.py` speaks the same two routes from a workstation.

**Listen takes the radio.** While it runs the radio's receiver is one wide stream, FT8 and FT4 are not
decoded, and the station refuses a CQ, a reply, Tune, a sweep, and a change of band or channels ("Listen is
on"). It will not start during a transmission, with Tune on, with a CQ or a QSO queued, or during a sweep or
an update. Whoever asks for it asks again every few seconds; twenty seconds without a request
(`PORTA_LISTEN_HOLD_MS`) and the main board gives the radio back to FT8 (`porta_p4_listen_tick()`), so a
listener that vanishes cannot strand the station.

**The work is on the main board.** A 384 kHz stream is 3 MB/s of samples, and Port A carries about 200 KB/s
to a sidekick with 80 KB of heap. So the main board makes the two small things a listener needs, and only
those cross Port A: a waterfall row five times a second (1,024 bytes), and one signal's audio (6,000 bytes a
second, or 12,000 for AM). About 11 KB/s in all, 17 with AM.

## The stream

**The task is one, the radio's part a source** (`poe_p4/main/listen_task.cpp`). `listen_task()` on core 1
holds what is wanted (`listen_task_want()`), runs `listen_dsp` and sends the rows and audio. A transport
hands it a `ListenSource`, a function that reads I/Q frames as floats and says whether Q is negated, when its
stream begins (`listen_task_stream_began()`) and takes it back when it ends. `porta_host_listen()` picks the
transport by the station's radio and refuses any other radio ("Listen needs a Hermes-Lite 2 or a QMX").

**An HL2** (`poe_p4/main/hl2_transport.cpp`). `listen_stream()` runs in place of `stream()` while Listen is wanted. It asks the HL2 for one receiver at
the rate wanted, sets the N2ADR filters for the centre, and builds its packets with
`hl2_encode_control_packet()` alone, which cannot set MOX: nothing in the Listen path can key the radio. The
receiver's gain starts at +20 dB and steps down while the ADC clips, never back up within a stream: 3 dB when more than 1% of a second's status words clipped, 6 dB at once when more than a quarter of a quarter-second's did, and 3 dB when more than 0.1% of four seconds' did, which is an ADC that clips now and then for as long as it is listened to (bench, 2026-12-23: medium wave at night sat at +17 dB so, under the 1%, with the page's overload message coming and going). The page is told of overload for a quarter second with more than 1% clipped, not for a stray word. What a filter byte settled at is kept for a quarter of an hour after its last use (`hl2_listen_gain_start()`), so going back to a band, medium wave above all, starts where it left it and not with seconds of a clipping ADC; a retune that changes the filters within a stream takes the new band's gain, kept or from +20 dB. The centre retunes live as what is asked for moves; a new rate ends the stream and starts another. Samples go through the transport's ring to the task.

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
* **Audio, a sideband.** One `iq_frontend` channel: 150 to 2,850 Hz of one sideband of the carrier asked for, at 6 kHz.
  The lower sideband is the same channel on the mirrored stream. A gain that follows the peak (down at once,
  up over 1.5 s) fills the byte, then G.711 µ-law: 6,000 bytes a second. CW has no path of its own: it is heard as the upper sideband of a carrier asked for 600 Hz below the signal. A carrier moved
  under a running sideband (`listen_audio_retune()`) designs the channel again in place and, moved no more
  than 3 kHz, keeps the level: a few milliseconds of empty filter, no jump in gain. A start, and a carrier
  moved further (another signal), is a fifth of a second of silence while the level is found: the first
  tenth is passed over and the peak of the second is the level begun with. Taken from the first samples
  instead, the level was whatever the radio gave while coming to the band, read 40 dB over a shortwave
  station on an HL2 (2026-12-23), and the gain came back up at the envelope's fall, the audio rising from
  silence over nine seconds; carried from a strong signal to a weak one it did the same. The task asks for
  the same (`listen_audio_settle()`) whenever the stream's centre moved, since the carrier's place in the
  stream then says nothing of whether it is the same signal: a frequency typed, or a place tapped, moves the
  centre with the carrier and leaves the offset as it was (from 5,935 to 6,180 kHz the audio sat 20 dB down
  for three and a half seconds, an HL2, 2026-12-24).
* **Audio, AM** (the wide channel, `listen_wide_t`): a side of its own, at 12 kHz, since a broadcast is wider
  than speech on a sideband. A sideband's 2.85 kHz of a strong local station was "narrow and thin" beside a car
  radio (maintainer, 2026-12-23). The stream is mixed down from the carrier and halved to 12 kHz, both
  sidebands kept clear of aliases out to 5 kHz; a loop turns it so the station's carrier stands still; then
  two detectors side by side, mixed by whether the loop is locked; then a 60 Hz high-pass. The same µ-law:
  12,000 bytes a second.
  * **Locked, it is a synchronous detector** (`wide_detect()`): the real part of the turned channel, low-passed
    at 4,500 Hz, which is both sidebands against the station's own carrier. Both sidebands are 3 dB more of
    the station over the noise; a station off the dial's frequency is heard at its true pitch; and a carrier
    that fades under its sidebands does not distort the audio, which an envelope detector's does. The
    `PORTA_LISTEN_FLAG_LOCKED` bit of the status says so, and the page's line under the waterfall reads
    **carrier locked**.
  * **Unlocked, it is the upper sideband against the dial's carrier,** 100 to 4,500 Hz by a 219-tap filter
    designed for 60 dB, well under the byte's own noise. It needs no carrier at all, so a station too weak to
    lock to, or a sideband voice listened to in AM, is still heard. The two detectors' filters are the same
    length and the sideband is put back at the phase it came in at, so they are the same age and the mix
    between them, 50 ms long, is not a click.
  * **The loop** is second-order, 25 Hz wide: under the audio's low edge, so it follows the carrier and not the
    programme. It looks 300 Hz each side of the dial and pulled a carrier 150 Hz off in the host test. Its
    error is read from the channel low-passed to about 150 Hz and taken against the channel's level,
    for two reasons. The beat of anything else against the loop (a sideband with no carrier, the next
    station's carrier) has a small steady part, which an integrator follows all the way to the range's edge:
    unfiltered, a lone tone 1 kHz up was dragged 300 Hz. And a carrier in a fade then moves the loop little,
    so it coasts through. It is locked once the carrier's average is 0.6 of the channel's level and until it
    is under 0.35; unlocked, its frequency leaks back to the dial's over a second. The channel's level is of
    what the audio's own width holds, the size of the low-passed real part, and not of the whole 12 kHz: the
    next station's carrier is 5 kHz away, inside the 12 kHz, and counted there one 6 dB stronger kept the loop
    from ever being called locked, and a weaker one dropped it in every fade (6185 kHz beside 6180, an HL2,
    2026-12-24: unlocked in 7 of 61 seconds).
  * **Locked, the level is the carrier's:** the gain's envelope is not let under 0.35 of the carrier, half
    being what the detector makes of a fully modulated station. So a pause in the programme does not bring
    the noise up, and the gain follows the carrier through a fade, as an AM receiver's does. A peak over that
    still takes the gain down at once.
  * **4,500 Hz and not more:** on shortwave the next station's carrier is 5 kHz away, and would be a whistle.
  * **The high-pass is for the carrier,** which sits at 0 Hz of the audio, stronger than anything it carries:
    left in, it would fill the byte with nothing a speaker plays.
  * **The lean: locked, a sideband with the next station's in it is left for the other.** A station 5 kHz
    away puts its own sideband across this one's, strongest at the top of this audio, where the low end of
    its programme lands and this one's is weakest. So each sideband's power over 3 kHz is kept (the lower
    sideband is the real part less the upper), averaged over half a second, and once one holds four times the
    other's, and more than a carrier 30 dB down would, the audio is the other alone
    (`listen_audio_lean()`); it is both again when the ratio is under two and has not been over four for
    five seconds, since a programme has pauses. Each sideband alone is as loud as the two together, and the
    change is a 0.2 s slide. The status says so (`PORTA_LISTEN_FLAG_UPPER`, `_LOWER`) and the page's line reads
    **carrier locked, upper sideband**. 6 dB and not less: fading alone held the two sidebands of a lone
    station 3 to 6 dB apart over two seconds on the air (7355, 7435 and 11780 kHz, 2026-12-23), and a
    needless lean costs the 3 dB two sidebands have over one.
  * **On the air** (an HL2 at night, 2026-12-24, read by an agent from the station's status): 6180 kHz and
    6190 kHz, each 5 kHz from a station 19 dB stronger on 6185. Before this the loop was called locked in 1
    of 36 seconds on 6180 and 0 of 41 on 6190; after, 39 of 40 on each, the far sideband alone for 26 to 29 of
    them. 6185 itself, three stations of like strength 5 kHz apart (7360, 7365, 7370) and six stations alone
    were locked every second and never leaned.
  * **Measured on a model** (`tools/listen_fading/fading.py`, 2026-12-24): speech as the
    station, music as the next one 5 kHz up, each through its own two-path fading channel, noise 40 dB under
    the carrier in 9 kHz. With the next station 12 dB stronger the loop was locked 0 to 29% of the time
    before this and all of it after, and what is heard in the speech's pauses went from 3 to 7 dB under the
    speech to 18 to 20 dB under. With the two equal and fading, locked 70 to 81% before and all of it after,
    pauses from 6 dB under to 16 to 17. A station alone measured the same before and after, in every
    channel, and never leaned. With noise 25 dB under the carrier the noise is most of what the pauses hold
    and the gain is 0 to 3 dB.
  * **Tried and not built** (the same model, 2026-12-24): each sideband detected alone and the two put
    together band by band, the stronger chosen or the two brought into phase and added. Against both
    sidebands on the loop's carrier it was within 1 to 2 dB of spectral distance in the worst channel and no
    better in noise, so the detector is as it was.
  * `iq_frontend` is FT8's and is not changed for this: its half-bands keep only its own 2.7 kHz clear. The
    wide channel designs its filters with the same Kaiser functions (`iq_kaiser.h`). The loop and the
    detectors are written from the textbook forms; wdsp's SAM, which is GPL, was not read.

## The wire (Port A v36, `components/porta_proto`)

* **`PORTA_ACT_LISTEN`**, from the sidekick: off, or the whole of what is wanted, every time: rate, centre,
  the view's edges, the carrier (0 for no audio) and the side: the upper sideband, the lower, or AM. The same
  message is the keep-alive.
* **`PORTA_MSG_LISTEN`**, from the main board, its first byte a kind: **status** (once a second and on a
  change: a generation, what is being heard, the row's bins, the audio's level, the receiver's gain, overload
  and audio flags, packets lost), a **row** part (generation, row number, offset, up to 249 bytes: a row is
  five messages) and **audio** (the count of samples before these, so a lost message is a gap of known
  length, then up to 250 µ-law bytes). The generation changes when the view does, so a row is drawn in the
  view its status gave. **The audio's rate is its side's,** 12 kHz for AM and 6 kHz otherwise, and the side is
  in the status: when it changes, what is held of the last side's audio is sent first, then the status, so one
  audio message is of one rate and a reader knows which.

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
  `on <rate_hz> <center_hz> <view_lo_hz> <view_hi_hz> <carrier_hz> <usb|lsb|am>`. The reply is the main board's:
  `{"ok":true}` or its refusal.

**Why two rings.** Over WiFi a poll now and then takes a second or more. The rows
are nearly half the stream's bytes, and in one 16 KB ring with the audio, as this first was, a reader 1.5 s
late had lost both: eight holes in the audio in five minutes on the bench. Apart, the audio's ring holds
2.6 s (1.3 s of AM, at twice the bytes: the sidekick's heap has no room for a longer ring) and the rows' 1.4 s
(seven rows), so a late reader loses a strip of waterfall and no speech, and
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

## The page (`webapp/app/listen.html`, `listen_core.js`)

Logic in `listen_core.js`, tested under node (`webapp/tests/test_listen_core.js`, which reads the firmware's
constants from its headers); markup, polling, drawing and sound in `listen.html`. Reached from Tools, whose
row, under the **Experimental** heading, turns amber while Listen has the radio; Operate's slot bar reads
**No audio · Listen has the radio**.

* **A QMX is offered only what it tunes to** ([radio.md](radio.md), **What a QMX tunes to**). From the config
  reply's `radio_band_hz` and `radio_rx_outside`, `reachOf()` makes the centres the radio can be asked for:
  its bands' ranges, cut to the amateur bands when the radio stays in them, each 12 kHz down, since a stream's
  centre is the radio's oscillator. A band, a stretch or a group none of which is in reach has no chip
  (`reachOffers()`), a view dragged past the reach stops at its edge (`reachView()`), and a frequency typed,
  kept or spotted outside it is refused in words (`reachHolds()`). The main board refuses the same things and
  reads the dial back, so the page's copy of the rule only saves asking. An HL2 has no reach: it tunes
  anywhere.
* **A QMX's `RX outside band` is set here, and never as the page's main business** (maintainer, 2026-12-23: on
  this page and not in Settings, so what is experimental stays in one place; and not a standing button, since
  it is a setting most change once and it writes to the radio's EEPROM). A radio kept inside the ham bands
  shows the group it cannot reach, **Broadcast**, as a dashed chip. A tap on it opens a note under the groups:
  why, what letting the radio out also changes (its own knob tunes outside the bands too, and 60 m is not held
  to its channels), and **Let it tune outside** beside **Not now**. So the write is a second, deliberate tap
  (`setOutside()`, `POST /api/radio/setting` with `radio_rx_outside_band`, [radio.md](radio.md), **The
  radio's settings in Radio & bands**). The page then asks for the config reply until it says what was
  written, for up to 8 s, and goes to the group that was asked for. A radio let out has nothing over the
  waterfall: the way back is a line at the foot of the page, **Keep it inside**. Neither button works while
  Listen runs, and the note says so. A group opens on a band the radio reaches (`groupBand()`).

* **Four groups** head the page (`groups()`): **Ham**, **Broadcast**, **Utility** and **Parks**. Under one are its
  bands, and under a band its stretches. A group remembers the band it was on; a group not yet visited opens by
  the hour on the browser's clock, the band nearest 6 MHz from 18:00 to 06:00 and nearest 12 MHz by day
  (`groupOpens()`, `sectionOpens()`): rough, and right more often than a fixed choice.
* **Channelled bands** (`CHANNELLED`): **US AM broadcast**, medium wave from 530 to 1,700 kHz (10 kHz channels, as in the Americas), the shortwave
  broadcast bands from 90 m to 11 m (5 kHz; 41 m starts at 7,300, where 40 m ends here), and under Utility
  **CB 11 m**, forty channels 10 kHz apart from 26,965. A shortwave band is as wide as its stations are, not
  as its allocation: 60 m to 5,150, 49 m 5,800 to 6,300, 41 m to 7,600, 31 m 9,250 to 10,000, 25 m 11,500 to
  12,200 and 16 m from 17,400. Broadcasters sit on those shoulders (the strongest shortwave station heard
  here on 2026-12-23 was on 5,850, and 9,395 and 9,955 were among the rest), and outside a band a tap is
  taken for a voice on a sideband. The edges are where EiBi's schedule for winter 2026 (`sked-b26.csv`) still
  lists five or more broadcast frequencies in 50 kHz beside the band. One wider than the widest stream is as few equal
  stretches as each fit one, each sharing a channel with the next (`channelStretches()`): the US AM band is
  four of 300 kHz, 19, 25 and 31 m three, 60, 49, 16, 13 and 11 m and CB two, so every channel is in a stretch a tap opens.
  Their stations are AM, and are tuned as AM (`modeAt()`;
  **The DSP**, Audio, AM): locked to the carrier where there is one to lock to, and otherwise the upper
  sideband from the dial's, exact because the dial sits on the channel. So a tap there lands on the nearest
  channel, the step buttons move a channel, and
  stations are found by channel and not by shape (`findSignals()`, kind `am`): a channel is listed when its
  carrier, averaged over the hold, is over the floor and 8 dB over what is 1.5 and 2.5 kHz to each side, which
  a carrier is over its own sidebands and a strong neighbour's splatter is not. **On shortwave a carrier with
  nothing beside it is a station only once it has moved:** the hold keeps each bin's least and most over its
  last twenty seconds, and a carrier that has stayed within 4 dB for all of that, with nothing 3 dB over the
  floor 1.5 and 2.5 kHz to its sides, is not listed. Such a carrier is something in the house, since a
  station's comes by the sky and fades, and without this they led the list: six of them 80 kHz apart across
  31 m on the bench, 20 dB over the floor, each within 3.5 dB of itself over 22 s, where fifteen stations on
  49 m with no sidebands to see in so wide a view each moved 15 dB or more (an HL2, 2026-12-24). Replayed
  through `findSignals()`, 90 s each of 60, 49, 41 and 31 m at dawn: none of the six was listed at any look,
  and of some forty stations all were listed as before, three of them 2 to 5 s later, and WWV on 5,000, the
  stillest, at nine looks in ten, which the list's own memory covers. By day, a minute each of 49 to
  16 m after sunrise with the six gone quiet: 80 stations, 75 listed as before and five 1 to 5 s later. A still carrier with sidebands to see
  is a strong station nearby and is listed at once; medium wave is not asked at all, a station there coming
  along the ground and as still. A view's first two seconds of rows are left out of this: they are the radio
  arriving, 20 dB under what follows, and would make every carrier one that moved. On CB a voice with no carrier
  is also looked for, as the lower sideband its sideband users keep to, and a channel is named by its number
  (`channelName()`).
* **Places** (`PLACES`), the rest of Utility: single frequencies by kind, **Time signals** (WWV, CHU),
  **Aviation** (the New York and Shannon weather broadcasts, the Atlantic and Caribbean air routes),
  **Military** (the US Air Force's HF network, and the Buzzer), **Marine** and **Beacons & nets** (the NCDXF
  beacons, W1AW's code practice, the maritime and hurricane nets, and where slow-scan pictures are sent on
  80, 40, 20, 15 and 10 m, each on its band's sideband). A place's chip opens 24 kHz about it at
  48 kHz, the finest waterfall, and tunes it at once, the time signals as AM. Outside the ham bands a voice is taken as the upper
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
  last half minute of the audio as it arrives (`newTape()`), so the button works after the thing
  worth keeping was heard. A retune empties it, so a file is one frequency, and it is named for it:
  `listen-14285.0kHz-usb-20261223-031507Z.wav`, 16-bit mono at the audio's rate, 6 kHz or AM's 12 (`tapeWav()`;
  720 KB at most), the time UTC. The tape is the audio as the station sent it, and the file is that put
  through what the listener has on now (`tapeWav()`'s `nr`, and AM's de-emphasis): it is what was heard,
  but for CW, saved 2.7 kHz wide, before the page's CW filter.
* **What the page does to the sound** (`listen_clean.js`, under node in `webapp/tests/test_listen_clean.js`),
  on each sample as it comes from the station and before all else in the player:
  * **AM's treble comes back down.** A US AM station lifts its treble by NRSC-1's modified 75 µs curve
    (up from 2,122 Hz, levelling from 8,700 Hz) and a receiver is to undo it; played flat, a station is thin
    and its hiss sits where the ear is keenest. One pole and one zero at 12 kHz, fitted to the curve within
    half a dB to 4.5 kHz (`newDeemphasis()`): 6.5 dB down at 4.5 kHz. Every AM signal gets it, a shortwave
    broadcaster too, which has no such standard: there it is a treble cut that costs a little brightness and
    takes as much hiss.
  * **A transmitter's hum is taken out, in AM** (`newHum()`), before the rest. Some broadcast transmitters
    hum at twice the mains frequency and its multiples, 45 dB over the audio beside it on one tropical-band
    station (4,840 kHz, 2026-12-24). Locked to the carrier the audio is at its true pitch, so the lines sit
    on multiples of 50 or 60 Hz exactly. Every two seconds the page measures each multiple up to 360 Hz
    against the audio 8 Hz each side of it; a line that stands 12 dB over for seconds on end, while the mains
    line or twice it does too, gets a notch 5 Hz wide, until it is under 6 dB. A steady tone alone on a
    multiple is programme and is left, and with no hum the samples pass untouched. There is no control: it
    does nothing an ear misses. On that night's recordings 120 Hz came down 49 dB on 4,840 kHz, 41 dB on
    5,935 kHz and 30 dB on 5,920 kHz, with the audio 9 Hz away within half a dB; hum that comes and goes
    (5,850 kHz) is not found, and WWV's 100 Hz time code is taken for 50 Hz hum and notched.
  * **Noise reduction, the listener's choice** (the **Noise reduction** button beside the volume, kept in
    this browser's `localStorage`; on until turned off, the maintainer preferring it on for twelve of thirteen
    stations heard both ways, 2026-12-24), in every mode. The audio in pieces of 21 ms, four
    to a sample, each to its spectrum, each bin turned down by how little of it is signal and never by more
    than 12 dB (a Wiener gain, its signal-to-noise estimate carried from piece to piece by the
    decision-directed rule, which keeps what is left from chirping). A bin's noise is the least its power,
    smoothed over 50 ms, has been in the last 1.6 s: speech and music leave every bin for a moment in that
    long, hiss does not, and a steady whistle is learnt as noise with it. It errs low where a station's
    noise comes up as it fades, and then turns the hiss down less, not the programme more. What comes out
    is one piece later than what went in. A retune starts it over. Measured on clean speech and on music
    with hiss mixed in at 12 dB (2026-12-23): what is not the programme 5 dB less under it, and 12 dB less
    in its pauses; at 30 dB, where nothing needed doing, it costs 2 dB of that 30. On this station's own
    recordings of medium wave at night the quietest passages came down 6 to 13 dB and the loudest 1 to 3,
    most of that the de-emphasis.
  * **Why in the page:** it is a listener's taste, it costs the station nothing, and it changes with a
    reload. The station's audio is the same for every page.
* **What is heard is marked on the waterfall** (`draw()`), in a colour neither the waterfall nor the axis
  uses (`MARK_COLOUR`): a pointer on the axis at the frequency, which is found at any zoom; a bar across the
  top of the stretch heard (`heardBand()`) with an edge down each side, never under 7 pixels apart; and a
  tick under the bar at the carrier, or for CW at the signal. Nothing is drawn over the signal itself
  (maintainer, 2026-12-24: the white line and faint wash before it were hard to find and sat on the signal).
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
* **Where to listen.** A band, then one of its stretches: **Phone**, or **CW & data** below it
  (`PHONE_FROM`, the US band plan's edges: a guide to where to look and what a tap means, never a limit).
  `planSection()` picks the slowest rate whose flat part (92% of it: the edges fall into the decimating
  filter) holds the stretch, for the finest waterfall: 384 kHz for 20 m phone, 192 kHz for 40 m's. A stretch
  wider than any stream (10 m, 80 m phone) opens on its low end; dragging moves the view, and the receiver
  retunes only when the view leaves the stream's flat part.
* **Whose it is.** Under the readout a line says what the frequency heard is and who may transmit there in the
  United States: `20 m · Phone · US: General and up` (`planAt()`, from `US_PLAN`: 47 CFR 97.301 and 97.305,
  as the ARRL's chart of the bands draws them). It names the lowest of today's three classes with the stretch:
  **Extra only**, **General and up**, **Technician and up**. A Technician has 10 m to 28.5 and CW on parts of
  80, 40 and 15 m and nothing else on HF, so those read "General and up, Technician on CW" and no stretch says
  all classes; Advanced, not issued since 2000, is said second where it has what General has not ("Extra, and
  Advanced"). Along the waterfall's axis Extra's own stretches and a Technician's are each a colour over the
  phone line, with a tick where a stretch ends (`planIn()`). Names over the waterfall mark where activity
  gathers by convention (`HAM_SPOTS`, and FT8's and FT4's dials from `bands.js`): the beacon chain, SSTV, the
  low-power calling frequencies, WSPR, 60 m's channels. All of it is for a listener to read: Listen does not
  transmit, the station's own transmit rules know nothing of the table, and outside the US it is another
  country's rules that apply.
* **What is there.** `findSignals()` looks at each bin's peak over the last three seconds of rows, which
  holds a voice between syllables, and takes runs 7 dB over the floor (a low quantile, which a crowded band
  does not lift), joined across dips of 350 Hz. In a phone stretch a run as wide as speech is a **voice**. A
  run's edges are a strong signal's skirts as much as the signal, so the voice's own edges come from its
  average over the hold, where it falls 14 dB under its top, placed between bins by the slope there. Its
  sideband is the band's (lower below 10 MHz but for 60 m, upper above). Its carrier is read at its
  **cliff**: a sideband ends at once on its carrier's side, where its bass is about 150 Hz off, and only
  tails off on the other, so the carrier is put where the average falls most from one bin to the next, on
  the carrier's side of the strongest bin. A reading within 400 Hz of a whole kilohertz, where nearly every
  station sits, is taken as that kilohertz (`voiceCarrier()`), and any other as read, to 100 Hz. The edge is
  not used for it: a strong station's splatter past its carrier, 12 to 20 dB down while it is loud, carries
  the edge out with it, and the strongest voice on 40 m, on 7,133 kHz by its own cliff in a 48 kHz view and
  by ear, was read as 7,134 in 25 of 81 looks over two minutes and in none from the cliff, the band's nine
  other strong voices reading the same either way (an HL2, 2026-12-24; upper sideband, the same code
  mirrored, was not tried on the air). Below
  the phone stretch a narrow run is **CW**, tuned on its strongest bin, and a wide one is **data**, heard as
  the upper sideband from the kilohertz below. A narrow run in a phone stretch is a carrier and is not
  offered. The 150 and 400 Hz come from those two minutes of one band.
* **The list is of frequencies in use** (`trackSignals()`), not of what the last second showed, which would
  jump under the finger: a voice stops between overs and its estimate moves with what is said. One found is
  kept, by frequency, for 90 s after it was last heard (CW 20 s, data 30 s), dimmed with how long ago, since a
  QSO's other side is about to answer there; its frequency changes only when three looks running agree on
  another; fourteen at most. The rows are changed in place, so a row built again under a finger does not lose
  the tap. The same list marks the waterfall's axis.
* **A tap** on the list tunes that signal; on the waterfall, the signal under it, or failing one, the
  band's mode there with the tap taken as the middle of a voice. LSB, USB, CW and AM override the mode.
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
  interpolator takes the audio's rate straight to the browser's (the player learns it from each status,
  `playerRate()`: a change of side starts the queue again at the new rate, its target as long in time), trimmed by up to 1% toward keeping the queue at
  its target, the queue averaged over four seconds so the trim does not follow each burst. CW goes through a
  300 Hz band-pass at 600 Hz and a levelling of its own, since the main board levelled the whole 2.7 kHz.
* **The sound goes on with the phone locked** (`playThrough()`). A phone stops a page's Web Audio when it
  locks or the browser goes behind another app, and keeps a playing `<audio>` element going, and the page's
  script with it. So the sound, after everything the page does to it, is sent into a stream
  (`createMediaStreamDestination()`) that a hidden element plays; where a browser has no such stream or the
  element will not play, it goes straight to the speaker as before. The audio session is asked for as
  playback (Safari's `navigator.audioSession`). The lock screen shows the frequency and mode
  (`showPlaying()`); its pause stops Listen and gives the radio back, and its play starts Listen again on the
  same frequency, as **Start** would. Locked, the page's timers run about
  once a second, and the queue's growing target (**The sound**) is what covers that. The waterfall is not
  drawn while hidden, and FT8 stays stopped until Listen is. On an iPhone (the maintainer, 2026-12-24): 590 kHz
  AM played on with the phone locked, the lock screen reading `590.0 kHz AM`, `micro-FT8 Listen`.
* **The signal meter,** under the frequency while a signal is tuned, on an HL2: the reading as an operator
  says it (`S7`, `S9+20`), a bar on an S meter's scale, and dBm at the antenna. All of it is the page's, from
  what the station already sends (`bandPowerDb()`, `meterDbm()`, `sMeter()`, `meterStep()`).
  * **What is measured** is the power in the stretch the audio is heard from (`heardBand()`: a sideband's
    2.7 kHz, CW's 300 Hz, AM's 9 kHz), summed from each waterfall row, five a second. Zoomed in past a
    stretch's edges, it is what is in view. So band noise reads
    higher in a wider mode, as on any receiver. A row byte is the strongest of the transform's bins it covers
    and the window spreads everything over 1.5 bins, so the sum is corrected by how many bins a byte holds
    (`rowSumGain()`): exact at one bin a byte, and within 2 dB at eight, where a tone and noise want
    corrections 2.9 dB apart and the one used is midway. On the air the same signal read within 3 dB from
    25 kHz across to the whole 384 kHz stream (a local AM station, quiet 20 m, FT8's 14,074; an HL2,
    2026-12-24).
  * **dBm** is that, less the radio's gain (the status's `lna_db`, which Listen steps down under a strong
    signal), plus the radio's full scale at no gain: +16 dBm on an HL2 ([hl2.md](hl2.md), **Facts**), which
    is other operators' measurement and not this bench's. Unproven against a signal generator
    (TEST_PLAN **Unverified**). A QMX has no figure and shows no meter.
    One thing on this bench agrees with it: a quiet frequency in a sideband's width read −75 dBm on 160 m,
    −81 on 80 m, −92 on 20 m, −97 on 15 m and −107 on 10 m (mid-morning, an end-fed wire, 2026-12-24), where
    ITU-R P.372's man-made noise for a residential place gives −75, −84, −99, −104 and −107: within 7 dB on
    every band, which a full scale of 0 or +3 dBm, two clients' figures, would put 13 to 16 dB under it. An
    antenna and a neighbourhood are not a signal generator, so this is a check that the figure is not far
    off, and no more.
  * **S units** are IARU Region 1's below 30 MHz: S9 is −73 dBm and a unit 6 dB, so S1 is −121; over S9 it
    reads decibels. The scale gives S0 to S9 six tenths of the bar and S9 to S9+60 the rest.
  * **The needle** rises at once and falls 12 dB a second, so a voice reads its peaks and not the gaps
    between words, as a receiver's meter rides its AGC (the recommendation asks for a fast attack and a
    decay of half a second or more). It starts again at another signal.
* **The CW decoder** (`listen_cw.js`, under node in `webapp/tests/test_listen_cw.js`): in CW, the audio as it
  arrives is read as Morse, and the last of it shows in a line over the waterfall with the sender's speed.
  It is the page's, like noise reduction: it costs the station nothing and is one listener's wish. It reads
  what arrives, which is heard about half a second later, the player's queue. Written from how Morse is sent,
  not from another decoder.
  * **The tone** is looked for across what the listener hears, 300 to 2,200 Hz every 25 Hz (a Goertzel
    filter each, over 40 ms, averaged over a second): a strong station well off the pitch is heard through
    the skirts of the page's CW filter, and what is heard is read (the maintainer, 2026-12-24, on a station
    825 Hz from a tap on 20 m). A tone counts when it stands four times over the middle of all the
    frequencies and over what is 100 Hz each side of it. One within 350 to 900 Hz, about the pitch, is read
    before a stronger one further off, and held for ten seconds after it last stood for a second, so a
    station pausing for an answer is not left for another's; with none standing anywhere the decoder stays
    near the pitch. It moves to another frequency only when that holds twice the power, or to come back
    near the pitch.
  * **The key, through six lengths at once** (`LANE_S`). The audio is mixed down from the pitch and summed as
    a wave over 16 ms (60 Hz wide, so a tone a little off the pitch, or sliding, is all there), and those
    sizes are averaged over 20, 30, 45, 68, 100 and 150 ms, each a **lane** with its own marks, dot and text.
    How long the average is decides how weak a signal is read: over a whole dot it holds the least noise a
    dot can be told through, and the speed is not known beforehand, so every length is read and the text
    given is one lane's (`choose()`): of the lanes reading, the one whose marks are nearest dots and dashes
    of its own dot, then whose length is nearest the sender's dots; another is gone to only when it has been
    the better by a margin for half a second, since a change can cost a letter, and never to one that reads
    worse because the given lane's signal has stopped. Lanes time their letters alike, so the one that takes
    over goes on from the last letter given.
  * **Down** is over 0.45 of the way from the noise's size to the signal's, and up under 0.35, a move taken
    once it has lasted a sixth of the lane's length. The moment read is three lane lengths back, and the
    signal's size is its average while down, no more than its greatest from three lengths before that moment
    to three after: it rides a fade, and the first milliseconds of a mark, which stand over the rest where
    the station's levelling opened up in the gap before, do not set it. It must also be 1.6 times what is
    each side of the pitch at that moment, and the signal over the noise by a margin that is the lane's own
    (3.2 times the noise through the shortest, 1.7 through the longest, which hears less of it) and a quarter
    of the strongest it has been in the last seconds. The noise is read 250 Hz each side of the pitch and
    the quieter side taken. So the station's levelling, which brings the noise up between words, does not
    open it, a crash of static is not a mark, and what is left when a strong station stops is not read.
  * **The speed** is the dot's length that most of the last 24 marks fit, as a dot or as a dash three times
    it (`dotOf()`); a few false marks do not move it, and marks all of one length say nothing. A mark is a dot
    when it is shorter than the middle, as ratios go, of this sender's dots and dashes, so a hand whose
    dashes are short of three dots is still read (a `73` came out `74` when the line was at two dots). A
    letter ends at a gap of a dot's mark and the gap inside a letter together (`unit2()`): where the key is
    taken to move shortens the one as it lengthens the other, and the pair is two dots when neither is one.
    A word is ended by a gap of two and a half of those or, for a hand that spaces its letters wide, 1.7
    times its own letters' gaps (`wordGap()`), which otherwise came out a letter a word. When the last eight
    marks alone give a length a quarter off, another station has answered and the older marks are let go.
    The speed shown is from that pair too.
  * **Nothing is read that is not sending** (`fits()`): a lane gives text only while four fifths of its marks
    are a dot or a dash within 1.3 times, a fifth of them dashes (what noise leaves through a lane is about
    the lane's length, a dot's, and seldom three times it), and its sender's dots 0.7 to 2.2 of the lane's
    length; until then marks are held, and read from the first word's gap they fit after. A dot is 26 to
    300 ms, 40 to 4 words a minute.
  * **Measured** (`node webapp/tests/listen_cw_bench.js`, 2026-12-24: the share of a 118-letter text right,
    two runs, the tone key down over the noise in 50 Hz). The first decoder, one 24 ms average and a
    threshold on the peak, is in brackets.

    | Words a minute | 16 dB | 13 dB | 10 dB | 8 dB | 6 dB |
    | --- | --- | --- | --- | --- | --- |
    | 13 | 99 (100) | 100 (93) | 100 (0) | 95 (0) | 64 (0) |
    | 20 | 100 (100) | 99 (0) | 96 (0) | 79 (0) | 34 (0) |
    | 28 | 100 (9) | 97 (0) | 84 (0) | 61 (0) | 20 (0) |
    | 35 | 100 (1) | 99 (0) | 73 (0) | 50 (0) | 2 (0) |

    Fading 14 dB every three seconds with every length up to 15% off, at 30 dB: 98 to 99 (76 to 88); at
    20 dB, where the troughs are under the noise, 69 to 80 (22 to 41).
  * **On the air** (20 m and 30 m, an HL2, 2026-12-24; seven recordings of stations whose text is known from
    its sense, scored by the nearest stretch of what came out): 92.7% of 245 characters, against 93.5% for the
    first decoder, so no better on strong stations: `CQ DE W1AW/4NC` and `SOUNDS L IKE U G OT THAT PADDLE
    MASTERED` now right where they were not, `CQ POTA` now `C□OTAN` where it was right. Two recordings of an
    empty frequency gave nothing and eight letters. A recording of a weak, broken signal the maintainer
    could hear (20 m, 14,041 kHz) gave nothing from either. It is a help to the ear, not a replacement for
    it, and a recording whose text is known, such as W1AW's code practice, is what would measure it on the
    air.
* **The SSTV decoder** (`listen_sstv.js`, under node in `webapp/tests/test_listen_sstv.js`): on a sideband,
  the audio as it arrives is watched for the header a slow-scan picture starts with, or the lines of one
  already going, and the picture is drawn
  above the waterfall as its lines come, 320 by 256, with **Save picture** (a PNG named for the frequency and
  the time). Nothing switches it on: neither is something a voice makes. A picture stays, with where
  and when it was heard, and the last six that came to eight lines are kept in a strip under the one shown,
  newest first. **They are kept with the browser** (`sstvKeep()`, an IndexedDB database of their own,
  `microft8_listen_sstv_v1`: a picture is a third of a megabyte as drawn, too much for the settings' store),
  so a page opened again has them, as the strip alone until one is tapped or one arrives, and **Clear** lets
  them all go. A browser with no such store (a private window) keeps them until the page closes. A tap shows one, and it stays shown while newer ones arrive beside
  it (`sstvBegun()`), the one arriving drawn on in its own small picture, its edge dashed, and the note
  saying that another is arriving. Every program read for this keeps what it received (MMSSTV and QSSTV save each picture,
  OpenWebRX+ has a browser of them). In the page for the CW decoder's reasons, and read from what
  arrives, not from what is played. Written from the modes' published timings, not from another decoder.
  * **The modes:** Scottie 1 and 2 and Martin 1 and 2 (`MODES`, by the header's code), nearly all of what is
    sent on HF. A header for any other starts nothing; Robot and PD modes are not built.
  * **The frequency.** A picture is one tone whose frequency is the brightness, 1,500 Hz black to 2,300 Hz
    white. The audio is turned down by 1,700 Hz and kept to 900 Hz each side (`hear()`), and the turn of
    that from one sample to the next is the frequency, a value a sample at 6 kHz. A pixel is 1.4 to 2.7
    samples, so a picture is soft across, about as a 2.5 kHz channel carries it. The 8-bit audio and the
    station's levelling cost nothing: the picture is in the frequency.
  * **The header** (`header()`): 300 ms of 1,900 Hz, then a start bit of 1,200 Hz, seven bits of the mode's
    code lowest first (1,100 Hz a one, 1,300 a zero), a parity bit that makes the ones even, and a stop bit,
    30 ms each. It is looked for every 2.5 ms, and counts when the leader is steady, every bit is within 80 Hz
    of a value it can have, the parity is right and the code is a mode read. **How far the leader is from
    1,900 Hz is how far off the dial the sender is,** up to 200 Hz, and the picture is read against that: a
    tap on the waterfall is seldom nearer, and untaken it would tint the whole picture.
  * **Each line keeps time by its own pulse** (`line()`): 1,200 Hz for 4.9 ms (Martin) or 9 ms (Scottie),
    looked for 4 ms each side of where the lines before put it. Each one found moves the time half way and
    the line's length a little, which follows a sender's clock up to half a percent from ours: drawn to our
    clock alone such a picture slants. A line whose pulse is not found is drawn where the lines before put
    it, so a fade costs its own lines and not the shape of the rest.
  * **Lines that have moved are found again** (`wide()`). A pulse not where it was looked for may be
    elsewhere: samples lost that nobody counted, or a sender's stumble. The whole line each side is then
    looked through for one, by the joining's test against this picture's own frequency, and one found a line
    after the last is where the lines now are: two or three lines spoiled, and the picture goes on. Before
    this a picture whose lines moved was given up with its tone still there and joined again as another
    (a recording off the air, and the maintainer's strip of part pictures, 2026-12-24).
  * **A picture ends when its tone does** (`alive()`), not when its pulses stop being found: a tone's
    frequency moves little from one sample to the next (under 130 Hz for most of a line; 40 to 110 Hz in the
    middle off the air) and noise's a great deal (170 to 220 Hz). 15 s of lines with neither two pulses
    running nor a tone ends the picture as lost, and so does tuning away.
  * **Speckle is taken out where it stands out, and nothing else is touched.** A weak signal's picture is
    dots of any colour, where noise outweighed the tone for a sample, and streaks of them through a fade.
    A sample 150 Hz or more from the middle one of it and its two neighbours is read as that middle one
    (`steady()`), and a pixel's colour 48 or more (of 255) from the middle one of it and those above and
    below is shown as that (`mend()`; the picture keeps its lines as read beside the lines as shown). A
    strong picture is left as it was read; a line one pixel tall in strong contrast is the one thing lost.
    On 40 m (2026-12-25 UTC, a Martin 2 picture at S6) flat colour came out flat and
    the callsign could be read, where before it could not.
  * **A picture already going when it is tuned in is joined** (`seek()`, `pulse()`), since most are: a tap
    on a signal comes after its header, and so does every program that reads these (QSSTV finds the mode
    without the header by default; OpenWebRX+ does not, and says it loses such pictures). With no picture
    going, the audio is looked through for line pulses: a stretch of a pulse's length within 200 Hz of
    1,200 Hz, steady, and 200 Hz under what is each side of it. Four of them a mode's line apart are that mode
    (the four lines are 227, 278, 428 and 446 ms), the picture is drawn from the fourth, from its top, and
    how far the pulses are from 1,200 Hz is how far off the dial the sender is, a rough word from four
    pulses in noise (89 Hz for a station a header put 21 Hz the other way, 40 m, 2026-12-25 UTC), so each
    pulse found after moves it a tenth of the way to what that pulse's middle says (`OFF_PULL`; 34 Hz by
    that picture's end: noise pulls a weak tone's frequency toward the middle of the audio, and the pulses
    with it). Black in a picture sent low
    of the dial looks like a pulse and comes a line apart too: it is told by the true pulses 300 Hz below it.
    The page says "joined part way" and counts its lines. **A picture cut short** (lost, begun over by the
    next, tuned away from, or one joined that ran to the full height) **gives back what it drew after the
    last two pulses found in a row** (`cut()`): that was noise.
  * **A weak picture is joined, and held, by its lines laid over each other** (`fold()`, `refold()`,
    `foldOne()`). At S6 in noise few pulses pass that test alone and four running seldom do: on 40 m
    (2026-12-25 UTC) two pictures were joined 57 lines in, and started 15 s into another the decoder joined
    nothing for its last 43 s. So every second with no picture going, the last 3.3 s of frequencies are cut
    into each mode's lines and the middle value taken down each column: noise is as often above as below, and
    the pulse stands where it is. It is one if the lowest stretch a pulse long is near 1,200 Hz (up to 150 Hz
    above the 200 Hz allowed, since noise pulls a weak tone's reading up), 150 Hz under both flanks, 80 Hz
    under everything else in the line, and each half of the lines alone puts it in the same place; the
    picture is drawn from the first of those lines. **A picture going is held the same way:** when a line's
    pulse is not found alone, every fourth line the lines before are laid over each other, and the pulse
    where it should be, in all of them and in the later half alone, counts those lines as the picture's and
    says where they are. **What is found only so is not shown until eight of its lines have had their pulse
    found alone,** the second running or later: a signal under the noise altogether passes the laying-over
    and draws snow. Off the air the weakest pictures that could be made out had 14 such lines or more and
    snow 6 or fewer. A picture joined by four pulses needs two such lines: a keyed tone near 1,200 Hz gave
    four pulses a Martin 1 line apart once, and 14 lines of snow were kept. **What it costs:** a weak picture
    appears some seconds late, whole to there, and the page's processor time for the decoder with nothing to
    draw goes up by half (10.2 s to 15.4 s for 15 minutes of noise under node on a workstation).
  * **Samples the station says went missing are counted in** (the audio's `gap`, **The wire**), drawn
    black, so the lines after are on time: the eighth of a second a weak WiFi link loses now and then (bench,
    2026-12-24: 750 samples once in five minutes, where two reads together went 2.8 s unanswered and the
    sidekick's ring holds 2.6) spoils part of one line and shears nothing. More than 5 s missing ends the
    picture.
  * **Measured, in the test only** (2026-12-24): each mode read whole from the test's own sender
    (`webapp/tests/sstv_encode.js`, written apart from the decoder); 120 and 150 Hz off the dial with the
    clock a fifth of a percent out, colours right and no slant; in noise with the tone 5 dB over it in 3 kHz,
    rough and in place, with no header found at 3 dB; with 750 and 250 samples missing, and through
    a fade of 8 s. Noise, a voice's tones, a carrier on 1,900 Hz, a header with its parity wrong and one for
    Robot 36 start nothing. Joined sixty lines in, each mode is known and drawn from four lines on to the
    picture's end and no further, and so 140 Hz off the dial with the clock out; Morse on 1,200 Hz and a
    teleprinter start nothing. In noise what is shown is nearer the picture sent than what was read, and
    lines two pixels wide and two tall in a clean picture are shown as read. With 700 samples gone uncounted and 300 heard twice, a picture is still the
    one picture to its end, in place again within ten lines of each.
  * **Off the air, one picture** (bench, 2026-12-24, an HL2 on 20 m): fifteen minutes of 14,230 kHz kept by
    `tools/listen_probe.py --wav` and given to this file under node held one header, a Scottie 2 picture 18 Hz
    off the dial from a clock 0.005% off ours: all 256 lines, upright, its colours right and its lettering
    read. With joining, the same recording gave two more, each Scottie 2 and joined part way: the last 58
    lines of one, clean, and 120 lines of one under another station; and with lines found again where they
    had moved, those two are one picture of 239 lines, its lettering read. **Through the page, a whole
    picture** (the maintainer, 2026-12-24, 14,230 kHz on a phone), with bands of noise where it faded and
    its lettering in place below each. Which of the four modes have been read off the air is not recorded
    beyond Scottie 2 and Martin 1.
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


### Slow-scan through an evening (2026-12-25 UTC, HL2, the sidekick's WiFi at −68 to −76 dBm)

`tools/listen_sstv_soak/soak.js` ran the page itself, headless, against the station for 140 minutes from
00:00 UTC in four runs, moving between slow-scan's frequencies and twice to a voice in use; it keeps every
reply the page read, so `replay.js` can put the same audio through another build's decoder. Agent-run, from
a workstation on the station's network.

| Where | Time | Pictures | Drawn from no picture |
| --- | --- | --- | --- |
| 7,171 kHz LSB | 95 min | 5 | 0 |
| 3,845 kHz LSB | 25 min | 0 | 0 |
| 14,230 kHz USB (after dark) | 8 min | 0 | 0 |
| A voice in use, 7,194 and 3,716 kHz LSB | 13 min | 0 | 0 |

* **Five pictures, all Martin 2 from one station at S5 to S7 between 00:24 and 00:36 UTC, and none came out
  in pieces.** One had its header (256 lines); four were joined part way, the page having read no header
  through the noise (244, 233, 255 and 225 lines). The other 83 minutes on 7,171 kHz had no picture sent.
* **Nothing was drawn from noise or speech.** The first three runs were on the build before speckle and
  dial-offset refinement and the last 56 minutes on the build with them; the recorded replies of every
  dwell, put through the newer decoder, gave the same five and no other.
* **The audio lost 37 s of 8,421 (0.4%) in 29 gaps,** the longest 7.7 s, and none of them
  fell inside a picture, so what a gap does to one on the air was not shown.
* **A weak picture is still speckled.** With the speckle taken out, the callsign in a corner and large flat
  shapes read; lettering a few lines tall at S6 does not.

**The morning after** (12:28 to 14:18 UTC, the same tools and build): 60 minutes on 7,171 kHz, 10 on
3,845 and 39 on 14,230 as 20 m opened. Twelve Martin 2 pictures on 40 m at S6 to S7, none in pieces, two of
them begun 57 lines in; one false picture, the 14 lines from a keyed tone; and on 20 m three weak ones, a
Scottie 2 in two pieces (14 lines and 138) and another caught for 11 lines. That is what the laying-over
above was written for, and the kept replies of both soaks are what it was judged on (`replay.js`):

| The same audio | As it was | With lines laid over each other |
| --- | --- | --- |
| Noise, voice and bands with no picture, 144 minutes | no picture | no picture |
| The keyed tone | 14 lines of snow | nothing |
| The 20 m Scottie 2 in two pieces | 14 and 138 lines | one picture, 246 lines |
| The other two on 20 m | 11 and 58 lines | 203 and 166 |
| The two begun 57 lines in | 199 and 199 | 256 and 256 |
| The shortest three on 40 m | 75, 136 and 169 | 250, 256 and 230 |
| A picture not found at all | nothing | 255 lines |

A picture joined in its first lines runs to the full 256, the last few after its end: this sender's are
black there. No picture in either soak got shorter.

## The simulator

`host_mock/sim_listen.cpp` gives `sim_station` both routes, with a made-up band (two voices and a keyed
carrier on 20 m, a steady carrier, a voice and CW on 40 m, and on 15 m a slow-scan picture's header and
first lines every ten seconds) run through the real `listen_dsp`, the real
message codec and the sidekick's own rings. `tools/serve_webapp_local.py --sim` therefore runs Listen with no
radio, as an HL2 or, at 48 kHz alone, as a QMX. `webapp/tests/test_sim_listen.js` starts and stops it through
both routes, and `webapp/tests/browser/test_listen.js` holds the page to it. As a QMX the simulator has a QMX
60-15m's band ranges and its `RX outside band`, OFF to begin with: it refuses a centre by the main board's own
rule (`radio_config_hears()`) and takes a write of the setting (`POST /api/radio/setting`).

## What it costs a station that never listens

Two builds of one tree, with and without this (ESP-IDF v5.5.6, 2026-12-23):

* **Image:** 988,880 bytes against 977,088, 11,792 more (1.2%).
* **PSRAM held from boot: none.** `.ext_ram.bss` is 17,955,744 bytes either way. Listen and FT8 never run
  together, so neither holds memory for the other (maintainer, 2026-12-23): everything a stream works in
  (`ListenWork`, about 125 KB: the FFT's block and tables, the audio's two channels, a read's frames) is taken from
  the PSRAM heap when the stream begins and freed when it ends, and so is the QMX's ring, 96 KB more. A stream
  that cannot have it logs so and asks again each second. On a QMX ten streams in a row each took 211,520
  bytes and left 15,589,856 free when they ended, the same figure every time (bench, 2026-12-23). FT8's own buffers stay where they are while Listen
  runs: they are static, and Listen needs a seventieth of the PSRAM they leave free.
* **Internal RAM held from boot:** 104 bytes more of static DRAM (76,964 against 76,860; the budget is
  85,000).
* **Nothing runs:** the task is created at the first Listen, with a 6,144-byte stack from the internal heap,
  and is kept, waiting, between streams. On a QMX FT8's ingest tests one flag at each read, and no more; the decode
  recall check (`tools/decode_recall`) passes unchanged.
