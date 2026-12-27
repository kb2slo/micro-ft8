# Listen: a receiver for voice and CW

Listen turns the station into a receiver for the ear: it shows a waterfall of part of a band and plays the audio of one signal in it, from a Hermes-Lite 2 or a QMX. It never transmits. The main board makes the stream, the sidekick serves it, and a page of the web app draws and plays it (**The page**). This document covers all three, then the measurements, the simulator, and what Listen costs a station that never listens.

Listen is **experimental**. In the web app, the Tools tab lists it under an **Experimental** heading, with a line saying that it may change or go and that it stops FT8, and the getting-started sheets do not mention it.

Three ideas organise this area:

1. **Listen takes the radio.** While it runs the station decodes nothing and refuses anything that would transmit, and a listener that vanishes gives the radio back after a short hold.
2. **The work is on the main board.** The radio's stream is far too big for the link to the sidekick, so the main board reduces it to waterfall rows and one signal's audio, and only those leave it.
3. **What suits one listener is done in the page.** Finding signals, cleaning the sound, and reading Morse and slow-scan pictures happen in the browser, where they cost the station nothing.

**Terms.** The terms every doc shares are defined in full in [system.md](system.md), **Terms**.

- The **main board** (an ESP32-P4) drives the radio and normally works **FT8** and **FT4**, the station's digital modes.
- The **sidekick** (an ESP32-S3) serves the web app and relays between the browser and the main board over **Port A**, a framed serial link ([sidekick.md](sidekick.md), **Port A: the link to the main board**).
- The **HL2** (Hermes-Lite 2) is a software-defined radio on Ethernet, used here with the **N2ADR** filter board ([hl2.md](hl2.md)). The **QMX** is a small transceiver on USB ([radio.md](radio.md)).
- An **I/Q stream** is a receiver's output as complex samples: a stream at a given rate holds that many hertz of spectrum about its **centre**.
- A **waterfall** is a picture of spectrum against time. A **row** is one line of it, and the **view** is the span of frequencies a row covers.
- The **dial** is the frequency a radio is tuned to, and a **carrier** is the frequency a signal's audio is measured from.
- A **sideband** is the band of frequencies on one side of a carrier. Amateur voice (**phone**) is one sideband with no carrier, the upper (USB) or the lower (LSB). **AM**, which broadcasters use, is a carrier with both.
- The **side** is what of a carrier Listen makes audio from: the upper sideband, the lower, or AM.
- **CW** is Morse code keyed on a carrier, and **slow-scan** (SSTV) sends a still picture as audio tones.
- **Medium wave** is the AM broadcast band below 2 MHz, and **shortwave** the broadcast bands above it.
- A **CQ** is a general call and a **QSO** is a contact ([autoseq.md](autoseq.md)). **Tune** and a **sweep** are transmissions for adjusting and measuring an antenna ([radio.md](radio.md)).
- The **hold** is how long the main board keeps listening after the last request.
- The AM detector is **locked** when it follows a station's carrier, and it **leans** when it plays one sideband alone to avoid the next station.

The flow, end to end: every few seconds the page tells the sidekick the whole of what it wants to hear, and the sidekick passes the request to the main board over Port A. The main board checks that it can give the radio up, then puts the receiver on one wide I/Q stream at the centre asked for. A task there turns the stream into waterfall rows and one signal's audio, which go back over Port A into two rings on the sidekick. The page polls the rings, draws and plays what it reads, finds the signals in view, and reads Morse and slow-scan pictures from the sound. When the page says to stop, or stops asking, the main board gives the radio back to FT8.

```mermaid
flowchart LR
    subgraph browser["Browser"]
        page["The Listen page<br/>waterfall, sound, decoders"]
    end
    subgraph sk["Sidekick"]
        post["POST /api/listen"]
        rings[("Two rings<br/>audio and status; rows")]
    end
    subgraph main["Main board"]
        gate["Start, refuse, hold"]
        task["Listen task<br/>rows and one signal's audio"]
    end
    radio["Radio<br/>HL2 or QMX"]
    page -- "what is wanted, every few seconds" --> post
    post -- "LISTEN action over Port A" --> gate
    gate -- "one wide receiver at the centre" --> radio
    radio -- "I/Q stream" --> task
    task -- "LISTEN messages over Port A" --> rings
    rings -- "GET /api/listen/data" --> page
```

## Listen takes the radio

While Listen runs, the radio's receiver is one wide stream, so the station cannot do its normal work. One function, `porta_p4_listen_tick()`, gives the radio back when the listener goes away.

- **While Listen is on,** FT8 and FT4 are not decoded. The station refuses a CQ, a reply, Tune, a sweep, and a change of band or channels, each with "Listen is on".
- **Listen does not start** during a transmission, with Tune on, with a CQ or a QSO queued, or during a sweep or an update.
- **The radio comes back when the requests stop.** Whoever asks for Listen asks again every few seconds. After twenty seconds without a request, the hold (`PORTA_LISTEN_HOLD_MS`), the main board gives the radio back to FT8, so a listener that vanishes cannot strand the station.

## The work is on the main board

Everything that needs the whole stream happens on the main board, because the stream cannot leave it. A 384 kHz stream is 3 MB/s of samples, and Port A carries about 200 KB/s, to a sidekick with 80 KB of heap.

The main board therefore makes the two small things a listener needs, and only those cross Port A: waterfall rows, and one signal's audio. Together they are about 11 KB/s, or 17 KB/s with AM audio. **The DSP** gives the size of each.

## The stream

One task, `listen_task()`, serves both radios, and each radio's transport supplies it with a source of samples. This section covers the task, then what each radio does to give it a stream and to tune it.

### One task, a source for each radio

The task runs on core 1. It holds what is wanted, runs the DSP on the samples it reads, and sends the rows and the audio.

A radio's transport hands the task a source when its stream begins, and takes the source back when the stream ends. A source is a function that reads I/Q frames as floats, with a flag saying whether Q is negated.

The main board picks the transport by the station's radio. With any other radio it refuses: "Listen needs a Hermes-Lite 2 or a QMX".

### An HL2

While Listen is wanted, the HL2's transport runs a Listen stream in place of FT8's stream. It asks the HL2 for one receiver at the rate wanted, and sets the N2ADR filters for the centre.

**Nothing in the Listen path can key the radio.** The Listen stream builds its packets with one encoder, which cannot set MOX, the bit that puts an HL2 into transmit.

The centre retunes live as the centre asked for moves. A new rate ends the stream and starts another. Samples reach the task through the transport's ring.

#### The receiver's gain

The receiver's gain starts at +20 dB and steps down while the ADC clips. It never steps back up within a stream. The HL2 reports clipping in the status words of its packets, and the transport counts the clipped words over three windows:

| Window | Clipped status words | Step down |
| --- | --- | --- |
| A quarter of a second | more than a quarter | 6 dB, at once |
| One second | more than 1% | 3 dB |
| Four seconds | more than 0.1% | 3 dB |

The four-second rule is for an ADC that clips now and then for as long as it is listened to. On the bench, medium wave at night sat at +17 dB in that state, under the one-second rule's threshold, with the page's overload message coming and going (2026-12-23).

The page is told of overload for a quarter of a second in which more than 1% of the words clipped, not for a stray word.

The gain is remembered for each setting of the filters. What the gain settled at under a filter byte is kept for a quarter of an hour after its last use. Going back to a band, medium wave above all, therefore starts at the gain it left and not with seconds of a clipping ADC. A retune that changes the filters within a stream takes the new band's gain: the kept one, or the starting gain.

### A QMX

A QMX's I/Q is the 48 kHz stream that FT8 already reads over USB. Listen on a QMX therefore has that one rate and a view about 44 kHz wide, and the main board refuses any other rate.

**Tuning.** The QMX's oscillator sits 12 kHz below its dial (`kQmxIqLoBelowDialHz`), and the stream's centre is the oscillator. The main board sets the centre by tuning the dial that far above it, by CAT (the radio's serial command set), each time the centre moves. A tune the radio does not take ends in "the radio did not tune". Stopping Listen puts the dial back on the band's FT8 frequency.

**The samples.** While Listen is on, FT8's ingest goes on reading the stream and decodes nothing. It hands the frames to the task through a ring a third of a second long, which belongs to the task. The ring is needed because the USB driver holds only 14 ms of samples and a waterfall row takes longer than that to make. With the task reading the radio directly, one sample in twenty was lost: 71 rows arrived in 15 s where 75 were due. With the ring, all 75 arrived, with 6,000 audio samples a second (bench, 2026-12-23).

The QMX's leakage shows as a line at the centre of the waterfall.

#### A tune is checked twice

A QMX does not tune everywhere, and says nothing when it will not ([radio.md](radio.md), **What a QMX tunes to**). Each tune is therefore checked twice, so that a waterfall is not labelled with a frequency the radio is not on for longer than the second check takes.

1. **Before anything is sent.** A centre whose dial the radio's menus say it would not take is refused: "not a frequency this radio hears".
2. **After the tune.** A tune is only commands sent, and reads nothing back. So with each tune the main board asks the radio where it is (`IF;`), and 1.5 s later compares the dial the radio reports with the one asked for.

A radio that reports any other dial ends Listen, with the log line "Listen off: the radio did not tune". That centre is then answered "the radio did not tune", without being sent again, until another centre or a Stop is asked. A radio that has not answered is not judged.

After a failed tune the main board reads the radio's settings again. What it had read of where the radio tunes has just been shown not to hold, because a setting was changed on the radio's menu since.

**In the code**

| What | Where |
| --- | --- |
| The task | `listen_task()`, `poe_p4/main/listen_task.cpp` |
| Setting what is wanted | `listen_task_want()`, `listen_task.cpp` |
| A radio's source of samples | `ListenSource`, `poe_p4/main/listen_task.h` |
| A transport saying its stream has begun | `listen_task_stream_began()`, `listen_task.cpp` |
| Picking the transport, and refusing any other radio | `porta_host_listen()`, `poe_p4/main/porta_host.cpp` |
| The HL2's Listen stream, in place of `stream()` | `listen_stream()`, `poe_p4/main/hl2_transport.cpp` |
| The HL2 packets that cannot set MOX | `hl2_encode_control_packet()`, `components/hl2_proto/hl2_proto.cpp` |
| The gain kept for a filter byte | `hl2_listen_gain_start()`, `hl2_proto.cpp` |
| The QMX's samples, handed to the task's ring | `listen_task_feed()`, `listen_task.cpp`, called from `poe_p4/main/qmx_transport.cpp` |
| The QMX's oscillator below its dial | `kQmxIqLoBelowDialHz`, `components/radio_control/include/qmx_iq_channel.h` |
| Putting the QMX's dial back | `sync_vfo()`, `porta_host.cpp` |
| Whether the radio's menus allow a dial | `radio_config_hears()`, `components/radio_control/include/radio_control.h` |
| A tune as commands only | `qmx_sync_frequency_mode()`, `components/radio_control/radio_control_qmx.cpp` |
| Comparing the dial after a tune | `porta_p4_listen_tick()`, `porta_host.cpp` |
| Reading the radio's settings again | `radio_control_reread_config()`, `components/radio_control/radio_control.cpp` |

## The DSP (`components/listen_dsp`)

The component `listen_dsp` turns an I/Q stream into the two things that cross Port A: waterfall rows, and the audio of one carrier. It is pure C and is tested on the host.

### Rows

The spectrum is an 8,192-point FFT with a Hann window, five times a second. Each one is reduced to a row of 1,024 bytes:

- The row covers the view asked for, not the whole stream.
- Each byte is the strongest FFT bin it covers.
- A byte counts half-decibel steps above −135 dBFS (decibels relative to the ADC's full scale), and is 0 where the stream holds nothing.

Because a row is made from the bins across the view, a view narrower than the stream is a real zoom. It goes down to one FFT bin, which is 47 Hz at 384 kHz and 6 Hz at 48 kHz.

### Audio, a sideband

A sideband is one channel of `iq_frontend`, the component that makes FT8's receive channels. It takes 150 to 2,850 Hz of one sideband of the carrier asked for, at a sample rate of 6 kHz. The lower sideband is the same channel on the mirrored stream.

A gain that follows the audio's peak fills the byte: it goes down at once and comes up over 1.5 s. The samples are then encoded as G.711 µ-law, 6,000 bytes a second.

**CW has no separate path.** It is heard as the upper sideband of a carrier asked for 600 Hz below the signal.

**Moving the carrier.** When the carrier moves under running audio, the channel is designed again in place. If it moves no more than 3 kHz, the turn of a dial on one signal, the level is kept: the listener hears a few milliseconds of empty filter and no jump in gain.

**Finding the level.** At a start, and when the carrier moves further than that to another signal, the audio is silent for a fifth of a second while the level is found. The first tenth of a second is passed over, and the peak of the second tenth is the level the gain begins with.

The first samples are passed over because they are whatever the radio gives while it comes to the band. A level taken from them read 40 dB over a shortwave station on an HL2. The gain then came back up only as the envelope fell, and the audio rose from silence over nine seconds (2026-12-23). A level carried from a strong signal to a weak one did the same.

The task asks for the same settling whenever the stream's centre moves. A frequency typed, or a place tapped, moves the centre together with the carrier and leaves the offset between them unchanged, so the carrier's place in the stream says nothing of whether it is the same signal. Without the settling, a move from 5,935 to 6,180 kHz left the audio 20 dB down for three and a half seconds (an HL2, 2026-12-24).

### Audio, AM

AM is a separate, wider channel at a sample rate of 12 kHz, because a broadcast is wider than speech on a sideband. A strong local station heard through the sideband channel was "narrow and thin" beside a car radio (maintainer, 2026-12-23).

Shortwave broadcasters sit 5 kHz apart, so the next station's carrier is never far away. Much of the design below follows from that. The stream goes through five stages:

1. It is mixed down from the carrier and halved to that rate. Both sidebands are kept clear of aliases out to 5 kHz.
2. A loop turns the channel so that the station's carrier stands still.
3. Two detectors run side by side, and their outputs are mixed by whether the loop is locked.
4. A 60 Hz high-pass takes out the carrier. The carrier sits at 0 Hz of the audio and is stronger than anything it carries, so left in it would fill the byte with nothing a speaker plays.
5. The gain and the µ-law encoding are the sideband's, giving 12,000 bytes a second.

#### Locked: a synchronous detector

When the loop is locked, the audio is the real part of the turned channel, low-passed at 4,500 Hz. That is both sidebands against the station's carrier, which has three advantages:

- Two sidebands are 3 dB more of the station over the noise than one.
- A station off the dial's frequency is heard at its true pitch.
- A carrier that fades under its sidebands does not distort the audio, as it does through an envelope detector.

The low-pass stops there, and not higher, because the next station's carrier would otherwise be a whistle.

The status says when the loop is locked (`PORTA_LISTEN_FLAG_LOCKED`), and the page's line under the waterfall reads **carrier locked**.

#### Unlocked: the upper sideband

When the loop is not locked, the audio is the upper sideband against the dial's carrier, from 100 Hz up to the locked detector's edge. The filter has 219 taps and is designed for 60 dB of rejection, well under the noise of the µ-law byte.

This detector needs no carrier at all. A station too weak to lock to, or a sideband voice listened to in AM, is therefore still heard.

The two detectors' filters are the same length, and the sideband is put back at the phase it came in at. Their outputs are therefore the same age, and the mix between them, 50 ms long, does not click.

#### The loop

The loop is second-order and 25 Hz wide. That is under the audio's low edge, so the loop follows the carrier and not the programme. It looks for the carrier up to 300 Hz each side of the dial, and in the host test it pulled in a carrier 150 Hz off.

The loop's error is read from the channel low-passed to about 150 Hz, and is taken against the channel's level. There are two reasons:

- The beat of anything else against the loop, such as a sideband with no carrier or the next station's carrier, has a small steady part. An integrator follows a steady part all the way to the edge of its range: with the error unfiltered, a lone tone 1 kHz up dragged the loop 300 Hz.
- A carrier in a fade then moves the loop little, so the loop coasts through the fade.

The loop is locked once the carrier's average is 0.6 of the channel's level, and stays locked until it is under 0.35. Unlocked, its frequency leaks back to the dial's over a second.

The channel's level is measured over the audio's width, as the size of the low-passed real part, and not over the whole 12 kHz. The next station's carrier is inside the 12 kHz. Counted in the level, a neighbour 6 dB stronger kept the loop from ever being called locked, and a weaker one dropped the lock in every fade: on 6185 kHz beside 6180, the loop was unlocked in 7 of 61 seconds (an HL2, 2026-12-24).

#### The level when locked

When the loop is locked, the level the gain works from is the carrier's. The gain's envelope is not let under 0.35 of the carrier, half the carrier being what the detector makes of a fully modulated station.

A pause in the programme therefore does not bring the noise up, and the gain follows the carrier through a fade, as an AM receiver's does. A peak over that level still takes the gain down at once.

#### The lean

When the loop is locked and one sideband has the next station's in it, the audio is the other sideband alone. The next station puts its sideband across this station's. It is strongest at the top of this audio, where the low end of its programme lands and where this station's programme is weakest.

The detector therefore keeps each sideband's power above 3 kHz, averaged over half a second. The lower sideband is the real part less the upper.

- **It leans** once one sideband holds four times the other's power, and more than a carrier 30 dB down would put there. The audio is then the other sideband alone.
- **It plays both again** when the ratio is under two and has not been over four for five seconds, since a programme has pauses.

Each sideband alone is as loud as the two together, and the change is a slide 0.2 s long. The status says which sideband is heard (`PORTA_LISTEN_FLAG_UPPER`, `PORTA_LISTEN_FLAG_LOWER`), and the page's line reads **carrier locked, upper sideband**.

The threshold is 6 dB, and not less, for two reasons. Fading alone held the two sidebands of a lone station 3 to 6 dB apart over two seconds on the air (7355, 7435 and 11780 kHz, 2026-12-23). And a needless lean costs the 3 dB that two sidebands have over one.

### What is shared with FT8

`iq_frontend` is FT8's and is not changed for Listen: its half-band filters keep only its 2.7 kHz clear of aliases. The wide channel designs its filters with the same Kaiser functions.

The loop and the detectors are written from the textbook forms. wdsp's SAM detector, which is GPL, was not read.

### Tried and not built

One alternative to the detector was measured on the fading model of **Measured** and turned down (2026-12-24). Each sideband was detected alone and the two were put together band by band, either choosing the stronger or bringing the two into phase and adding them. Against both sidebands on the loop's carrier, it was within 1 to 2 dB of spectral distance in the worst channel and no better in noise. The detector is therefore the one in **Locked: a synchronous detector**.

### Measured

Both sets of figures compare the AM channel without and with two of the measures of **Audio, AM**, which were built together: the channel's level taken over the audio's width (**The loop**), and the lean.

**On the air** (an HL2 at night, 2026-12-24, read by an agent from the station's status). The two stations measured were on 6180 kHz and 6190 kHz, each 5 kHz from a station 19 dB stronger on 6185.

| Station | Locked, without | Locked, with |
| --- | --- | --- |
| 6180 kHz | 1 of 36 seconds | 39 of 40 seconds |
| 6190 kHz | 0 of 41 seconds | 39 of 40 seconds |

With the two measures, each station was heard on its far sideband alone for 26 to 29 of the 40 seconds. Three kinds of station were locked every second and never leaned: 6185 itself; three stations of like strength 5 kHz apart (7360, 7365, 7370); and six stations with no neighbour.

**On a model** (`tools/listen_fading/fading.py`, 2026-12-24). Speech is the station and music is the next one, 5 kHz up. Each goes through a separate two-path fading channel, with noise 40 dB under the carrier in 9 kHz. The last two columns are how far under the speech the sound in the speech's pauses is.

| Case | Locked, without | Locked, with | Pauses, without | Pauses, with |
| --- | --- | --- | --- | --- |
| The next station 12 dB stronger | 0 to 29% of the time | all of it | 3 to 7 dB under | 18 to 20 dB under |
| The two equal, and fading | 70 to 81% | all of it | 6 dB under | 16 to 17 dB under |

A station alone measured the same without and with, in every channel, and never leaned. With the noise 25 dB under the carrier, the noise is most of what the pauses hold, and the two measures gain 0 to 3 dB.

**In the code**

| What | Where |
| --- | --- |
| The host test | `host_mock/test_listen_dsp.cpp` |
| A waterfall row from the view | `listen_spectrum_row()`, `components/listen_dsp/listen_dsp.c` |
| Moving the carrier under running audio | `listen_audio_retune()`, `listen_dsp.c` |
| Finding the level again | `listen_audio_settle()`, `listen_dsp.c` |
| The wide channel for AM | `listen_wide_t`, `components/listen_dsp/include/listen_dsp.h` |
| The synchronous detector, in the function that turns each sample of the wide channel into audio | `wide_detect()`, `listen_dsp.c` |
| Which sideband the audio leans to | `listen_audio_lean()`, `listen_dsp.c` |
| The Kaiser filter design shared with FT8 | `components/iq_frontend/include/iq_kaiser.h` |

## The wire (Port A v36, `components/porta_proto`)

Listen adds one action and one message to Port A. The action, `PORTA_ACT_LISTEN`, goes from the sidekick to the main board, and the message, `PORTA_MSG_LISTEN`, comes back.

### The action

`PORTA_ACT_LISTEN` says off, or the whole of what is wanted, every time. The same message is therefore a start, a retune, a new view and the keep-alive. What is wanted is:

| Field | Meaning |
| --- | --- |
| Rate | the stream's rate |
| Centre | where the receiver sits |
| The view's edges | the low and high ends of the waterfall |
| Carrier | the carrier of the audio, or 0 for no audio |
| Side | the upper sideband, the lower, or AM |

### The message

The first byte of a `PORTA_MSG_LISTEN` is its kind:

| Kind | Carries |
| --- | --- |
| Status | a generation, what is being heard, the row's bins, the audio's level, the receiver's gain, the overload and audio flags, and the packets lost |
| A part of a row | the generation, the row's number, the part's offset in the row, and up to 249 bytes |
| Audio | the count of samples sent before these, then up to 250 µ-law bytes |

A status is sent once a second and on a change. A row takes five messages. Because an audio message carries the count of samples before it, a lost message is a gap of known length.

The **generation** is a number that changes when the view does, so a row is drawn in the view its status gave.

**The audio's rate is its side's** (**The DSP**), and the side is in the status. When the side changes, the main board first sends what it holds of the last side's audio, and then the status. One audio message is therefore of one rate, and a reader knows which.

Both are declared in the Listen section of `components/porta_proto/include/porta_proto.h`.

## The sidekick (`sidekick/main/host_link.c`, `listen_ring.c`)

The sidekick does not interpret Listen's messages. It stores each payload as it arrives in one of two byte rings (`listen_ring.c`), and serves them to any reader that asks. The messages bypass the event ring that carries the station's other events.

### The two rings

| Ring | Holds | Size | In time |
| --- | --- | --- | --- |
| Audio | audio and status messages | 16 KB | 2.6 s of audio, or 1.3 s of AM at twice the bytes |
| Rows | the waterfall's rows | 8 KB | 1.4 s, seven rows |

Each size is a power of two. The two rings are allocated as one block when the first message arrives, and freed after 5 s without one. The audio's ring is this short because the sidekick's heap has no room for a longer one.

A reader holds a position in each ring, and a position only grows, as a reader of `/api/events` holds a sequence number.

### Why two rings

Two rings keep a late reader from losing speech. Over WiFi a poll now and then takes a second or more, and the rows are nearly half the stream's bytes. With the rows and the audio in one 16 KB ring, a reader 1.5 s late lost both (**What each change bought**).

With the rings apart, a late reader loses a strip of waterfall and no speech. Because the audio goes into a reply first, the reader catches up on it in a poll or two. A reader later than the audio's ring holds loses the oldest audio, and is told.

### The two routes

**`GET /api/listen/data?since=<position>&rows=<position>`** reads the stream, and one such request is a **read**, or a poll. It is open, as the event feed is. It is served by the sender pool, the sidekick's three tasks that send a reply at its client's pace ([sidekick.md](sidekick.md), **Tasks and cores**). A reply is binary:

1. The position to ask each ring from next: two u32, little-endian, the audio's and then the rows'.
2. A flags byte: 1 when the reader fell out of the audio's ring, 2 when it fell out of the rows'.
3. Records, each a length byte and a payload as the main board sent it. The audio's records come first, and the rows' fill the room they leave.

A reply is at most 4 KB, and a reader that got a full one asks again at once.

**`POST /api/listen`** says what is wanted, and needs the pairing token. Its body is `off`, or `on <rate_hz> <center_hz> <view_lo_hz> <view_hi_hz> <carrier_hz> <usb|lsb|am>`. The reply is the main board's: `{"ok":true}`, or its refusal.

`tools/listen_probe.py` speaks the same two routes from a workstation.

### A reply's deadline

A Listen reply is cut 2 s after its first byte, not the 20 s every other reply is allowed ([sidekick.md](sidekick.md), **Tasks and cores**). A listener gives a read up within a second or two, and each read left open holds a sender and 6.6 KB until its deadline. Three left open are the whole sender pool. The stall that showed this is measured in **A WiFi stall**.

### Measured

The sidekick's free heap at rest and while Listen runs, and its low mark through a WiFi stall at each deadline, are with the soak's figures, in **The sidekick's heap** and **A WiFi stall**.

**In the code**

| What | Where |
| --- | --- |
| The rings | `sidekick/main/listen_ring.c`, tested on the host |
| Building a reply from the two rings | `listen_reply()`, `listen_ring.c` |
| The two routes | `sidekick/main/host_link.c` |
| The reply's deadline | `LISTEN_REPLY_DEADLINE_MS`, `host_link.c` |
| Cutting a reply at a deadline | `http_worker_reply_within()`, `sidekick/main/http_worker.c` |

## The page (`webapp/app/listen.html`, `listen_core.js`)

The page is where a listener picks a part of the spectrum, sees it as a waterfall, chooses a signal and hears it. It asks the station for a stream, a view of it and one signal's audio, then draws and plays what comes back.

The code is in two files. `webapp/app/listen_core.js` holds the logic, and `webapp/tests/test_listen_core.js` runs it under node, reading the firmware's constants from its headers. `webapp/app/listen.html` holds the markup, the polling, the drawing and the sound.

The page is reached from the Tools tab. Its row there turns amber while Listen has the radio, and the slot bar of Operate, the tab the station is worked from, then reads **No audio · Listen has the radio**.

The subsections follow a listener through the page: choosing where to listen, finding a signal, tuning it, reading the waterfall, and what the page does to the sound. After those come the player, the signal meter, the two decoders, and starting and leaving.

### Four groups

Four chips head the page, one for each group of bands: **Ham**, **Broadcast**, **Utility** and **Parks**. A group's bands show as a second row of chips, and a band's stretches as a third. A **stretch** is what one chip of that third row opens: part of a ham band, a slice of a broadcast band, or a single frequency.

A group remembers the band it was last on. Broadcast and Utility, when not yet visited, open by the hour on the browser's clock, because the low bands carry after dark and the high ones by day. From 18:00 to 06:00 the page aims for 6 MHz, and by day for 12 MHz. Broadcast opens on the band nearest that frequency, and Utility on **Time signals**, at the time signal nearest it. The rule is rough, and right more often than a fixed choice.

Whatever the rule picks, a group opens on a band the radio reaches (**A QMX is offered only what it tunes to**).

**In the code**

| What | Where |
| --- | --- |
| The four groups | `groups()`, `webapp/app/listen_core.js` |
| Where a group opens by the hour: its band, and the place within it | `groupOpens()`, `sectionOpens()`, `listen_core.js` |
| The band a group opens on, always one the radio reaches | `groupBand()`, `webapp/app/listen.html` |

### Where to listen

A ham band's stretches are **Phone**, the voice part, and **CW & data** below it. The boundary between them is the US band plan's (`PHONE_FROM`). It is a guide to where to look and to what a tap means, never a limit.

Opening a stretch chooses the stream. Only the middle 92% of a stream is flat, because its edges fall into the decimating filter. The page picks the slowest rate whose flat part holds the stretch, since a slower stream gives a finer waterfall: 384 kHz for 20 m phone, and 192 kHz for 40 m phone. A stretch wider than any stream, such as 10 m phone or 80 m phone, opens on its low end.

Dragging the waterfall moves the **view**, the span of frequencies drawn. The receiver retunes only when the view leaves the stream's flat part. (`planSection()`, `listen_core.js`; `PHONE_FROM` is there too.)

### Channelled bands

A channelled band is one whose stations sit on evenly spaced channels, so the page can tune and find them by channel. The table `CHANNELLED` lists them:

- **US AM broadcast**, under Broadcast: medium wave from 530 to 1,700 kHz, in 10 kHz channels as in the Americas.
- The shortwave broadcast bands from 90 m to 11 m, under Broadcast, in 5 kHz channels. 41 m starts at 7,300 kHz, where the 40 m ham band ends here.
- **CB 11 m**, under Utility: forty channels 10 kHz apart from 26,965 kHz.

#### A shortwave band's edges

A shortwave band is as wide as its stations are, not as its allocation, because broadcasters sit on the shoulders of the allocations. Outside a channelled band a tap is taken for a voice on a sideband, so those stations have to be inside one. The edges are where EiBi's published schedule of shortwave broadcasts for winter 2026 (`sked-b26.csv`) still lists five or more broadcast frequencies in 50 kHz beside the band:

| Band | Edge, kHz |
| --- | --- |
| 60 m | up to 5,150 |
| 49 m | 5,800 to 6,300 |
| 41 m | up to 7,600 |
| 31 m | 9,250 to 10,000 |
| 25 m | 11,500 to 12,200 |
| 16 m | from 17,400 |

The strongest shortwave station heard at this station on 2026-12-23 was on 5,850 kHz, and 9,395 and 9,955 kHz were among the rest.

#### Stretches

A band wider than the widest stream is cut into as few equal stretches as each fit one stream, and each stretch shares a channel with the next. Every channel is therefore in a stretch that a tap opens. The US AM band is four stretches of 300 kHz. 19, 25 and 31 m are three each, and 60, 49, 16, 13 and 11 m and CB are two each.

#### Tuned as AM, on the channel

Stations on these bands are AM, and are tuned as AM (**The DSP**, **Audio, AM**). The audio locks to the carrier where there is one to lock to. Otherwise it is the upper sideband from the carrier frequency asked for, which is exact because that frequency is the channel's.

A tap on such a band therefore lands on the nearest channel, and the step buttons move one channel. Stations are also found by channel and not by shape (**What is there**). In the list, a CB channel is named by its number.

**In the code**

| What | Where |
| --- | --- |
| The channelled bands and their edges | `CHANNELLED`, `webapp/app/listen_core.js` |
| Cutting a wide band into stretches | `channelStretches()`, `listen_core.js` |
| The mode a frequency is tuned in | `modeAt()`, `listen_core.js` |
| A CB channel's number | `channelName()`, `listen_core.js` |

### Places

The rest of Utility is places: single frequencies worth a visit, listed by kind in `PLACES` (`listen_core.js`).

| Kind | What it holds |
| --- | --- |
| **Time signals** | WWV and CHU |
| **Aviation** | The New York and Shannon weather broadcasts, and the Atlantic and Caribbean air routes |
| **Military** | The US Air Force's HF network, and the Buzzer |
| **Marine** | Marine frequencies, the Coast Guard weather broadcasts among them |
| **Beacons & nets** | The NCDXF beacons, W1AW's code practice, the maritime and hurricane nets, and the frequencies where slow-scan pictures are sent on 80, 40, 20, 15 and 10 m, each on its band's sideband |

A place's chip opens a view 24 kHz wide about the place, on a 48 kHz stream, which gives the finest waterfall, and tunes the place at once. The time signals are tuned as AM. Outside the ham bands a voice is taken as the upper sideband whatever the frequency, as aircraft, ships and the military use (`modeAt()`).

The list comes from published frequency lists and from memory, not from a schedule. What is on a place at a given hour is for the ionosphere to say, and the Coast Guard weather entries in particular were not confirmed as still on the air.

### Parks

Parks shows who is activating now. POTA and SOTA are award programmes for operating from parks and from summits. A station doing so is an **activator**, and a **spot** is a report that one is on a frequency. Parks reads the spots that the two programmes publish, the same two feeds that `callinfo.js` reads for Operate. It keeps the voice and CW spots from the last half hour that are on the HF ham bands, those from 3 to 30 MHz (`parseSpots()`, `listen_core.js`).

Each spot is a place. Its chip, for example "K1ABC 14,285 SSB · US-VA", opens a view about the spot as a place's chip does, and tunes it: CW as CW, and phone as the band's sideband. A spot is what somebody typed, so it is where to start looking.

The page asks both feeds when it opens, and every two minutes while it is in front. It asks from the phone and not through the station, so a phone on the sidekick's own network, which has no internet, gets none, and the group says so.

Spots are the world's, not what this station can hear. With the station's grid set they are therefore sorted nearest first, and each says how far away it is, in the station's distance unit (`dist_unit`). Nearest does not mean heard, on HF least of all, but the sort puts the other side of the world at the far end of the row.

### A QMX is offered only what it tunes to

A QMX does not tune everywhere ([radio.md](radio.md), **What a QMX tunes to**), so the page works out the radio's **reach**: the stream centres the radio can be asked for. `reachOf()` builds it from two fields of the config reply, which is the reply to `GET /api/config`: `radio_band_hz` and `radio_rx_outside`. It takes the ranges of the radio's bands, cuts them to the amateur bands when the radio stays inside those, and moves each down by the oscillator's offset, because a stream's centre is the radio's oscillator and not its dial (**The stream**, **A QMX**).

The reach limits the page in three ways:

- A band, a stretch or a group with nothing in reach has no chip. **A QMX's `RX outside band` is set here** has the one exception. A spot out of reach has no chip either, and when every spot is out of reach Parks says so.
- A view dragged past the reach stops at its edge.
- A frequency typed or kept outside the reach is refused with a message.

The main board refuses the same things and reads the dial back (**A tune is checked twice**), so the page's copy of the rule only saves asking. An HL2 has no reach: it tunes anywhere.

**In the code**

| What | Where |
| --- | --- |
| The reach, from the config reply | `reachOf()`, `webapp/app/listen_core.js` |
| Whether a band, a stretch or a group is offered | `reachOffers()`, `listen_core.js` |
| Stopping a dragged view at the reach's edge | `reachView()`, `listen_core.js` |
| Refusing a frequency typed or kept | `reachHolds()`, `listen_core.js` |

### A QMX's `RX outside band` is set here

`RX outside band` is the QMX's setting for whether its dial may leave the amateur bands. The page can write it, but never as its main business (maintainer, 2026-12-23). The switch is on this page and not in Settings, so that what is experimental stays in one place. It is not a standing button, because it is a setting most operators change once, and it writes to the radio's EEPROM.

A radio kept inside the ham bands shows the group it cannot reach, **Broadcast**, as a dashed chip. A tap on that chip opens a note under the groups. The note says why the group is out of reach, and what letting the radio out also changes: the radio's own knob then tunes outside the bands too, and 60 m is not held to its channels. Beside the note are **Let it tune outside** and **Not now**, so the write is a second, deliberate tap.

The write is `POST /api/radio/setting` with `radio_rx_outside_band` ([radio.md](radio.md), **The radio's settings in Radio & bands**). The page then asks for the config reply until it says what was written, for up to 8 s, and goes to the group that was asked for.

A radio let out has nothing over the waterfall. The way back is a line at the foot of the page, with **Keep it inside**. Neither button works while Listen runs, and the note says so. (`setOutside()`, `webapp/app/listen.html`.)

### What is there

The page finds the signals in view itself, from the waterfall's rows, so a listener can tap a frequency in use. About once a second `findSignals()` looks through the **held rows**, the page's memory of recent rows, and each such pass is a **look**. The page holds the last three seconds of rows, which is long enough to keep a voice between syllables.

#### Runs over the floor

For each bin the page takes its peak over the held rows. The **floor** is a low quantile of those peaks, which a crowded band does not lift. A signal is a run of bins 7 dB over the floor, and runs are joined across dips of 350 Hz. What a run becomes depends on its width and on where it is:

| Where | The run | Listed as | Tuned |
| --- | --- | --- | --- |
| In a phone stretch | As wide as speech | **Voice** | The band's sideband, on the carrier read at the voice's cliff |
| In a phone stretch | Narrow | Not offered: it is a carrier | |
| Below the phone stretch | Narrow | **CW** | On its strongest bin |
| Below the phone stretch | Wide | **Data** | The upper sideband from the kilohertz below |

The band's sideband is the lower below 10 MHz, except on 60 m, and the upper above.

#### A voice's edges and carrier

A run's edges are a strong signal's skirts, the energy it spreads beside itself, as much as the signal. A voice's edges therefore come from its average over the held rows: an edge is where the average falls 14 dB under its top, placed between bins by the slope there.

The carrier is read at the voice's **cliff**. A sideband ends at once on its carrier's side, where its bass is about 150 Hz from the carrier, and only tails off on the other side. The carrier is therefore put where the average falls most from one bin to the next, on the carrier's side of the strongest bin. Nearly every station sits on a whole kilohertz, so a reading within 400 Hz of one is taken as that kilohertz, and any other is kept as read, to 100 Hz (`voiceCarrier()`, `listen_core.js`).

The edge is not used for the carrier, because a strong station's splatter past its carrier, 12 to 20 dB down while it is loud, carries the edge out with it.

#### On a channelled band

On a channelled band stations are found by channel and not by shape (kind `am`). A channel is listed when its carrier, averaged over the held rows, clears the same mark over the floor as a run does and is 8 dB over what is 1.5 and 2.5 kHz to each side. A carrier stands that far over its own sidebands, and a strong neighbour's splatter does not.

**On shortwave a carrier with nothing beside it is a station only once it has moved.** A station's carrier arrives by the sky and fades, so a carrier that holds still is something in the house, and without this rule such carriers led the list. For this rule the page also keeps a longer record: each bin's least and most reading over the last twenty seconds. A carrier is not listed when it has stayed within 4 dB for all of that time and nothing at the same offsets to its sides is 3 dB over the floor.

Three cases are outside the rule:

- A still carrier with sidebands to see is a strong station nearby, and is listed at once.
- Medium wave is not tested at all, because a station there arrives along the ground and is as still.
- A view's first two seconds of rows are left out of the least and most. They are the radio arriving, 20 dB under what follows, and would make every carrier one that moved.

On CB a voice with no carrier is also looked for, as the lower sideband that CB's sideband users keep to.

#### Measured

**A voice's carrier, from the edge and from the cliff** (an HL2, 2026-12-24). The strongest voice on 40 m was on 7,133 kHz, by its cliff in a 48 kHz view and by ear. Over two minutes it was read 81 times:

| Carrier read from | Looks that read 7,134 kHz |
| --- | --- |
| The edge | 25 of 81 |
| The cliff | none |

The band's nine other strong voices read the same either way. Upper sideband, which is the same code mirrored, was not tried on the air. The bass's distance from the carrier and the snap to a whole kilohertz both come from those two minutes of one band.

**Still carriers** (an HL2, 2026-12-24). On the bench six carriers stood 80 kHz apart across 31 m, 20 dB over the floor, and each stayed within 3.5 dB of itself over 22 s. Fifteen stations on 49 m, with no sidebands to see in so wide a view, each moved 15 dB or more. Recordings replayed through `findSignals()` gave:

| Recording | With the rule |
| --- | --- |
| 90 s each of 60, 49, 41 and 31 m at dawn | None of the six carriers was listed at any look. Of some forty stations, all were listed as without the rule, three of them 2 to 5 s later. |
| WWV on 5,000 kHz, the stillest station in them | Listed at nine looks in ten, which the list's memory covers |
| A minute each of 49 m to 16 m after sunrise, the six carriers gone quiet | Of 80 stations, 75 were listed as without the rule, and five 1 to 5 s later |

**On the bench** (2026-12-23, 02:30 UTC):

| Band | Stations listed |
| --- | --- |
| Medium wave, its first 350 kHz | 14 |
| 49 m | 9 |
| 41 m | 5 |
| 31 m | 6 |
| 25 m, closed at that hour | none |

WWV on 5 MHz and CHU on 3,330 kHz were found and played from one tap. CB was closed, and the page listed a few voices 10 dB over the noise that were not there.

### The list is of frequencies in use

The list shows frequencies in use, not what the last look found (`trackSignals()`, `listen_core.js`). A list of the last look would jump under the finger, because a voice stops between overs, the turns of a conversation, and its estimate moves with what is said.

A signal once found is kept, by frequency, for a time after it was last heard, because the other side of a QSO is about to answer there:

| Kind | Kept after it was last heard |
| --- | --- |
| Voice | 90 s |
| AM | 60 s |
| Data | 30 s |
| CW | 20 s |

A quiet entry is dimmed and says how long ago it was heard. An entry's frequency changes only when three looks in a row agree on another. The list holds fourteen entries at most.

The rows on the page are changed in place, because a row built again under a finger loses the tap. The same list marks the waterfall's axis.

### Scan

A button beside the list's heading steps through the list by itself (`scanNext()`, `listen_core.js`). It stays six seconds on each signal that is on the air, in the list's order, round and round, and passes over the ones gone quiet.

Anything tapped ends it: a signal, the dial, the waterfall, a band, or Scan again. Tapping the signal that is playing stays on it.

### A tap

A tap on the list tunes that signal. A tap on the waterfall tunes the signal under it. Where there is none, the page takes the mode the band uses there and reads the tap as the middle of a voice, or in a CW stretch as the signal itself (`tapTune()`, `listen_core.js`). The **LSB**, **USB**, **CW** and **AM** buttons override the mode.

### The dial brings it in

Under the frequency readout, which reads to 10 Hz, is the page's tuning dial: a scale under a fixed pointer, swiped as a slide rule is. The frequencies move with the finger, so a swipe to the right tunes down (`dialDrag()`, `listen_core.js`). A voice moves 5 Hz for each pixel and CW 2 Hz, in 10 Hz steps. A button at each end of the dial steps a kilohertz, or 200 Hz for CW.

A drag on the waterfall that starts on what is heard tunes too, at the waterfall's scale. A drag that starts anywhere else moves the view.

While a drag lasts:

- The request goes out at most eight times a second.
- The player's queue of audio (**The sound**) is not emptied. It is emptied only for a move over 1.5 kHz or a new mode.
- The main board moves the carrier under the running audio and keeps its level (**The DSP**, **Audio, a sideband**).

The ear therefore hears the pitch move about half a second behind the finger, which is the length of the audio queue, and hears no thump.

### A frequency typed

**kHz…** beside the zoom buttons, or a tap on the frequency readout, opens a box for a frequency. It takes kilohertz, such as "14285" or "7047.5", or megahertz when the number is under 100, such as "7.2" (`parseFreq()`, `listen_core.js`).

If the frequency is not in view, the view goes there at its present width. The band's chips follow where a band holds the frequency, and none is lit where no band does (`bandFor()`). The frequency is tuned in the mode that place uses (`modeAt()`).

### Kept frequencies

The star beside the frequency keeps what is tuned, frequency and mode, as a chip in a **Kept** row over the readout. The chips are in order of frequency. A tap on a chip goes back there, and the star again lets it go (`keptToggle()`, `listen_core.js`). A frequency within 100 Hz of a kept one is the same one.

Kept frequencies belong to this browser: they are in `localStorage`, up to 24 of them. The station knows nothing of them, so another phone has its own.

### What is heard is marked on the waterfall

The signal being heard is marked in a colour that neither the waterfall nor the axis uses. The mark has three parts:

- a pointer on the axis at the frequency, which can be found at any zoom;
- a bar across the top of the span the audio is taken from, with an edge down each side, the edges never under 7 pixels apart;
- a tick under the bar at the carrier, or for CW at the signal.

Nothing is drawn over the signal itself. A white line and a faint wash drawn there were hard to find and sat on the signal (maintainer, 2026-12-24).

**In the code**

| What | Where |
| --- | --- |
| Drawing the waterfall and the mark | `draw()`, `webapp/app/listen.html` |
| The mark's colour | `MARK_COLOUR`, `listen.html` |
| The span the audio is taken from | `heardBand()`, `webapp/app/listen_core.js` |

### Names on the waterfall

Names are written over the top edge of the waterfall, saying who or what is at a frequency. They are written in this order, and a name that would overlap one already written is left out:

1. the call of an activator spotted there;
2. a place's name, such as "WWV" or "Maritime net";
3. CB's channel numbers, with 150 kHz or less in view;
4. on the ham bands, where activity gathers by convention: FT8's and FT4's dials, the beacon chain, SSTV, the low-power calling frequencies, WSPR, and 60 m's channels.

**In the code**

| What | Where |
| --- | --- |
| The names in view, in order | `labelsIn()`, `webapp/app/listen_core.js` |
| Where activity gathers on the ham bands | `HAM_SPOTS`, `listen_core.js` |
| FT8's and FT4's dials | `webapp/app/bands.js` |

### Whose it is

Under the readout a line says what the frequency heard is, and who may transmit there in the United States, for example `20 m · Phone · US: General and up`. The table behind it follows 47 CFR 97.301 and 97.305, as the ARRL's chart of the bands draws them.

The line names the lowest of today's three licence classes that has the segment: **Extra only**, **General and up** or **Technician and up**. Two notes cover what that leaves out:

- A Technician has 10 m up to 28.5 MHz, CW on parts of 80, 40 and 15 m, and nothing else on HF. Those CW parts read "General and up, Technician on CW", and no segment says all classes.
- Advanced, a class not issued since 2000, is said second where it has what General has not: "Extra, and Advanced".

Along the waterfall's axis, Extra's segments and a Technician's are each a colour, drawn over the line that marks the phone stretch, with a tick where a segment ends.

All of it is for a listener to read. Listen does not transmit, the station's transmit rules know nothing of the table, and outside the US another country's rules apply.

**In the code**

| What | Where |
| --- | --- |
| The line under the readout | `planAt()`, `webapp/app/listen_core.js` |
| Who may transmit where in the US | `US_PLAN`, `listen_core.js` |
| The segments in view, for the axis | `planIn()`, `listen_core.js` |

### What the page does to the sound

Before anything else in the player, each sample that arrives from the station goes through the page's cleaning: a hum notch and a treble cut for AM, and noise reduction in every mode. The code is `webapp/app/listen_clean.js`, run under node by `webapp/tests/test_listen_clean.js`.

The cleaning is in the page for three reasons: it is a listener's taste, it costs the station nothing, and it changes with a reload. The station's audio is the same for every page.

#### AM's treble comes back down

A US AM station lifts its treble by NRSC-1's modified 75 µs curve, which rises from 2,122 Hz and levels off from 8,700 Hz, and a receiver is meant to undo it. Played flat, a station is thin and its hiss sits where the ear is keenest.

The page undoes it with one pole and one zero at the 12 kHz audio rate, fitted to the curve within half a dB up to 4.5 kHz, where it is 6.5 dB down (`newDeemphasis()`). Every AM signal gets it. A shortwave broadcaster has no such standard, so there it is a treble cut that costs a little brightness and takes as much hiss.

#### A transmitter's hum is taken out, in AM

Some broadcast transmitters hum at twice the mains frequency and its multiples. Locked to the carrier, the audio is at its true pitch, so the hum's lines sit on multiples of 50 or 60 Hz exactly. The page finds and notches them before the rest of the cleaning (`newHum()`):

1. Every two seconds it measures each multiple up to 360 Hz against the audio 8 Hz to each side of it.
2. A line that stands 12 dB over its sides for seconds on end gets a notch 5 Hz wide, provided the mains line or twice it stands out too.
3. The notch stays until the line is under 6 dB.

A steady tone alone on a multiple is programme and is left. With no hum the samples pass untouched. There is no control, because the notch takes nothing an ear misses.

**Measured** (recordings of 2026-12-24):

| Station | Result |
| --- | --- |
| 4,840 kHz, a tropical-band station | The hum stood 45 dB over the audio beside it. 120 Hz came down 49 dB. |
| 5,935 kHz | 120 Hz came down 41 dB |
| 5,920 kHz | 120 Hz came down 30 dB |
| 5,850 kHz, hum that comes and goes | Not found |

The audio 9 Hz from the line stayed within half a dB. WWV's 100 Hz time code is taken for 50 Hz hum and notched.

#### Noise reduction, the listener's choice

The **Noise reduction** button beside the volume turns it on and off. The choice is kept in this browser's `localStorage`. It is on until turned off, because the maintainer preferred it on for twelve of thirteen stations heard both ways (2026-12-24).

The audio is taken in overlapping pieces of 21 ms, four to a sample, and each piece is turned into its spectrum. Each bin is turned down by how little of it is signal, and never by more than 12 dB. This is a Wiener gain. Its signal-to-noise estimate is carried from piece to piece by the decision-directed rule, which keeps what is left from chirping.

A bin's noise is the least that its power, smoothed over 50 ms, has been in the last 1.6 s. Speech and music leave every bin for a moment in that time, and hiss does not. A steady whistle is learnt as noise with it. The estimate errs low where a station's noise comes up as it fades, and the page then turns the hiss down less, not the programme more.

What comes out is one piece later than what went in. A retune starts the noise reduction over.

**Measured** (2026-12-23), on clean speech and on music with hiss mixed in. With the hiss 12 dB down, what is not the programme came out 5 dB lower under the programme, and 12 dB lower in its pauses. With the hiss 30 dB down, where nothing needed doing, the noise reduction costs 2 dB of that 30. On this station's recordings of medium wave at night, the quietest passages came down 6 to 13 dB and the loudest 1 to 3 dB, most of that from the de-emphasis.

### Save last 30 s

This button, beside the volume, downloads what was just heard as a sound file. The page keeps the last 30 s of the audio as it arrives, so the button works after the thing worth keeping was heard (`newTape()`, `listen_core.js`).

Tuning to another signal empties the tape, by the same test that empties the audio queue (**The dial brings it in**). A file is therefore one frequency, and is named for it and for the time in UTC: `listen-14285.0kHz-usb-20261223-031507Z.wav`. The file is 16-bit mono at the audio's rate, 6 kHz or 12 kHz for AM, and 720 KB at most.

The tape is the audio as the station sent it. The file is that audio put through the cleaning the listener has on now: noise reduction if it is on, and for AM the hum notch and the de-emphasis (`tapeWav()` and its `nr` option). The file is therefore what was heard, with one exception: CW is saved 2.7 kHz wide, before the page's CW filter.

### The sound

The page plays the station's audio through a queue that absorbs the bursts the polls bring it in. The queue and everything after it is the player, which `newPlayer()` makes.

A page served over plain HTTP is not offered an AudioWorklet, and the sidekick serves plain HTTP ([sidekick.md](sidekick.md), **Why the sidekick has no TLS**). The page therefore hands samples to the browser in the callback of a ScriptProcessorNode, the older Web Audio interface.

**The queue.** Audio arrives in bursts, one poll's worth at a time, and the browser asks for samples at a steady rate. The queue sits between the two. It starts playing once it holds its target, 0.45 s of audio, which rides out an ordinary poll.

A late poll runs the queue dry. The audio that the poll missed then arrives all at once, late but whole, because the sidekick kept it (**The sidekick**, **Why two rings**), and playing starts again with it. The target then grows to the length that pause needed and a fifth more, up to 2 s, so that the next pause of that length is not heard. The cost is that much more delay between the page's tuning dial and the ear. With no further pause the target eases back toward its starting value over a few minutes, with a 180 s time constant.

A backlog more than 1.15 s over the target is cut back to the target.

**The rate.** One windowed-sinc interpolator takes the audio's rate straight to the browser's output rate. The audio's rate depends on its side (**The wire**), and the player learns it from each status. When the side changes, the queue starts again at the new rate, with a target as long in time as it was.

The interpolator's ratio is trimmed by up to 1% toward keeping the queue at its target. The trim follows the queue's length averaged over four seconds, so that it does not follow each poll's burst.

**CW.** In CW the audio also goes through a 300 Hz band-pass centred on 600 Hz, the **pitch** a signal tuned as CW is heard at, and is then levelled a second time. The second levelling is needed because the main board's gain, which follows the audio's peak, levelled the whole 2.7 kHz of the sideband and not the narrow band the filter leaves (**The DSP**, **Audio, a sideband**).

### The sound goes on with the phone locked

A phone stops a page's Web Audio when it locks, or when the browser goes behind another app. It keeps a playing `<audio>` element going, and the page's script with it. One function, `playThrough()`, uses that to keep Listen playing on a locked phone.

The sound, after everything the page does to it, is sent into a media stream that a hidden `<audio>` element plays. Where a browser has no such stream, or the element will not play, the sound goes straight to the speaker. The page also asks for a playback audio session, through Safari's `navigator.audioSession`.

The lock screen shows the frequency and the mode. Its pause control stops Listen and gives the radio back. Its play control starts Listen again on the same frequency, as **Start listening** does.

Three things follow from running locked:

- The page's timers run about once a second. The queue's growing target is what covers the longer wait between polls (**The sound**).
- The waterfall is not drawn while the page is hidden.
- FT8 stays stopped until Listen is stopped.

**Measured** (maintainer, 2026-12-24): on an iPhone, 590 kHz AM played on with the phone locked, and the lock screen read `590.0 kHz AM` and `micro-FT8 Listen`.

### The signal meter

On an HL2, while a signal is tuned, a meter under the frequency shows the signal's strength in three forms: the reading in S units, as an operator says it (`S7`, `S9+20`), a bar on an S meter's scale, and the power at the antenna in dBm, decibels relative to a milliwatt. The page works all of it out from what the station already sends, starting with `bandPowerDb()`.

#### What is measured

The meter measures the power in the span of spectrum the audio is taken from (**What is heard is marked on the waterfall**): a sideband's whole width, 9 kHz for AM, and the width of the CW filter for CW. **The sound** gives the sideband's width and the filter's. It sums that power from each waterfall row as it arrives. When the view is zoomed in past the span's edges, the meter measures the part that is in view. Band noise therefore reads higher in a wider mode, as it does on any receiver.

A row's bytes do not add up to a power directly, for two reasons: a row byte is the strongest of the FFT bins it covers, and the FFT's window spreads everything over 1.5 bins. The sum is therefore corrected by the number of bins a byte holds. The correction is exact at one bin to a byte. At eight bins to a byte a tone and noise need corrections 2.9 dB apart, the one used is midway between them, and the result is within 2 dB.

#### dBm

The power at the antenna, in dBm, is the measured power, less the radio's gain, plus the radio's full scale at no gain. The gain is the status's `lna_db`, which Listen steps down under a strong signal (**The stream**, **The receiver's gain**).

The full scale is +16 dBm on an HL2 ([hl2.md](hl2.md), **Facts**). That figure is other operators' measurement and not this bench's, and the meter is unproven against a signal generator ([TEST_PLAN.md](../TEST_PLAN.md), **Unverified**). A QMX has no such figure, so it shows no meter.

#### S units

S units are those of IARU Region 1's recommendation for below 30 MHz: S9 is −73 dBm and one S unit is 6 dB, so S1 is −121 dBm. Over S9 the meter reads decibels over S9. On the bar, S0 to S9 takes six tenths of the length and S9 to S9+60 takes the rest.

#### The needle

The reading rises at once and falls at 12 dB a second, so a voice reads its peaks and not the gaps between words. A receiver's meter behaves the same way, because it rides the receiver's automatic gain control, and IARU Region 1's recommendation asks for a fast attack and a decay of half a second or more. The needle starts again when another signal is tuned.

#### Measured

On the air, the same signal read within 3 dB at every width of view, from 25 kHz across to the whole 384 kHz stream. The signals were a local AM station, a quiet part of 20 m, and FT8's 14,074 kHz (an HL2, 2026-12-24).

One reading on this bench agrees with the full-scale figure. The table gives a quiet frequency, measured in a sideband's width at mid-morning on an end-fed wire (2026-12-24), beside ITU-R P.372's man-made noise for a residential location:

| Band | Read, dBm | ITU-R P.372, dBm |
| --- | --- | --- |
| 160 m | −75 | −75 |
| 80 m | −81 | −84 |
| 20 m | −92 | −99 |
| 15 m | −97 | −104 |
| 10 m | −107 | −107 |

The readings are within 7 dB of the model on every band. A full scale of 0 or +3 dBm, the figures two client programs use, would put them 13 to 16 dB under it. An antenna and a neighbourhood are not a signal generator, so this is a check that the figure is not far off, and no more.

### The CW decoder

In CW, the page reads the audio as Morse as it arrives, and shows the last of what it read on a line over the waterfall, with the sender's speed. The decoder is `webapp/app/listen_cw.js`, which `webapp/tests/test_listen_cw.js` runs under node.

The decoder is in the page for the reasons the cleaning is (**What the page does to the sound**). It reads the audio that arrives, which the listener hears about half a second later, after the player's queue. It is written from how Morse is sent, not from another decoder.

Morse is a tone keyed on and off. A **mark** is one unbroken length of tone, a dot or a dash, and a dash is three dots long. Gaps of one, three and seven dots part the marks of a letter, the letters, and the words. Speed is counted in words a minute. The pitch is the tone a tuned signal is heard at (**The sound**).

#### The tone

The decoder looks for the tone across what the listener hears, from 300 to 2,200 Hz in steps of 25 Hz. Each step has a Goertzel filter, a transform at one frequency, run over 40 ms and averaged over a second. The search is that wide because a strong station well off the pitch is heard through the skirts of the page's CW filter, and what is heard should be read (maintainer, 2026-12-24, on a station 825 Hz from a tap on 20 m).

A tone counts when its power stands four times over the median of all the frequencies, and four times over what is 100 Hz each side of it. Which tone is read follows four rules:

- A tone within 350 to 900 Hz, about the pitch, is read before a stronger one further off.
- That tone is held for ten seconds after it last stood for a second, so that a station pausing for an answer is not left for another station.
- With no tone standing anywhere, the decoder stays near the pitch.
- The decoder moves to another frequency only when that frequency holds twice the power, or to come back near the pitch.

#### The key, through six lengths at once

The decoder follows the key through six averages of different lengths at the same time. Each length is a **lane**, with its own marks, dot length and text.

The audio is first mixed down from the pitch and summed as a wave over 16 ms. That sum is 60 Hz wide, so a tone a little off the pitch, or sliding, is all there. The amplitudes that result are then averaged over 20, 30, 45, 68, 100 and 150 ms, one lane for each (`LANE_S`).

The length of the average decides how weak a signal can be read: an average over a whole dot holds the least noise that a dot can be told through. Because the sender's speed is not known beforehand, every lane reads, and the text shown is one lane's.

The lane is chosen from those that are reading. First comes the lane whose marks are nearest to dots and dashes of its dot length, and then the lane whose length is nearest the sender's dots. Two rules keep the choice steady:

- The decoder goes to another lane only when that lane has been better by a margin for half a second, because a change can cost a letter.
- It never goes to a lane that reads worse because the chosen lane's signal has stopped.

Lanes time their letters alike, so the lane that takes over carries on from the last letter shown.

#### Key down and key up

Each lane decides for itself when the key is down, by comparing the tone's amplitude with the noise's and the signal's.

- **The thresholds.** The key is down when the tone is over 0.45 of the way from the noise's amplitude to the signal's, and up when it is under 0.35. A move is accepted once it has lasted a sixth of the lane's length.
- **The moment read** is three lane lengths in the past, so the lane can look both ways from it.
- **The signal's amplitude** is its average while the key is down, and no more than its greatest from three lane lengths before that moment to three after. It therefore rides a fade. The first milliseconds of a mark do not set it: they stand over the rest of the mark where the main board's gain came up in the gap before.
- **The noise's amplitude** is read 250 Hz each side of the pitch, and the quieter side is taken.

Three more conditions must hold for the key to be down:

- The tone is 1.6 times what is each side of the pitch at that moment.
- The signal is over the noise by a margin that depends on the lane: about 3 times the noise through the shortest lane and 1.7 times through the longest, which hears less of the noise.
- The signal is a quarter of the strongest it has been in the last seconds.

Together these keep three things from being read as keying. The main board's gain, which brings the noise up between words, does not read as a key down. A crash of static is not a mark. What is left when a strong station stops is not read.

#### The speed

The dot's length is the length that most of the last 24 marks fit, either as a dot or as a dash three times as long. A few false marks do not move it, and marks all of one length say nothing about it. The rest of the timing follows from the sender's own marks:

- **Dot or dash.** A mark is a dot when it is shorter than the geometric mean of this sender's dots and dashes. A hand whose dashes are short of three dots is therefore read correctly. With the dividing line at two dots, a `73` came out as `74`.
- **The end of a letter** is a gap as long as a dot's mark and the gap inside a letter together. Where the key is taken to move shortens one of the two as much as it lengthens the other, so the pair is two dots long even when neither is one dot.
- **The end of a word** is a gap of two and a half of those pairs. For a hand that spaces its letters wide, it is 1.7 times that hand's gaps between letters, which otherwise comes out as one letter to a word.
- **Another sender.** When the last eight marks alone give a dot length a quarter off the one in use, another station has answered, and the older marks are let go.

The speed shown is worked out from the same pair, a dot's mark and the gap inside a letter.

#### Nothing is read that is not sending

A lane gives text only while its marks look like Morse. Three conditions say so:

- Four fifths of its marks are a dot or a dash, each within a factor of 1.3.
- A fifth of its marks are dashes. What noise leaves through a lane is about as long as the lane, which is a dot's length, and seldom three times that.
- The sender's dots are 0.7 to 2.2 times the lane's length.

Until the conditions hold, the lane keeps its marks unread. When they do hold, it reads the kept marks from the first word gap after which they fit. A dot is 26 to 300 ms, which is 40 down to 4 words a minute.

#### Measured

**On the bench** (`node webapp/tests/listen_cw_bench.js`, 2026-12-24). Each figure is the percentage of a 118-letter text read right, over two runs. The columns are the tone, with the key down, over the noise in 50 Hz. The figure in brackets is the first decoder, which used one 24 ms average and a threshold on the peak.

| Words a minute | 16 dB | 13 dB | 10 dB | 8 dB | 6 dB |
| --- | --- | --- | --- | --- | --- |
| 13 | 99 (100) | 100 (93) | 100 (0) | 95 (0) | 64 (0) |
| 20 | 100 (100) | 99 (0) | 96 (0) | 79 (0) | 34 (0) |
| 28 | 100 (9) | 97 (0) | 84 (0) | 61 (0) | 20 (0) |
| 35 | 100 (1) | 99 (0) | 73 (0) | 50 (0) | 2 (0) |

The same bench with the signal fading 14 dB every three seconds and every length up to 15% off:

| Tone over the noise | Six lanes | The first decoder |
| --- | --- | --- |
| 30 dB | 98 to 99 | 76 to 88 |
| 20 dB, where the troughs are under the noise | 69 to 80 | 22 to 41 |

**On the air** (20 m and 30 m, an HL2, 2026-12-24). Seven recordings of stations whose text is known from its sense were scored by the nearest part of what came out.

- The decoder read 92.7% of 245 characters right, against 93.5% for the first decoder, so it is no better on strong stations.
- `CQ DE W1AW/4NC` and `SOUNDS L IKE U G OT THAT PADDLE MASTERED` came out right where the first decoder had them wrong. `CQ POTA` came out as `C□OTAN` where the first decoder had it right.
- Two recordings of an empty frequency gave nothing and eight letters.
- A recording of a weak, broken signal that the maintainer could hear (20 m, 14,041 kHz) gave nothing from either decoder.

The decoder is a help to the ear, not a replacement for it. A recording whose text is known, such as W1AW's code practice, is what would measure it on the air.

### The SSTV decoder

On a sideband, the page watches the audio as it arrives for the header that a slow-scan picture starts with, or for the lines of a picture already going. It draws the picture above the waterfall as the lines come, 320 by 256 pixels. The decoder is `webapp/app/listen_sstv.js`, which `webapp/tests/test_listen_sstv.js` runs under node.

Nothing switches the decoder on, because neither a header nor a picture's lines is something a voice makes. It is in the page for the CW decoder's reasons, and like that decoder it reads what arrives, not what is played. It is written from the modes' published timings, not from another decoder.

#### The pictures kept

A picture stays on the page, with where and when it was heard. **Save picture** downloads it as a PNG named for the frequency and the time. The last six pictures that came to eight lines are kept in a strip under the one shown, newest first. Every program read for this keeps what it received: MMSSTV and QSSTV save each picture, and OpenWebRX+ has a browser of them.

**They are kept with the browser,** in an IndexedDB database, `microft8_listen_sstv_v1`. They have a database to themselves because a picture is a third of a megabyte as drawn, which is too much for the store the settings use. A page opened again therefore has them, as the strip alone until one is tapped or one arrives. **Clear** lets them all go. A browser with no such store, such as a private window, keeps them until the page closes.

A tap on a picture in the strip shows it, and it stays shown while newer ones arrive beside it. The picture that is arriving is then drawn in its small picture in the strip, which has a dashed edge, and the note says that another is arriving.

#### The modes

The decoder reads four modes, which are nearly all of what is sent on HF. It knows a mode by the code in the header (`MODES`). The modes differ in the length of the sync pulse that starts or divides each line, and in the length of the line:

| Mode | Sync pulse | Line |
| --- | --- | --- |
| Martin 2 | 4.9 ms | 227 ms |
| Scottie 2 | 9 ms | 278 ms |
| Scottie 1 | 9 ms | 428 ms |
| Martin 1 | 4.9 ms | 446 ms |

A header for any other mode starts nothing. Robot and PD modes are not built.

#### The frequency

A picture is one tone whose frequency is the brightness, from 1,500 Hz for black to 2,300 Hz for white. The decoder shifts the audio down by 1,700 Hz and keeps 900 Hz each side. The turn of that signal from one sample to the next is the frequency, so the decoder has one frequency value for each sample at 6 kHz.

A pixel is 1.4 to 2.7 samples, so a picture is soft across, about as a 2.5 kHz channel carries it. The 8-bit audio and the main board's gain cost nothing, because the picture is in the frequency.

#### The header

A header is sent in this order:

1. A leader: 300 ms of 1,900 Hz.
2. A start bit of 1,200 Hz.
3. Seven bits of the mode's code, lowest first: 1,100 Hz for a one and 1,300 Hz for a zero.
4. A parity bit that makes the number of ones even.
5. A stop bit.

Each bit is 30 ms. The decoder looks for a header every 2.5 ms. One counts when the leader is steady, every bit is within 80 Hz of a value it can have, the parity is right, and the code is a mode the decoder reads.

**How far the leader is from 1,900 Hz is how far off the dial the sender is,** up to 200 Hz, and the picture is read against that offset, the sender's frequency error against the frequency tuned. The offset has to be measured because a tap on the waterfall is seldom nearer than that, and an offset left in tints the whole picture.

#### Each line keeps time by its own pulse

The sync pulse of a line is a tone of 1,200 Hz, of the mode's length (**The modes**). The decoder looks for it 4 ms each side of where the lines before put it.

Each pulse found moves the line's time half way to the pulse, and the line's length a little. That follows a sender's clock that is up to half a percent from ours. Drawn to our clock alone, such a picture slants.

A line whose pulse is not found is drawn where the lines before put it. A fade therefore costs the lines it covers and not the shape of the rest.

#### Lines that have moved are found again

A pulse that is not where it was looked for may be elsewhere. Either samples were lost that nobody counted, or the sender stumbled.

The decoder then looks for a pulse through the whole line about the expected place, half a line each side. It uses the joining test (**A picture already going when it is tuned in is joined**) against this picture's frequency offset. A pulse found this way one line after another found this way is where the lines are from then on. Two or three lines are spoiled, and the picture goes on.

Without this search, a picture whose lines move is given up while its tone is there, and is then joined again as another picture. A recording off the air and the maintainer's strip of part pictures both showed that (2026-12-24).

#### A picture ends when its tone does

A picture ends when its tone stops, not when its pulses stop being found. The decoder tells a tone from noise by how far the frequency moves from one sample to the next. A tone's frequency moves little: under 130 Hz for most of a line, and 40 to 110 Hz at the median off the air. Noise's moves a great deal, 170 to 220 Hz.

A picture ends as lost after 15 s of lines that have neither two pulses in a row nor a tone. Tuning away also ends it.

#### Speckle is taken out where it stands out, and nothing else is touched

A weak signal's picture is speckled with dots of any colour, where noise outweighed the tone for a sample, and with streaks of them through a fade. Two median filters take out what stands out:

- A sample whose frequency is 150 Hz or more from the median of itself and its two neighbours is read as that median.
- A pixel whose colour is 48 or more, of 255, from the median of itself and the pixels above and below is shown as that median. The picture keeps its lines as read beside the lines as shown.

A strong picture is left as it was read. The one thing lost is a line one pixel tall in strong contrast.

On 40 m, in a Martin 2 picture at S6, flat colour came out flat and the callsign could be read, where without the filters it could not (2026-12-25 UTC).

#### A picture already going when it is tuned in is joined

Most pictures are already going when they are tuned in, because a tap on a signal comes after its header. Every program that reads these pictures meets the same thing: QSSTV finds the mode without the header by default, and OpenWebRX+ does not, and says it loses such pictures. The decoder therefore **joins** a picture part way, knowing its mode by its lines.

**Finding the pulses.** With no picture going, the decoder looks through the audio for line pulses. A pulse is a stretch of a sync pulse's length whose frequency is within 200 Hz of the pulse's, steady, and 200 Hz under what is each side of it. Four pulses that are one mode's line apart are that mode, because the four modes have four line lengths. The picture is drawn from the fourth pulse, starting at the picture's top. The page says "joined part way" and counts the picture's lines.

**The offset from the dial.** How far the pulses are from their nominal frequency is how far off the dial the sender is. Four pulses in noise give only a rough figure, so each pulse found afterwards moves the offset a tenth of the way to what that pulse's middle says (`OFF_PULL`). The figure is rough for a reason: noise pulls a weak tone's frequency toward the middle of the audio, and the pulses with it. On 40 m (2026-12-25 UTC), four pulses gave 89 Hz for a station that a header had put 21 Hz the other way, and the offset had come to 34 Hz by that picture's end.

**Black that looks like a pulse.** Black in a picture sent low of the dial looks like a pulse, and comes a line apart too. It is told by the true pulses, which are 300 Hz below it.

**A picture cut short gives back what it drew after the last line it has evidence for,** because that was drawn from noise. The evidence is a second pulse found in a row, a tone through the line, or the word of the lines laid over each other (**A weak picture is joined, and held, by its lines laid over each other**). A picture is cut short when it is lost, when the next picture begins over it, when the listener tunes away, or when a joined picture runs on to the full height past its sender's end.

#### A weak picture is joined, and held, by its lines laid over each other

At S6 in noise, few pulses pass the joining test alone, and four in a row seldom do. The decoder therefore also lays a picture's lines over each other, so that the pulse stands out of the noise.

**Joining.** Every second with no picture going, the decoder cuts the last 3.3 s of frequencies into each mode's lines and takes the median down each column. Noise is as often above as below, so the pulse stands where it is. The lowest stretch one pulse long is the picture's pulse when all of these hold:

- It is near the pulse's frequency: within what the joining test allows, or up to 150 Hz above that, since noise pulls a weak tone's reading up.
- It is 150 Hz under both its flanks.
- It is 80 Hz under everything else in the line.
- Each half of the lines alone puts it in the same place.

The picture is drawn from the first of those lines.

**A picture going is held the same way.** When a line's pulse is not found alone, on every fourth line the lines before are laid over each other. If the pulse is where it should be, in all of them and in the later half alone, those lines count as the picture's, and the pulse says where they are.

**What is found only so is not shown until eight of its lines have had their pulse found alone,** each the second in a row or later. A signal that is under the noise altogether passes the laying-over and draws snow. Off the air, the weakest pictures that could be made out had 14 such lines or more, and snow had 6 or fewer.

A picture joined by four pulses needs two such lines before it is shown. A keyed tone near 1,200 Hz once gave four pulses a Martin 1 line apart, and its lines of snow were kept (**The morning after**).

**What it costs.** A weak picture appears some seconds late, whole to that point. The page's processor time for the decoder with nothing to draw goes up by half: from 10.2 s to 15.4 s for 15 minutes of noise, under node on a workstation.

**Why it is needed.** On 40 m (2026-12-25 UTC), with the joining test alone, two pictures were joined 57 lines in. Started 15 s into another picture, the decoder joined nothing for that picture's last 43 s.

#### Samples the station says went missing are counted in

The station says when samples went missing and how many, the audio's `gap` (**The wire**). The decoder counts those samples in, drawn black, so the lines after them are on time. More than 5 s missing ends the picture.

A weak WiFi link loses an eighth of a second now and then. Counted in, that spoils part of one line and shears nothing. On the bench (2026-12-24), 750 samples were lost once in five minutes, where two reads together went 2.8 s unanswered, which is more than the sidekick's audio ring holds (**The two rings**).

#### Measured

**In the test only** (2026-12-24). The pictures come from the test's sender, `webapp/tests/sstv_encode.js`, which is written apart from the decoder.

- Each mode is read whole.
- At 120 and 150 Hz off the dial, with the clock a fifth of a percent out, the colours are right and there is no slant.
- In noise with the tone 5 dB over it in 3 kHz, the picture is rough and in place. At 3 dB no header is found.
- A picture is read with 750 and 250 samples missing, and through a fade of 8 s.
- Noise, a voice's tones, a carrier on 1,900 Hz, a header with its parity wrong and a header for Robot 36 start nothing.
- Joined sixty lines in, each mode is known and is drawn from four lines on to the picture's end and no further. The same holds 140 Hz off the dial with the clock out.
- Morse on 1,200 Hz and a teleprinter start nothing.
- In noise, what is shown is nearer the picture sent than what was read. Lines two pixels wide and two tall in a clean picture are shown as read.
- With 700 samples gone uncounted and 300 heard twice, a picture stays one picture to its end, in place again within ten lines of each.

**Off the air, one recording** (bench, 2026-12-24, an HL2 on 20 m). Fifteen minutes of 14,230 kHz were kept by `tools/listen_probe.py --wav` and given to the decoder under node.

| The decoder | What the recording gave |
| --- | --- |
| Headers alone | One header: a Scottie 2 picture 18 Hz off the dial, from a clock 0.005% off ours. All 256 lines, upright, its colours right and its lettering read. |
| With joining | Two more pictures, each Scottie 2 and joined part way: the last 58 lines of one, clean, and 120 lines of one under another station. |
| With lines found again where they had moved | Those two are one picture of 239 lines, its lettering read. |

**Through the page, a whole picture** (maintainer, 2026-12-24, 14,230 kHz on a phone), with bands of noise where it faded and its lettering in place below each.

Which of the four modes have been read off the air is not recorded beyond Scottie 2 and Martin 1.

### Starting and leaving

When Listen starts, the page first passes over what the sidekick's rings hold, which is the last run's, and only then asks the station to start. When the listener leaves the page, it sends `off`. A page that cannot send it is covered by the main board's hold (**Listen takes the radio**).

**In the code**

| What | Where |
| --- | --- |
| The player: the queue, its target and the interpolator | `newPlayer()`, `webapp/app/listen_core.js` |
| A change of the audio's rate | `playerRate()`, `listen_core.js` |
| Playing through an `<audio>` element | `playThrough()`, `webapp/app/listen.html`, with `createMediaStreamDestination()` |
| The lock screen | `showPlaying()`, `listen.html` |
| The power in the span heard, from a row | `bandPowerDb()`, `listen_core.js` |
| The correction for the bins a byte holds | `rowSumGain()`, `listen_core.js` |
| dBm from that power and the radio's gain | `meterDbm()`, `listen_core.js`; `lna_db` in `porta_listen_status_t`, `components/porta_proto/include/porta_proto.h` |
| S units and the bar | `sMeter()`, `listen_core.js` |
| The needle's rise and fall | `meterStep()`, `listen_core.js` |
| The CW decoder's lanes | `LANE_S`, `webapp/app/listen_cw.js` |
| Choosing the lane whose text is shown | `choose()`, `listen_cw.js` |
| The dot's length | `dotOf()`, `listen_cw.js` |
| A dot's mark and the gap inside a letter | `unit2()`, `listen_cw.js` |
| The gap that ends a word | `wordGap()`, `listen_cw.js` |
| Whether a lane's marks are sending | `fits()`, `listen_cw.js` |
| The CW bench | `webapp/tests/listen_cw_bench.js` |
| Keeping pictures with the browser | `sstvKeep()`, `listen.html` |
| A picture begun, and a tapped one staying shown | `sstvBegun()`, `listen.html` |
| The modes read | `MODES`, `webapp/app/listen_sstv.js` |
| A sample's frequency | `hear()`, `listen_sstv.js` |
| The header | `header()`, `listen_sstv.js` |
| A line and its pulse | `line()`, `listen_sstv.js` |
| Finding lines that have moved | `wide()`, `listen_sstv.js` |
| Whether a tone is there | `alive()`, `listen_sstv.js` |
| Speckle: a sample, and a pixel | `steady()` and `mend()`, `listen_sstv.js` |
| Joining by four pulses | `seek()` and `pulse()`, `listen_sstv.js` |
| A picture cut short | `cut()`, `listen_sstv.js` |
| Lines laid over each other: to join, to hold, and one mode's lines | `fold()`, `refold()` and `foldOne()`, `listen_sstv.js` |

## Measured (bench, 2026-12-22, HL2 gateware 74.2 with the N2ADR board, 20 m)

This section records what Listen was measured to do: what a stream costs the main board, where audio was lost over a weak WiFi link and what was changed because of it, and what the slow-scan decoder drew over an evening and a morning on the air. Most of it was measured with one tool, `tools/listen_probe.py` (**The two routes**).

The probe runs Listen for a set time and reports the rows and the audio that arrived and the gaps in the audio. It can keep the audio as a WAV file and a trace of its reads. Like the page, it gives up a read that has gone 0.8 s without an answer and asks again.

### Two stream rates

A stream was run at each of two rates. The last column is the share of core 1's time that the DSP took, from the line the main board's console logs every 15 s, `listen: <ms> ms of DSP in <ms> ms, …`.

| Stream | Rows | Audio | Lost packets | DSP, of core 1 |
| --- | --- | --- | --- | --- |
| 192 kHz, 45 s | 5.0/s | 5,956 samples/s, no gap | 0 | 39% |
| 384 kHz, 62 s | 5.0/s | 5,945 samples/s, one gap (a 1.1 s poll) | 0 | 62% |

Two checks showed that what the stream carries is right:

- The audio of 14.074 MHz USB from the 192 kHz stream was resampled and given to `jt9`, WSJT-X's decoder. It decoded 63 FT8 signals in one 15 s slot, so the sideband's sense, the tuning and the audio chain are right.
- The page, in Chrome against the same station, found and played voices on 20 m and on 40 m (lower sideband), and CW on 20 m.

### The soak: where the audio went (2026-12-22, 40 m phone at 192 kHz, the sidekick's WiFi at −80 dBm)

The first build of Listen dropped out often on a phone. This soak found where the audio went, and each change it led to is described here with the figures that justify it.

The probe's `--trace` option writes one line for each read: when it ended, how long it took, what it brought and what was missing. That trace, played through the page's player queue, says what a listener would have heard. Pings ran beside each run, four a second.

Two words are used throughout. A **gap** is a length of audio that never reached the listener. A **pause** is a silence the listener hears while the player's queue is empty, whether or not audio was lost.

#### Where the audio was lost

Nothing is lost before the sidekick. In every run the HL2's packets, the main board's ring and the status's `lost` count read 0.

About once in two minutes Port A loses a message, a frame or two. What is lost is 250 samples, 42 ms of audio, heard as a click. The sidekick counts these in `sk_crc_errors`.

The sidekick's WiFi is the cause of the rest. A lost packet of a reply waits a second or more to be sent again, so reads took over a second 5 to 23 times in each run. With Listen off:

| What | Result |
| --- | --- |
| Pings the sidekick lost | 90 of 1,332, mostly one or two at a time |
| Pings the router lost | 6 of 2,475 |
| The sidekick out of reach | two or three times in ten minutes, for 5 to 12 s |

#### The access point behind it

The cause of the WiFi losses was one access point's radio, not the sidekick. The sidekick was joined at −80 dBm to a node of the bench's mesh a room away. It heard the node beside it at −63 dBm, the node it had used at −56 to −68 dBm a week before.

Told to join only the near node, the sidekick was never answered through an association or its key exchange. It tried twelve times in a minute, the reasons given were 4, 4, 2, then 15, 2, 2, and the same happened under another hardware address. Each join by signal strength ended on the far node.

A laptop showed the same fault on the near node's 2.4 GHz radio:

| The laptop joined to | Signal | Pings lost to the router | The node's rate to it | Frames unacknowledged |
| --- | --- | --- | --- | --- |
| The near node's 2.4 GHz radio | −37 dBm | 16 of 40 | 2 Mbit/s | 18 |
| The far node | −57 dBm | 2 of 40 | 287 Mbit/s | none |
| The near node's 6 GHz radio | not recorded | none | not recorded | not recorded |

All three nodes share channel 11. The figures in this soak are therefore those of a link at −80 dBm, and the link is that weak because the radio that should serve the bench does not hear its clients.

#### What each change bought

| Change | Result |
| --- | --- |
| One ring for the audio and the rows, as first built | In five minutes, 8 gaps and 2.5 s of audio lost, each at a read that took over 1.4 s. Through the page's queue of that build, 24 pauses. |
| Two rings | In ten minutes, audio was lost only in the two outages longer than 5 s. The same trace gives 34 pauses through the earlier queue and 8 through the queue that grows its target. |
| Reads given up as the probe gives them up, and asked again | Replies more than 1.5 s apart fell from 12 in ten minutes to 5. |

The two rings are explained in **Why two rings**, and the growing target in **The sound**.

The page also covers a short gap. It fills a gap of up to half a second so that what follows is on time. The fill is the sound before the gap, played backwards and faded out over 50 ms, and what follows the gap fades in over 5 ms. Both fades are there because silence cut in mid-wave is a click.

In Chrome on the bench, the page itself ran ten minutes with 18 swipes of the page's tuning dial. It had 5 pauses after the start and 15 s of silence in all, 12 s of that in one outage of the WiFi, and the outage did not stop Listen. At a hold of ten seconds on the main board, an outage of eight seconds stopped Listen in two runs of three; `PORTA_LISTEN_HOLD_MS` is longer than that.

#### The sidekick's heap

These figures are from 2026-12-23, on the spike's sidekick, built from its defaults, whose Listen code is this code.

| What | Free heap |
| --- | --- |
| At rest | 74 KB |
| While Listen runs | 48 KB |
| Lowest in a session with no fault (`sk_heap_min`) | 19 to 27 KB |

The rings are 24 KB of the difference between the first two rows. They are taken at the start and given back within 4 s of Stop. Six sessions one after another each left the same free heap: 780 bytes fewer than a fresh start, lost once and not again.

The lowest point of a session with no fault is its start, a page load with the rings already taken.

The main board's heap reads the same before and after a session (**What it costs a station that never listens**, **PSRAM**).

#### A burst of broadcast frames

About once in 40 minutes the sidekick's free heap fell to almost nothing for under a second. In two soaks of 40 and 45 minutes its lowest was 3,296 and 1,216 bytes, with allocations of 1,700 bytes failing, and with no stall and no lost link beside it.

The cause was the WiFi driver holding what it had just received. A burst of frames sent to every station on the network is copied into the heap frame by frame, up to 32 of them. Listen did not cause the bursts; its rings left the least room for them.

The driver is held to six frames ([sidekick.md](sidekick.md), **Tasks and cores**, what the WiFi driver may hold). With that limit, 40 minutes of the same soak bottomed at 22,328 bytes with no allocation failed. The page was silent for 20 s of those minutes, in 19 pauses, against 28 to 49 s before.

#### A WiFi stall

A stall is a time when frames arrive at the sidekick and none leave. `tools/sidekick_load/tx_stall.py` makes one on demand, and these runs had a page listening and nothing else asking (bench, 2026-12-23).

Allowed the usual deadline, a Listen reply holds the heap down through a stall. Each read the page has given up stays open at the sidekick, where a sender is blocked in its 4 KB reply. With the whole sender pool blocked, nothing else is answered either.

A Listen reply therefore has a shorter deadline, which **The sidekick**, **A reply's deadline** gives with what each open read costs. Reads given up in a row also wait longer each time, twice as long after each one up to 3.2 s, so fewer are left open to cut.

The table gives the sidekick's lowest free heap, in bytes, in each stall:

| Stall | Replies allowed the usual deadline | Replies cut at Listen's |
| --- | --- | --- |
| 12 s, every frame dropped | 5,456 | 15,808 |
| 12 s, only frames over 200 bytes dropped | 11,556 | 15,264 |
| 25 s, every frame dropped | not run | 14,552 |
| 25 s, only frames over 200 bytes dropped | not run | 18,796 |

With replies cut, each figure is no lower than that run's start, and no allocation failed in any run.

#### After a long stall

A long stall once let the sound come back and then go again for half a minute. The page's request, `POST /api/listen`, is what keeps the main board listening. Through 25 s of nothing leaving the sidekick, that request sat unanswered: its reply was lost, the sidekick sends a lost reply again only after a wait that doubles each time, and the page sent no other request until that one was answered.

The main board heard no request for the length of its hold and gave the radio back. When the stall ended, the page played what the sidekick's audio ring held, and then nothing for 26 s more.

Two limits in the page prevent this:

- The request is given up after 2.5 s (`POST_GIVE_UP_MS`) and sent again.
- No answer stops Listen only after 90 s without one (`QUIET_STOP_MS`). A rule of three unanswered requests in a row, tried first, is not used.

#### What is left

What is left is the outages themselves, which belong to the sidekick's link and not to Listen: nothing here plays through 12 s of no network.

The runs of 2026-12-22 were also on a sidekick built from a stale `sdkconfig`, whose WiFi transmit buffers were taken from the heap as frames were sent and not set aside ([sidekick.md](sidekick.md), **Tasks and cores**). The heap figures were taken again without that fault. The counts of pauses were not.

### Slow-scan through an evening (2026-12-25 UTC, HL2, the sidekick's WiFi at −68 to −76 dBm)

`tools/listen_sstv_soak/soak.js` ran the page itself, headless, against the station for 140 minutes from 00:00 UTC. It made four runs, moving between slow-scan's frequencies and twice to a voice in use. An agent ran it, from a workstation on the station's network.

The soak keeps every reply the page read, so a second tool, `tools/listen_sstv_soak/replay.js`, can put the same audio through another build's decoder.

| Where | Time | Pictures | Drawn from no picture |
| --- | --- | --- | --- |
| 7,171 kHz LSB | 95 min | 5 | 0 |
| 3,845 kHz LSB | 25 min | 0 | 0 |
| 14,230 kHz USB (after dark) | 8 min | 0 | 0 |
| A voice in use, 7,194 and 3,716 kHz LSB | 13 min | 0 | 0 |

- **Five pictures, and none came out in pieces.** All were Martin 2, from one station at S5 to S7, between 00:24 and 00:36 UTC. The other 83 minutes on 7,171 kHz had no picture sent.
- **One had its header, and four were joined part way.** The one with a header drew 256 lines. The page read no header through the noise for the other four, which drew 244, 233, 255 and 225 lines.
- **Nothing was drawn from noise or speech.** The first three runs were on the build before speckle removal and dial-offset refinement, and the last 56 minutes on the build with them. The recorded replies of every stay on a frequency, put through the newer decoder, gave the same five pictures and no other.
- **The audio lost 37 s of 8,421 (0.4%) in 29 gaps.** The longest was 7.7 s. None fell inside a picture, so what a gap does to a picture on the air was not shown.
- **A weak picture remains speckled.** With the speckle taken out, the callsign in a corner and large flat shapes can be read. Lettering a few lines tall at S6 cannot.

#### The morning after

The same tools and build ran from 12:28 to 14:18 UTC: 60 minutes on 7,171 kHz, 10 on 3,845 kHz and 39 on 14,230 kHz as 20 m opened.

- On 40 m there were twelve Martin 2 pictures at S6 to S7. None was in pieces, and two were begun 57 lines in.
- There was one false picture, drawn from a keyed tone.
- On 20 m there were three weak pictures: a Scottie 2 that came in two pieces, and two others caught only in part.

The line counts of each are in the table below.

Results like these are what laying a picture's lines over each other was written for (**The SSTV decoder**, **A weak picture is joined, and held, by its lines laid over each other**). It was judged on the kept replies of both soaks, replayed through the decoder with and without it:

| The same audio | As it was | With lines laid over each other |
| --- | --- | --- |
| Noise, voice and bands with no picture, 144 minutes | no picture | no picture |
| The keyed tone | 14 lines of snow | nothing |
| The 20 m Scottie 2 in two pieces | 14 and 138 lines | one picture, 246 lines |
| The other two on 20 m | 11 and 58 lines | 203 and 166 |
| The two begun 57 lines in | 199 and 199 | 256 and 256 |
| The shortest three on 40 m | 75, 136 and 169 | 250, 256 and 230 |
| A picture not found at all | nothing | 255 lines |

A picture joined in its first lines runs to the full 256 lines, the last few of them after its end. This sender's pictures are black there. No picture in either soak got shorter.

**In the code**

| What | Where |
| --- | --- |
| The workstation's client, its trace and its WAV | `tools/listen_probe.py`, `--trace` and `--wav` |
| The main board's console line for the DSP's time | `listen_task()`, `poe_p4/main/listen_task.cpp` |
| Filling a short gap, and the two fades | `playerPush()`, `webapp/app/listen_core.js` |
| How long a read waits before it is given up | `giveUpAfter()`, `listen_core.js` |
| Giving up the keep-alive request, and stopping after no answer | `POST_GIVE_UP_MS`, `QUIET_STOP_MS`, `webapp/app/listen.html` |
| The sidekick's counters, in the `GET /api/config` reply | `sk_crc_errors`, `sk_heap_min`, `sidekick/main/host_link.c` |
| A stall on demand | `tools/sidekick_load/tx_stall.py` |
| The slow-scan soak and its replay | `tools/listen_sstv_soak/soak.js`, `tools/listen_sstv_soak/replay.js` |

## The simulator

The simulator runs Listen with no radio, for the page's tests and for work on the page. One file, `host_mock/sim_listen.cpp`, gives `sim_station`, the simulated station, both of Listen's routes.

The simulator hears a made-up band:

| Band | What is on it |
| --- | --- |
| 20 m | Two voices, a keyed carrier and a steady carrier |
| 40 m | A voice and CW |
| 15 m | A slow-scan picture's header and first lines, every ten seconds |

Those signals run through the real `listen_dsp`, the real message codec and the sidekick's ring code. `tools/serve_webapp_local.py --sim` therefore runs Listen with no radio, as an HL2 or, at 48 kHz alone, as a QMX.

As a QMX, the simulator has a QMX 60-15m's band ranges and its `RX outside band` setting, which is OFF to begin with. It refuses a centre by the main board's rule, `radio_config_hears()` (**A tune is checked twice**), and it takes a write of the setting through `POST /api/radio/setting`.

Two tests use it. `webapp/tests/test_sim_listen.js` starts and stops Listen through both routes, and `webapp/tests/browser/test_listen.js` holds the page to it.

**In the code**

| What | Where |
| --- | --- |
| The made-up band, and the two routes | `kBand`, `sim_listen_post()` and `sim_listen_data()`, `host_mock/sim_listen.cpp` |
| The simulated QMX's ranges, its centre check and its setting | `sim_qmx_hears()`, `host_mock/sim_station.cpp` |
| Serving the app against the simulator | `tools/serve_webapp_local.py`, `--sim` |

## What it costs a station that never listens

A station that only runs FT8 pays almost nothing for Listen. The memory a stream works in, the struct `ListenWork` and on a QMX a ring beside it, is taken when a stream begins and freed when it ends, and no task runs until the first Listen.

Two builds of one tree, with and without Listen, were compared (ESP-IDF v5.5.6, 2026-12-23):

| What | Without Listen | With Listen | Difference |
| --- | --- | --- | --- |
| Image | 977,088 bytes | 988,880 bytes | 11,792 more (1.2%) |
| PSRAM held from boot (`.ext_ram.bss`) | 17,955,744 bytes | 17,955,744 bytes | none |
| Internal RAM held from boot (static DRAM) | 76,860 bytes | 76,964 bytes | 104 more |

The budget for static DRAM is 85,000 bytes.

### PSRAM

Because Listen and FT8 never run together, neither holds memory for the other (maintainer, 2026-12-23). A stream's working memory is about 125 KB: the FFT's block and tables, the audio's two channels, and a read's frames. It is taken from the PSRAM heap when the stream begins and freed when it ends. On a QMX, the QMX's ring (**The stream**, **A QMX**) is taken and freed with it, 96 KB more.

A stream that cannot have its memory logs that and asks again each second.

On a QMX, ten streams in a row each took 211,520 bytes and left 15,589,856 bytes free when they ended, the same figure every time (bench, 2026-12-23).

FT8's buffers stay where they are while Listen runs. They are static, and Listen needs a seventieth of the PSRAM they leave free.

### Nothing runs

The task is created at the first Listen, with a 6,144-byte stack from the internal heap. Between streams it is kept, waiting.

On a QMX, FT8's ingest tests one flag at each read and does no more. The decode recall check, `tools/decode_recall`, passes unchanged.

**In the code**

| What | Where |
| --- | --- |
| A stream's working memory | `ListenWork`, `poe_p4/main/listen_task.cpp` |
| Taking it, freeing it, and asking again each second | `listen_task()`, `listen_task.cpp` |
| Creating the task, and its stack | `listen_task_start()`, `listen_task.cpp` |
| The static DRAM budget | `BUDGET_BYTES`, `tools/check_ram_budget.py` |
