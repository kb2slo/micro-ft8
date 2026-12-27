# Radio control: backends behind one table of operations

micro-FT8 drives one radio at a time: a QMX over USB, or a Hermes-Lite 2 over Ethernet. Everything the station does to that radio goes through one layer on the main board: tuning it, keying a transmission, Tune, the SWR sweep, and reading and writing the radio's settings. This document covers that layer and the QMX behind it: what is asked of any radio, how a QMX is set up at connection, how a transmission is timed, and what stops one. The HL2's side is in [hl2.md](hl2.md).

Three ideas organise this area:

1. **One table of operations per radio.** The rest of the firmware calls operations and asks about capabilities. It never asks which radio it drives.
2. **The radio's word comes first.** The station reads a QMX's bands and settings from the radio at every connection, writes one only when the operator asks, and labels decodes with the dial the radio reports, not the one it asked for.
3. **The main board times every transmission and bounds every key.** It places each tone from the slot boundary, gives an amplifier time to switch, handles a trip of the radio's SWR protection, and stops a key that is held too long.

**Terms.** The shared terms (main board, sidekick, Port A, QMX, HL2, FT8 and FT4, slot, QSO, CQ, dial, audio offset, channel, autoseq, CAT, PTT, SWR, WSJT-X and its decoder `jt9`, the web app's Operate and Settings tabs) are defined in [system.md](system.md), **Terms**. This document adds:

- A **backend** is the code that drives one kind of radio. The **core** is the code that does not depend on the radio: the slot loop, the TX scheduler and the TX HUD.
- A **link-up** is the CAT link to a QMX coming up, at boot or when the radio is plugged in or switched on.
- A radio is **keyed** while its transmitter is switched on. Its **PTT outputs** pass the keying on to an external amplifier.
- **I/Q** is the radio's received signal before demodulation: a stream of sample pairs covering a window of the band. The **LO** (local oscillator) is the frequency at the window's centre.
- **Tune** is a steady carrier for checking or matching the antenna. The **SWR sweep** measures SWR across a band by keying a carrier at one frequency after another.
- A QMX's **SWR protection** stops a transmission above an SWR threshold and sets a **lock**; one such stop is a **trip**.
- An **RF-sensing amplifier** picks its band filter from the RF it senses. The **prime** is a short carrier that switches it to a new band before a transmission.
- The **Menu Manager** is the QMX's CAT command `MM`, which reads and writes any item of the radio's configuration menus. A refused CAT command is answered `?;`.
- The **config reply** is the main board's settings as `key=value` lines, which the sidekick serves to the web app.
- The **TX HUD** is the event the main board sends while the radio is keyed, with the text, power, SWR and why a transmission stopped. The web app's **radio bar** shows it ([webapp_operate.md](webapp_operate.md), **The radio bar**).
- **Listen** is the web app's general-coverage receiver page ([listen.md](listen.md)).
- A **receive-only** band is one the operator has marked never to transmit on.
- **Host-tested** means covered by a test that runs on a development machine.

The flow, end to end: the operator's choice of radio in Settings selects a backend. At a QMX's link-up the main board switches its receive output to I/Q, reads its bands and settings from its menus, and learns its identity, so that radio's settings are in force before the dial is set. To transmit, the TX scheduler keys the radio at the slot boundary and sends each tone at its time, after the prime if an amplifier is on another band. While the radio is keyed the main board polls its power, SWR and protection lock. A trip, or a key the TX watchdog finds held past its cap, ends the transmission. Tune, the prime, the SWR sweep and the app's settings writes go through the same operations. The QMX backend sends CAT over USB and reads replies and pushed state through one parser, and the HL2 backend exchanges samples and status over Ethernet. The web app gets what either reports through the sidekick, in the config reply and in events.

```mermaid
flowchart LR
    subgraph core["Core, on the main board"]
        sched["TX scheduler<br/>messages, SWR trips, the watchdog"]
        carrier["Tune, the amplifier prime,<br/>the SWR sweep"]
        linkup["Link-up<br/>I/Q, settings, identity"]
        writes["Settings writes<br/>from the app"]
    end
    rc["Radio control<br/>operations and capabilities"]
    sched --> rc
    carrier --> rc
    linkup --> rc
    writes --> rc
    rc -- "operations" --> qmxb["QMX backend"]
    rc -- "operations" --> hl2b["HL2 backend"]
    qmxb -- "CAT commands over USB" --> qmx["QMX"]
    qmx -- "replies and pushed state" --> parser["Reply parser"]
    parser --> qmxb
    hl2b <-- "samples and status over Ethernet" --> hl2["HL2"]
    qmxb -- "readings, state, settings" --> rc
    hl2b -- "readings, status" --> rc
    rc -- "config reply and events" --> app["Web app,<br/>through the sidekick"]
```

## How it works

The core talks to the radio only through one component, `components/radio_control`, and never asks which radio it is. At the centre of the component is a table of operations, `radio_control_ops_t`, which each radio fills in. This section covers the table, the capabilities beside it, the parser that reads a QMX's replies, and how the station's radio is chosen.

### The table of operations

Each radio has one table of function pointers. A null pointer means "not supported", never a crash.

| What | Operations |
| --- | --- |
| Whether the radio is ready, and the start of its audio | `ready`, `on_audio_start` |
| Tuning | `sync_frequency_mode` |
| A transmission, one tone at a time | `begin_tx`, `set_tone_hz`, `end_tx` |
| Tune's carrier | `set_tune` |
| Setting the radio's clock | `set_time` |
| Transmit power and SWR | `reset_tx_power_swr`, `poll_tx_power_swr`, `get_tx_power_swr` |
| A radio handed the whole transmission | `begin_cpfsk_tx`, `tx_status`, `clear_tx_latch` |

The last row is for a radio that is given a whole transmission to time itself, which is the HL2 (**A radio handed the whole transmission**). The table also holds the operations that later sections describe: the radio's state, version and identity, its receive output, and its settings.

### Capabilities

Where the core or the TX HUD needs to know what a radio can do, it asks a capability, not the radio's name.

| Capability | What it says |
| --- | --- |
| `has_wattmeter` | The radio reports its transmit power. |
| `has_swr` | It reports SWR. |
| `can_set_time` | Its clock can be set. |
| `audio_is_uac` | Its audio arrives as USB audio. |
| `can_swr_sweep` | The SWR sweep can run on it. |
| `can_ps0` | It can be switched off over CAT, with `PS0;`. |
| `can_sr` | `SR;` reads its SWR-protection lock. |
| `key_to_rf_ms` | The least time it is keyed ahead of its first RF. |
| `handover_ms` | The time from being handed a whole waveform to keying. |

The last two are what the radio needs of a transmission's start. Both are 0 for a QMX.

### One backend per radio

Each radio's table lives in one source file. The QMX and the QMX+ are one backend until their CAT differs. The HL2's table is board code, because it drives the Ethernet stream, and it is registered with the component at start ([hl2.md](hl2.md), **Transmit**).

### CAT replies

One parser, `cat_reply_parser`, reads every reply a QMX sends. The USB serial callback feeds it. It keeps the last reply of each kind the firmware reads, among them `PC` (power), `SW` (SWR) and `FA` (frequency). `FA` is kept so that a sweep can tell a frequency the radio refused from one that took: after a refusal, `FA;` reads the old frequency. What the radio answers to the refused command itself is in **What a QMX tunes to**. The answer to `Q9`, the receive output, is read back at link-up (**The QMX's receive output**).

The radio appends terminal display codes, such as `ESC[7m`, to some replies. The parser drops them, because they would otherwise glue onto the next reply and hide its prefix.

### Choosing the radio

The radio follows Settings › Radio, live. The chosen radio is the one that feeds decode, and the one that transmissions, Tune, sweeps and band changes act on. A reply to a station goes out on the radio that heard it, never on another. One radio is chosen at a time; using both at once is an open question in the HL2 epic ([knpp](../roadmap/hl2-support.md), **Open**).

The choice is the QMX, or the HL2 under its backend. In firmware built with HL2 transmit off, choosing the HL2 selects `RADIO_CONTROL_NONE`, under which every operation is unsupported. Nothing can then be keyed, a QMX that is plugged in included.

Both transports stay installed once started. A change of radio only moves which one is active, with no restart.

A change of radio is refused while a transmission, Tune, a sweep or an amplifier prime runs, so that the radio that keyed is the one that un-keys. It is also refused while Listen is on. A transmission that is armed (chosen for the coming slot) but not yet keyed is cancelled.

The choice is made in one function, `radio_select_apply()`. A station that has both radios as channels replaces that function, not the components.

**In the code**

| What | Where |
| --- | --- |
| The table of operations | `radio_control_ops_t`, `components/radio_control/include/radio_control_backend.h` |
| Capabilities | `radio_control_capabilities_t`, `components/radio_control/include/radio_control.h` |
| The QMX backend | `components/radio_control/radio_control_qmx.cpp` |
| The HL2's table, and registering it | `poe_p4/main/hl2_radio.cpp`; `radio_control_set_hl2_ops()`, `radio_control_backend.h` |
| The reply parser (host-tested) | `cat_reply_parser`, `components/radio_control/cat_reply_parser.cpp` |
| Feeding the parser from the USB serial (CDC) callback | `poe_p4/main/qmx_transport.cpp` |
| Choosing the radio | `radio_select_apply()`, `poe_p4/main/radio_select.cpp` |
| Refusing a change of radio | `porta_host_config_set()`, `poe_p4/main/porta_host.cpp` |
| No radio under control | `RADIO_CONTROL_NONE`, `radio_control.h` |

## Rules

A few rules keep the core from depending on any one radio. Tune is the worked example, and most of this section is about it: one function, `radio_control_set_tune()`, puts a carrier on whichever radio is chosen.

### No `if (QMX)` in the core

No code branches on the radio: not in `poe_p4/main`, and not in the dispatcher in `radio_control.cpp`. Radio-specific behaviour is an operation or a capability.

### What not every radio has goes through a capability flag

The SWR sweep runs only where `can_swr_sweep` is set, which is a QMX and an HL2. A CAT power-off, `PS0;`, is sent before a restart that the board starts itself, and only where `can_ps0` is set.

### Tune is one operation

Tune is one operation on every radio that has a carrier, and `radio_control_has_tune()` says whether the chosen radio's table has it. Operate's Tune and the amplifier prime's pulse both go through that operation and through nothing else, so neither knows which radio it keys. The prime asks for it with `radio_control_set_prime()`, which is the same operation at the prime's level (**Prime an RF-sensing amplifier on a band change**).

A QMX answers with its SWR Tune mode (**QMX SWR Tune over CAT**). An HL2 answers with a carrier made from its own samples ([hl2.md](hl2.md), **Transmit**, Tune).

### Tune is on a channel

Operate's Tune belongs to a channel (maintainer, 2026-12-17). Port A's `TUNE` action carries a dial, which must be the dial of a channel the station listens to, on a band that is not receive only. A dial that is no channel is refused with "not a channel the station listens to". A `TUNE` with a dial of 0 means the first channel of the list on a band that may key.

The carrier goes out on that channel's dial, whichever the radio, and never on the radio's dial where the two differ. A QMX retunes for it and returns, as it does for a transmission (**TX timing on a QMX**). The prime's pulse is placed the same way (**The pulse**).

The station names the channel Tune is on, not the page that pressed Tune. It is `tune_channel` in the config reply and the channel in the TX HUD ([sidekick.md](sidekick.md), **Port A: the link to the main board**), so every page marks the same one ([webapp_operate.md](webapp_operate.md), **Band and frequency**).

### When Tune is refused

Tune is refused before anything is touched in two cases:

- **Tune is on another channel.** The reply is "Tune is on: stop it first". A Tune for the channel it is already on answers ok and does nothing.
- **A transmission is on.** The reply is "a transmission is on". This covers the time from the scheduler handing the transmission to the radio until its end, the keyed silence ahead of its RF included. On an HL2, taking Tune's dial would move the transmit oscillator (NCO) under the transmission, and Tune's carrier going off would end it.

A write of the `channels` setting meets Tune in two ways ([autoseq.md](autoseq.md), **The station's channels**). A write that ends Tune's channel takes Tune off. A write that would move the radio's dial while Tune is on a channel the write keeps is refused, "Tune is on".

### How Tune ends

A carrier that does not start is taken off again, and Tune is not left showing as on. The reply gives the radio's reason when it has one, and "CAT tune failed" otherwise.

A radio that ends a carrier by itself, as an HL2's latches do, ends Tune with its reason on the TX HUD. The main board also stops Tune itself on high SWR (**SWR protection trips on a QMX**).

### Adding a radio

Adding a radio means filling in a new table of operations and its capabilities, with no edit to the slot loop. That is the design's test. The HL2 is the second radio family, and it came in as a table of its own (**How it works**).

### Why a table, not `class Radio`

The variants are a closed set, and a C struct of function pointers is what the rest of this ESP-IDF tree uses. [STYLE.md](../STYLE.md) (**Structure**) allows inheritance only for closed sets like this one, and the table is the lighter form of it.

**In the code**

| What | Where |
| --- | --- |
| The dispatcher | `components/radio_control/radio_control.cpp` |
| Tune's carrier, on and off | `radio_control_set_tune()`, `radio_control.cpp` |
| Whether the chosen radio has a carrier | `radio_control_has_tune()`, `radio_control.cpp` |
| The prime's carrier | `radio_control_set_prime()`, `radio_control.cpp` |
| Tune's and the prime's calls | `tune_carrier_on()`, `prime_carrier_on()`, `poe_p4/main/porta_host.cpp` |
| Operate's Tune: its channel and its refusals | `porta_host_tune()`, `porta_host.cpp` |
| Whether a transmission is on | `decode_tx_state_get_tx_active()`, `components/decode_tx_state/decode_tx_state.cpp` |
| An HL2 taking a transmit dial | `take_tx_dial()`, `poe_p4/main/hl2_radio.cpp` |
| The radio's reason for refusing a carrier | `radio_tx_status_t.refusal`, `components/radio_control/include/radio_control.h` |
| A radio ending a carrier by itself | `radio_control_tx_status()`, read in `porta_p4_tx_hud_tick()`, `porta_host.cpp` |
| The CAT power-off | `radio_control_power_off()`, `radio_control.cpp` |

## The QMX's receive output

The QMX sends either demodulated audio or I/Q on the same USB audio stream, and the main board decodes only the I/Q ([decode.md](decode.md), **I/Q front end**). The backend therefore switches the radio to I/Q at every link-up, in `qmx_rx_path_tick()`, and the station places the radio's dial so that every channel it listens to falls inside the stream.

Three CAT commands control the output: `Q9 0;` selects audio, `Q9 1;` selects I/Q, and `Q9;` reads the setting back as `Q90;` or `Q91;`. The setting lasts until power-off and is not saved (CAT manual, `Q9`).

**IQ mode is validated on QMX 1_04_010** (**Firmware**). Older firmware with IQ mode may work: `Q9` is in the operating manual as far back as 1_00_012, but nothing earlier than 1_04_010 has been run. Without IQ mode nothing decodes. Operators read this in [Getting started](../../webapp/getting-started.md).

### At each CAT link-up

Because the radio forgets IQ mode at power-off, every link-up asks for it again. The main loop calls the backend on every pass, and the backend steps a small state machine:

1. It sends `Q9 1;Q9;` in one write, and waits up to 1 s for the reply.
2. A write that fails is retried after 5 s, three tries in all. After the third it is logged once and left.
3. A dropped link starts the sequence over.

Nothing is sent while a transmission, Tune, a sweep or a prime is running. A probe waiting then is sent again afterwards.

The reply parser reads `Q91;` and `Q9 1;` alike. It keeps the reading across `cat_reply_parser_reset()`, as it keeps the firmware version. Tune, the SWR lock queries and a transmission's end all call that reset.

### A radio that does not go to IQ

A radio that does not go to IQ decodes nothing, so the station warns about it once per link-up, on the console and in the debug log:

- `QMX Q9; reads audio, not IQ` when the radio answers `Q90;`.
- `Q9; unanswered: … may lack IQ mode` when it does not answer. A firmware without `Q9` does this: it answers `?;`.

Neither is retried, because a radio that refused once refuses again.

### Where the receive dial goes

The receive dial goes where every channel fits (maintainer, 2026-12-21). It is therefore not the frequency worked, and it may be on no channel at all.

A QMX's LO is 12 kHz below its dial. A channel's audio may reach 21.0 kHz either side of the LO, and may not cover the LO itself. Stated against the radio's dial, a channel fits when its dial is from 33 kHz below the radio's to 6 kHz above, except from 12 to 15 kHz below, where its audio would cover the LO.

One pure function, `qmx_rx_place()`, picks the dial:

1. It starts from a preferred dial: the band's standard FT8 dial while that is listened to, else the lowest FT8 channel's dial, else the lowest FT4 channel's.
2. If every channel fits from there, that is the dial.
3. Otherwise it makes the smallest move that holds them all, and the lower of two moves that are equally small.

The order of the list changes nothing. Channels more than 39 kHz apart fit no dial, and the list is refused ([decode.md](decode.md), **Channels**).

| Channels listened to | Receive dial |
| --- | --- |
| 14.074 with 14.090, with or without FT4 on 14.080 | 14.084 |
| 7.074 with 7.056 | 7.074 |
| 21.074 with 21.091 | 21.085 |

The same function places a plan's channels on the stream for the decode task ([decode.md](decode.md), **The source and its placement**).

### FT8 and FT4 on one dial

With FT8 alone, or with FT8 and FT4, the receive dial is FT8's, and FT4 fits beside it on most bands (operator decision 2026-11-07). FT8's channel is then 13,500 Hz above the LO, and an FT4 channel is that plus FT4's dial minus FT8's:

| Band | Where FT4's channel falls | What that means |
| --- | --- | --- |
| 20 m | 19,500 Hz above the LO, near the window's top | FT4 decoded there without thinning on the 2026-11-02 corpus ([decode.md](decode.md), **FT4**). |
| 40 m | 13,000 Hz below the LO, on FT8's mirror side | Image rejection, about 32 dB uncorrected, separates the two. |
| 15 m and 10 m | 66 and 106 kHz from FT8, outside the 48 kHz window | FT4 is heard there alone. |

**Listening to FT4 alone, the receive dial is FT4's** on any band ([decode.md](decode.md), **Channels**). FT4 is then the station's channel at the dial's usual place in the window. Its transmission is a near tone, at the dial plus its audio offset with no retune, as FT8's is.

Transmitting on a channel off the dial uses a far `TA` tone, one well above the dial's audio range, or on 40 m a retune (**TX timing on a QMX**). A reply on FT4 is built beside FT8 ([autoseq.md](autoseq.md), **The slot cycle**).

### Listen

Listen hears the same stream ([listen.md](listen.md), **The stream**). While Listen has the radio, FT8's ingest hands the I/Q on undecoded. The dial is tuned over CAT above the centre Listen asks for by the LO's offset, which puts the LO on that centre, and it is put back on the plan's dial afterwards.

### Measured

**The switch to I/Q** (bench, QMX 1_04_010). The switch applies at once and the stream keeps every frame, and `TA` keys the radio in IQ mode (2026-11-02). The radio's headphone jack keeps playing demodulated audio (2026-11-03).

**Received with a second channel** (a QMX, 2026-12-21, 40 m in the evening):

| Channels listened to | FT8 decodes a slot |
| --- | --- |
| 7.074 alone | 19.3, then 20.8 at the end of the run |
| 7.074 with 7.090: the dial at 7.084, and 7.074's channel 3.5 kHz from the LO | 20.1 |
| 7.074 with 7.056: the dial at 7.074 | 21.9 |
| 7.074 with 7.056 and FT4 on 7.0475 | 20.1, and one FT4 decode |

So 7.074 lost nothing to the second channel or to the moved dial.

**Transmitted with the dial moved** (2026-12-21 and 2026-12-22, 40 m, listening to 7.074 and 7.090 with the dial on 7.084). Tune and CQs went out on each channel's dial and the radio returned to 7.084, and a QSO was completed on 7.074.

**The second channel was worked by moving the pair down 17 kHz** (2026-12-22, 07:57 to 08:06 CST, main board `2a2fc9c`). Nothing was on 7.090 or 7.056, so the station listened to 7.057 with 7.073 instead. That puts the dial on 7.067 and 7.073 where 7.090 sits, 6 kHz above the dial, and it hears 7.074's stations 1,000 Hz higher in the audio.

- 7.073 decoded in every one of 11 slots, 12.6 a slot, as many as 7.074 alone had given in the part of the band both hear.
- A CQ on 7.073, sent at 2,000 Hz so that a receiver on 7.074 hears it at 1,000, was answered. The QSO was completed and logged on 7.073, with the radio reporting 7.067 throughout.

**Two busy channels at once.** 7.0725 with 7.0755 share out 7.074's stations: both decoded in all 11 slots, 9.5 and 10.5 a slot. The same trick tests any second channel without a partner on it.

**A channel 2 to 5 kHz from the LO is heard as well as one at FT8's usual place** (QMX 1_04_010, 20 m, 2026-12-21; [qmx-2026-12-21-dial](../../tools/decode_bench/corpus/qmx-2026-12-21-dial/README.md)). 14.074 was received with the dial on 14.084 and with the dial on 14.074, turn about for 55 minutes.

| What | With the dial on 14.084, against 14.074 |
| --- | --- |
| The same stations' signal | 0.14 ± 0.07 dB better |
| Decodes lost, by `jt9` | 0.7% ± 1.2% |
| Decodes lost, by our decoder | 1.5% ± 1.4% |

So the dial need not be FT8's to hear FT8.

**In the code**

| What | Where |
| --- | --- |
| Setting I/Q at link-up | `qmx_rx_path_tick()`, `components/radio_control/radio_control_qmx.cpp`, called through `radio_control_rx_path_tick()` |
| The link-up sequence (host-tested) | `components/radio_control/include/qmx_iq_link.h` |
| Placing the receive dial and the channels (host-tested) | `qmx_rx_place()`, `components/radio_control/include/qmx_iq_channel.h` |
| The station's plan of channels, FT4 alone included | `station_plan()`, `components/autoseq/include/station_channel.h` |

## The QMX's settings, read at link-up

Once IQ mode is settled at a link-up, the backend reads the radio's bands and settings from its menus, so that the station offers only what this radio has. It reads them with the Menu Manager (**Menu Manager**), one `MM` query at a time. The sequence is a pure state machine in `qmx_menu_read.h`.

### What is read

1. Each column's `Band name (m)`, from column 0 until one reads `0` or the table's columns end (**Menu Manager**).
2. Each band's `Transmit` flag and its four PTT outputs.
3. Each band's `Frequency min.` and `Frequency max.`.
4. System config's **Band version**, **Serial 6 on PTT** and **Band limits**.
5. The radio's settings that the app shows and writes, `RX outside band` among them (**The radio's settings in Radio & bands**).

The sequence is host-tested against the two radios' tables as `tools/qmx_menu_probe/` read them. The backend sends it from the main loop and logs the result on the console: one line for the radio, one for each setting and one for each band.

`OM;` cannot tell a QMX from a QMX+: both answer `OMQC` (1_04_010). Band version can.

### Refusals, timeouts and pauses

- A refused item (`?;`) reads as unknown, and the read goes on.
- A query unanswered in 1 s ends the read. It is logged once, `QMX menus: … unanswered`, and nothing more is read until the link drops.
- Nothing is sent while a transmission, Tune, a sweep or a prime runs. A query in flight then is asked again afterwards.
- A link that drops forgets the settings, so a radio plugged in next is read afresh.

The parser counts `MM` replies and `?;` refusals since boot and never resets either count. A reply is matched to its query by the count moving.

### What the app is given

The settings go to the app in the main board's config reply. Every key is absent until this radio's read has finished.

| Key | What it carries |
| --- | --- |
| `radio_model` | The radio's Band version |
| `radio_bands` | Its bands |
| `radio_band_tx` | Each band's Transmit flag |
| `radio_ptt` | Each band's four PTT outputs |
| `radio_ptt_serial` | Serial 6 on PTT |
| `radio_band_hz` | Each band's range, `min-max` in Hz, with `?` for one not read |
| `radio_rx_outside` | Whether the dial may leave the amateur bands (**What a QMX tunes to**) |
| One key for each setting read, such as `radio_tune_pct` | The setting, as the radio gives it |

The app uses them in three places. Settings › Amplifier checks the PTT outputs against how the amplifier is keyed ([webapp_settings.md](webapp_settings.md), **Settings › Amplifier: the PTT check**). Settings › Radio & bands offers only the radio's bands. Operate's band grid offers only the active ones among them ([webapp_operate.md](webapp_operate.md), **Band and frequency**).

### The bands bound what is offered, not what may transmit

The radio's bands limit what the app offers, and nothing more (maintainer, 2026-11-15). A band whose Transmit is DISABLED in the radio is refused by the radio itself, so the main board adds no transmit block. Which bands transmit stays the operator's choice, made in the radio (**Setting the PTT outputs**).

### Measured

The read is about 100 queries for a QMX+'s 12 bands, and it leaves the radio on the band and mode it was on. On 1_04_010, a shorter read took 0.4 s for a mid-band QMX's 6 bands and 0.9 s for a QMX+'s 12. That read had two fewer queries a band, the two ends of its range, and two fewer for the radio. The read as it is has not been timed.

**In the code**

| What | Where |
| --- | --- |
| The read's sequence (host-tested) | `components/radio_control/include/qmx_menu_read.h` |
| The radio's settings, for the config reply | `radio_control_get_config()`, `components/radio_control/radio_control.cpp` |
| Formatting them as the reply's lines (host-tested) | `radio_config_format()`, `radio_control.cpp` |

## What a QMX tunes to

A QMX told over CAT to tune, with `FA`, goes only where its menus let it, and its answer does not say whether it went. The main board therefore keeps what it read of those menus and predicts whether the radio will tune to a dial, in `radio_config_hears()`.

### What the radio does

This was found on a QMX 60-15m on 1_04_010 (bench, 2026-12-23), over its USB serial port, with each `FA` read back with `FA;` and `BN;`.

**Whether a refused `FA` is answered is not settled.** In this run the radio answered nothing either way. Two other bench records have `?;`: a sweep on 1_04_003 (**QMX SWR Tune over CAT**), and a QMX sent to a band it lacks (**The dial a decode was heard on**). The firmware depends on neither: the sweep reads the frequency back with `FA;`, Listen reads the dial back, and the dial's history records what the radio reports.

**Each band has a range.** It is Band config.'s `Frequency min.` and `Frequency max.`, plain digits in Hz. On that radio the ranges run end to end:

| Band | Range, MHz |
| --- | --- |
| 60 m | 4.0 to 6.0 |
| 40 m | 6.0 to 7.5 |
| 30 m | 7.5 to 10.5 |
| 20 m | 10.5 to 14.5 |
| 17 m | 14.5 to 20.0 |
| 15 m | 20.0 to 24.0 |

A dial inside a range is that band's, as `BN` reports, and is heard through the band-pass filter its column names (`BPF number`). The manual (1_04_003, 8.5) calls the two values the limits of the band definition for a frequency commanded over CAT. The operator may fill a spare column of the table: a broadcast band, say, with Transmit disabled.

**As shipped, it stays in the amateur bands.** That is with System config's `RX outside band` OFF and `Band limits` set to a region, such as `ITU Region 2`. A dial inside an amateur band tunes. A dial inside a range but outside the amateur band is ignored, and the radio stays where it was. The dials tried were 6,500, 7,350, 9,500, 10,000, 14,400 and 22,000 kHz, and 5,400 kHz, which is between 60 m's channels.

**Either setting lets it leave them.** With `RX outside band` ON, or with `Band limits` at `None`, any dial from 4 to 24 MHz tuned, on the band whose range holds it. The manual says `Band limits` stops only transmitting and `RX outside band` only the knob, but over CAT each alone lifts the limit.

**Outside every range it goes somewhere else.** With the settings either way, a dial of 3,500 or 28,074 kHz put the radio on its first band, 60 m, at the frequency it last had there.

With `RX outside band` ON, the radio's knob also tunes without limits and 60 m is not channelled (manual). Transmitting stays bounded by `Band limits`, which the app does not write: `None` lifts the transmit limits too.

### What the main board keeps

The main board keeps each band's range, and one flag made from the two settings: `rx_outside_bands`, which the config reply carries as `radio_rx_outside`. The flag is 1 when either setting lets the dial leave the bands, 0 when both keep it in, and unknown otherwise.

From those, `radio_config_hears()` says whether the radio would tune to a dial. The dial must be inside a range and, when the flag is 0, inside an amateur band. What was not read is not held against a dial.

The answer can be wrong, for two reasons. "An amateur band" there is the station's, not the radio's region table. And the settings are as they were at link-up. Listen, the function's one caller, therefore also reads the dial back ([listen.md](listen.md), **A QMX**). FT8's band changes do not ask: they go to an FT8 frequency of a band the radio has.

**In the code**

| What | Where |
| --- | --- |
| Whether the radio would tune to a dial (host-tested) | `radio_config_hears()`, `components/radio_control/include/radio_control.h` |
| The ranges and the flag | `radio_config_t`, its `rx_outside_bands`, `radio_control.h` |
| The station's amateur bands | `station_band_of_khz()`, `components/station/station.cpp` |

## The radio's identity

The station keeps each radio's bands and amplifier settings in a section of the settings file named for the radio ([main_board.md](main_board.md), **The settings file**). Each radio therefore needs a name that tells it from another, and `radio_identity_tick()` finds one once the radio's settings have been read at link-up.

### A QMX

A QMX is named by the first of these that it gives:

1. **Its answer to `UI;`,** which is sent with `VN;`, the firmware version query. The reply parser takes an answer of 4 to 32 printable characters with no space.
2. **Its model,** from the band table's version (**The QMX's settings, read at link-up**), when there is no answer half a second after the firmware version. A model tells a QMX from a QMX+ but not two of one model apart, and those then share a section.

A QMX and a QMX+ on firmware 1_04_010 each answer `UI;` with 24 hex digits (bench, 2026-12-08). The fall to the model covers a firmware that does not.

### An HL2

An HL2 is named by its MAC address, the one in its discovery reply, as twelve hex digits ([hl2.md](hl2.md)). It is named each time one answers while the HL2 is the station's radio. This has been seen on one HL2 (bench, 2026-12-08); two kept apart is host-tested only.

The console says which name was used, for either radio: `radio is "<identity>" (<source>)`.

### The dial waits for the name

Until a radio is named, the station holds the section last in use, which after a swap is another radio's. A link-up's dial set therefore waits for the name. The wait exists because, on the bench, a QMX swapped in after a QMX+ on 10 m was first sent to 28.074 MHz, a band it does not have (2026-12-08).

A radio whose settings are never read is given five seconds, and then the dial is set from the section in force. When the name changes the section, the dial is set from the new one.

**In the code**

| What | Where |
| --- | --- |
| Naming the radio | `radio_identity_tick()`, `poe_p4/main/radio_identity.cpp` |
| Sending `VN;` and `UI;` | `qmx_query_version()`, `components/radio_control/radio_control_qmx.cpp` |
| The HL2's MAC address | `hl2_transport_mac()`, `poe_p4/main/hl2_transport.cpp` |
| Holding the dial set until the radio is named | `radio_identity_settled()`, `radio_identity.cpp`, asked in `poe_p4/main/main.cpp` |
| Switching the section and setting the dial | `porta_p4_radio_identified()`, `poe_p4/main/porta_host.cpp` |

## Setting the PTT outputs

An amplifier keyed from the QMX's PTT jack needs the radio's PTT outputs set for it on each band. Settings › Amplifier's **Set the radio's PTT outputs** does that by writing the radio's settings with the Menu Manager, as the radio's menu would. The write's sequence is a pure state machine in `qmx_menu_write.h`.

### What is written

On every band whose Transmit is ENABLED, the chosen TX PTT output is set ENABLED and the other three DISABLED, because an RX output would key the amplifier on receive. Serial 6 on PTT is set DISABLED.

**Which bands transmit is the operator's, in the radio** (maintainer, 2026-11-09). The write follows the Transmit flags the read found and changes none. A band the operator transmits on therefore gets the amplifier keyed, 11 m included on a QMX+ that has it enabled. Disabling a band is done in the radio.

### How a cell is written

Only cells that differ are written, because each write lands in the radio's EEPROM. A radio that is already right gets none.

Each cell is its write and a read of it in one send, `MM<path>=<value>;MM<path>;`. The cell is done when an `MM` reply carries the new value. The manual does not say what a write answers, and this holds whether or not the radio echoes it. A `?;`, or no such reply in 1 s, stops the write. What was written stays, and the re-read shows the radio as it is.

After the last cell the backend sends `MU;`, so the radio takes the values at once whatever its **MM Effect** setting says (**Menu Manager**). The radio is then read again, and that read is what Settings shows.

The backend runs the write in the main loop, in place of the read.

### When it is refused, and its progress

The write is refused while anything keys the radio (a transmission, Tune, a sweep or a prime) and before the link-up read has finished. A transmission that starts in the middle of a write pauses it, and the cell in flight is sent again afterwards.

Progress is the config reply's `radio_ptt_write`:

| Value | When |
| --- | --- |
| `writing` | The write is running. |
| `done <cells>` | Every cell was written. |
| `nothing to write` | The radio was already right. |
| `failed at <path>: refused` | The radio answered `?;`. |
| `failed at <path>: not read back` | No reply carried the new value in time. |
| `failed at <path>: radio gone` | The link dropped. |

**In the code**

| What | Where |
| --- | --- |
| The route and the Port A action | `POST /api/radio/ptt`; `PORTA_ACT_RADIO_SET_PTT`, `components/porta_proto/include/porta_proto.h` |
| Refusing the write while the radio is keyed | `porta_host_radio_set_ptt()`, `poe_p4/main/porta_host.cpp` |
| The write's sequence (host-tested) | `components/radio_control/include/qmx_menu_write.h` |

## The radio's settings in Radio & bands

Settings › Radio & bands › **In the radio** shows settings that the radio holds, and writes one when the operator changes it. The station is an interface to the radio's setting (maintainer, 2026-11-15). One enum, `radio_setting_t`, lists them.

### The station never owns them

The main board never stores these settings and never sends one on its own. It also never changes one for the length of a task, such as raising Tune % for a sweep and putting it back. Each write lands in the radio's EEPROM, so a power cut or a dropped link in the middle of such a task would leave the radio changed without the operator knowing.

The settings therefore need no per-radio section in the station's settings: they are always the attached radio's.

### What they are

There are three today:

- **Tune %** (`Protection|Tune %`, `radio_tune_pct`) is the power of the SWR Tune carrier that Tune, the SWR sweep and amplifier priming use (**QMX SWR Tune over CAT**). Its row in Settings is **Tune power (%)**.
- **Max. PA voltage** (`Protection|Max. PA voltage`, `radio_pa_volts`) is the ceiling on the PA's supply, which sets the output power. Its row in Settings is **Max. PA voltage (V)**.
- **RX outside band** (`System config|RX outside band`, `radio_rx_outside_band`) is whether the dial may leave the amateur bands (**What a QMX tunes to**). It has no row in Settings, because the Listen page holds its switch ([listen.md](listen.md), **The page**).

Each is given with its Menu Manager path and its config-reply key. The first two are in the radio's Protection menu.

A setting is a line in each of three tables: the enum, with its config-reply key; on a QMX, its Menu Manager path; and in the app, `RADIO_SETTINGS`, which Settings and the SWR sweep both load. RX outside band is not in the app's table.

Adding a setting is a line in each table, its shape (**The values a setting takes**), and a row in Settings. Neither the sidekick nor Port A changes.

### Reading

A setting is read with the other menus at each link-up, as the radio gives it. One that the radio refuses with `?;`, as a firmware without the item does, is not read. It is absent from the config reply, and its row is not shown.

### Writing

The app sends `POST /api/radio/setting` with `<key>=<value>`, which becomes the `RADIO_SET_SETTING` action on Port A, with that text as its payload. The write is the same one the PTT outputs use (**Setting the PTT outputs**), and the read that follows it is what Settings then shows.

Only a plain number is sent. For a setting that is a switch, only the word `ON` or `OFF` is sent, and anything else is refused as "ON or OFF".

The read-back matches when it reads as the same number, so `40` matches `40.0`, or as the same word.

A value the radio already holds is not written. "Already holds" is judged by the last read, and a change made on the radio's menu since then makes that read stale. So a write with nothing to do reads the radio again, and the app then shows what the radio holds. This came from the bench (2026-12-23): `RX outside band` had been set OFF on the radio, the station was reading ON, and a write of ON did nothing.

### The values a setting takes

**The range is ours: what the radio's own menu editor takes** (maintainer, 2026-11-16). The QMX stores whatever an `MM` write sends. `Tune %` written as 250 was taken without `?;`, read back as 250, and shown as 250 on the radio's Protection menu, whose editor accepts only two digits (1_04_010, 2026-11-16; reported to the QRP Labs list).

So each setting carries the shape its editor takes. The shape is read from the item's description, `MM<path>?;`, whose param is the editor's width, as `tools/qmx_menu_probe/` printed it.

| Setting | Shape | Range |
| --- | --- | --- |
| Tune % | Two whole digits | 0 to 99 |
| Max. PA voltage | Two digits and one decimal | 0 to 99.9 |

The main board refuses anything else before writing, with the range in words, such as "0 to 99". The app refuses it first, in the same words. 99.9 V is the editor's limit, not a safe one.

A value that fits but that the radio refuses fails as `refused`. One that the radio stores differently fails as `not read back`. Either way the re-read shows what the radio holds.

### When a write is refused

A write is refused while anything keys the radio, before the link-up read has finished, while another write runs, and for a setting this radio did not report. Progress is the config reply's `radio_setting_write`, as `radio_ptt_write` is for the PTT outputs.

**In the code**

| What | Where |
| --- | --- |
| The settings, each with its config-reply key | `radio_setting_t`, `components/radio_control/include/radio_control.h` |
| Each setting's Menu Manager path, and its editor's shape | `kQmxSettingPath`, `kQmxSettingShape`, `components/radio_control/include/qmx_menu_read.h` |
| The app's table | `RADIO_SETTINGS`, `webapp/app/radio_settings.js` |
| The Port A action, which came in with Port A v19 | `PORTA_ACT_RADIO_SET_SETTING`, `components/porta_proto/include/porta_proto.h` |
| Refusing a write while the radio is keyed | `porta_host_radio_set_setting()`, `poe_p4/main/porta_host.cpp` |
| A plain number | `qmx_setting_value_ok()`, `components/radio_control/include/qmx_menu_write.h` |
| A value that fits the editor's shape, a switch's `ON` or `OFF` included (host-tested) | `qmx_setting_value_fits()`, `qmx_menu_write.h`; `QmxSettingShape::on_off` |
| The app's refusal (host-tested by `webapp/tests/test_radio_settings.js`) | `radioSettingRefusal()`, `radio_settings.js` |

## TX timing on a QMX

A QMX makes its transmit signal from tone commands sent over CAT, one for each symbol, so the main board decides when every tone goes on the air. This section gives a transmission's timetable, the delay that protects an amplifier, the two ways a transmission reaches a channel off the receive dial, and what differs for a radio that times the tones itself. The constants and the arithmetic are in one header, `tx_timing.h`, which the scheduler (`tx_scheduler.cpp`) shares with the host model that tests it.

### A transmission's timetable

A transmission on a QMX has three steps, timed from the slot boundary:

1. **At the slot boundary: `MD6;`, then `TX;`.** `MD6;` selects Digi, the QMX's mode for digital signals. `TX;` keys PTT and emits no RF, which is verified on the bench (**QMX SWR Tune over CAT**).
2. **Tone *n* goes out at `slot_start + 500 ms + n * symbol`,** for FT8 and FT4 alike. Each tone is one `TA` command, and the first `TA` is the first RF.
3. **After the last tone: `TA0;`, 50 ms, `RX;`.** RF stops before PTT drops.

The first RF comes 0.5 s after PTT for two reasons. It is the gap an amplifier keyed from the QMX's PTT output needs to switch its relay before RF arrives, and it is the start time WSJT-X uses.

An FT8 transmission ends about 13.19 s into its 15 s slot. A cancel sends `RX;` at once.

The wait before the first tone and the wait after the last are both states of the scheduler's 10 ms tick, not sleeps. The `tx_active` flag stays true from `TX;` to `RX;`.

### The minimum TX delay

Because an amplifier needs its switching time after PTT, not after the slot boundary, the first `TA` is never sooner than the minimum TX delay after `TX;` returned, however late the transmission is armed. An amplifier keyed from the QMX's PTT then has its relay switched before RF, and the QMX's SWR protection never sees the switching transient.

The delay is the `tx_min_delay_ms` setting, Settings › Amplifier › **Min TX delay (ms)**. It runs from 0 to 500 ms with a default of 50, and a write outside that range is refused. While the amplifier switch is off, the default is what is used (**The amplifier switch**). The delay is separate from the 0.5 s start, which is the convention.

A transmission that starts late skips the tones whose time has passed. Keyed `slot_ms` into its slot, it skips `(slot_ms + delay − 500) / symbol` tones. The first RF is the later of tone 0's due time and `TX;` plus the delay, and it sounds the tone that is due at that moment. Later tones are anchored to the slot again.

At the default, a reply armed up to 450 ms into the slot loses nothing, and one armed 3 s in loses 15 of FT8's 79 tones. A larger delay trades tones on late starts for relay time.

**The delay is every radio's, by one rule.** A radio is keyed ahead of its first RF by the operator's delay or by what the radio needs for itself, whichever is more. A QMX needs nothing, so the delay is the whole gap. An HL2 needs 60 ms ([hl2.md](hl2.md), **Transmit**).

### A channel above the dial: a far `TA` tone

`TA` takes a tone far from the dial, so a channel above the receive dial needs no retune. The radio does not hold the tone to the 3,200 Hz that its `FW` command reports in Digi mode. A transmission on FT4 beside FT8 therefore goes out at a base tone of FT4's dial minus FT8's dial, plus its audio offset.

This is measured on the air no further from the dial than 7,562.5 Hz (**Measured**, at the end of this section).

It works only above the dial. A `TA` under 10 Hz keys the radio up (CAT manual, `TA`), so a channel below the dial cannot go out this way. 40 m's FT4, which is 26.5 kHz below FT8's dial, retunes instead.

### A channel a far tone cannot reach: a retune

A channel that a far `TA` cannot reach retunes the radio for the transmission, as WSJT-X's *Fake It* does. The scheduler hands the radio two dials: the transmission's, and the receive dial. Where they differ, the QMX backend does three things:

1. It sends `FA` to the transmission's dial, after `MD6;` and just before `TX;`.
2. It uses the audio offset alone as the base tone.
3. It sends `FA` back to the receive dial after `RX;`.

The way back runs on every path that ends a transmission, a cancel and a failed start included. A link-up's sync, which sets the radio's dial and mode, sets the dial again whatever happened.

The retune is not a sync. The dial's history, which labels decodes (**The dial a decode was heard on**), keeps the receive dial, and no band-change priming runs.

While the radio is retuned, the main board gives the retuned dial as the one it wants the radio on. The radio bar's wanted frequency, `want_hz`, reads it. The radio's pushed state is held back while the retune lasts and carries the wanted dial with it, so a retune never reads as **Radio moved** ([webapp_operate.md](webapp_operate.md), **The radio bar**).

### Tune and the amplifier prime retune the same way

Tune and the amplifier prime (**Prime an RF-sensing amplifier on a band change**) send `FA` to the channel's dial before `MD8;`, and back after.

**The way back is `RX;`, `MD6;`, `FA`, in that order,** because the radio refuses `FA` in SWR Tune (**QMX SWR Tune over CAT**). The order holds whichever call ends the carrier: Tune's off, or the `end_tx()` that a cancel and the TX watchdog send. A host test runs this against a fake radio that refuses `FA` as the QMX does.

The prime has not run on a QMX with this retune.

### Why a retune and not split with VFO B

The alternative to a retune is split operation: the radio receives on one of its two tuning memories, VFO A, and transmits on the other, VFO B (`SP1;`, `FB`). It was tried and turned down for three reasons:

- **Split leaves the radio's display wrong.** After `FB<dial>;` `SP0;` `FR0;` `FT0;` the QMX's display kept showing A and B while the radio was on A. Every read back said the radio was on A, and an FT8 CQ sent with B set elsewhere landed on A's frequency.
- **Nothing over CAT redrew the display.** Neither those commands nor `FR1;` then `FR0;` a second later did. One press of the VFO button did.
- **Split takes about six commands a transmission** against the retune's two.

Split landed as precisely as the retune does: 7.048997 MHz, from 91 spots, which are receiving stations' online reports of what they decoded and where. On 1_04_010, unlike the notes of the qmx-panadapter project (**Firmware**), the radio took `FB` with split off, and `FB;` answered `FB…`.

### A radio handed the whole transmission

Some radios make the waveform themselves, and are handed the whole transmission instead of being sent each tone. An HL2 is one ([hl2.md](hl2.md), **Transmit**; **bench checks owed: row [abkw](../roadmap/hl2-support.md#abkw)**). Such a radio's backend has `begin_cpfsk_tx`. After `begin_tx`, the scheduler gives it every tone still to send, the Gaussian pulse's BT, and how long until the first tone is due. The radio times the tones on its sample clock.

Three rules carry over from the QMX:

- **The 0.5 s start is every radio's.** It is not a property of how a radio is keyed.
- **The minimum TX delay holds.** The scheduler tells the radio how long ahead of RF to key, and hands it the transmission its `handover_ms` before that.
- **A late start begins on a whole tone,** because a waveform cannot start inside a symbol.

The tick still walks the tones, sending nothing. At the end it calls `key_up`, waits the same tail as for a QMX, and calls `end_tx`.

What such a radio ends by itself, it reports through `tx_status`, which the tick reads on every pass while transmitting. The scheduler handles it as it handles a trip of the QMX's lock (**SWR protection trips on a QMX**), with one difference: a radio's latch stops the station at the first trip. The operator's next CQ, reply or Tune press clears the latch, through `clear_tx_latch`.

### Measured

**A far `TA` tone, on the air** (20 m, 2026-11-07, QMX 1_04_010, `tools/qmx_tx_probe/`). With the dial at FT8's 14.074 MHz, `TA` 7,500 to 7,562.5 Hz sent an FT4 CQ at 14.0815 MHz, which is FT4's 14.080 plus 1,500 Hz.

| What | Result |
| --- | --- |
| The FT4 CQs, at FT4 receivers | all six decoded |
| Spots of the FT4 CQ | 22, with a median of 14.081498 MHz, from 14.081411 to 14.081624 |
| The FT8 control, at `TA` 1,500 Hz | 14.075490 to 14.075522 MHz |

The outlying spots came from receivers that were off by as much on the control.

**A retune, keyed from a computer** (40 m, 2026-11-08, QMX 1_04_010, `tools/qmx_tx_probe/`). FT4 was aimed at 7.0475 MHz plus 1,500 Hz.

| What | Result |
| --- | --- |
| Where the retuned transmission landed | 7.048995 MHz |
| The radio's answer to each `FA` | about 1 ms |

**What a retune costs receive** (the same day and radio). The dial was moved at an FT4 transmission's times with nothing keyed, once a minute for 12 minutes (`key_qmx.py --no-key`, scored by `score_retune.py`). The run is [qmx-2026-11-08-retune](../../tools/decode_bench/corpus/qmx-2026-11-08-retune/README.md).

| What | Result |
| --- | --- |
| FT8 decodes in the slot after the dial came back | 56.3 a slot |
| FT8 decodes in the slot of the same parity (even or odd) 30 s later | 55.2 a slot |
| The difference, paired by minute | mean +1.1, standard error about 2 |
| The slot the dial left | half as many decodes, which the transmission's deafness already costs |

**A retune, on the air** (2026-11-09, commit `ceecbb6`). Replies to FT4 CQs on 40 m completed and logged FT4 at 7.0475 (NE1CW, KQ4TV). Spots of the station's transmissions read within a few Hz of 7.0475 MHz plus the offset.

**Tune on another channel's dial** (bench, 2026-12-21, QMX 1_04_010, main board `5d43716`, with Tune's 300 ms settle). The radio was receiving on 14.074.

| What | Result |
| --- | --- |
| Two Tunes on FT4's 14.080 | SWR 1.3 to 1.6 |
| One Tune on 14.074 | SWR 1.5 to 1.6 |
| After each Tune | the radio read back 14.074, `MD6` and not transmitting, and decoding went on |

**In the code**

| What | Where |
| --- | --- |
| The scheduler's 10 ms tick | `tx_tick()`, `poe_p4/main/tx_scheduler.cpp` |
| The start and the tail, as constants | `kTxToneLeadMs`, `kTxKeyUpTailMs`, `components/radio_control/include/tx_timing.h` |
| The host model that shares the header | `tests/tx_e2e/tx_state_machine.cpp` |
| Tones skipped on a late start | `tx_skip_tones()`, `tx_timing.h` |
| The one rule for every radio's delay | `tx_key_to_rf_ms()`, `tx_start_to_rf_ms()`, `tx_timing.h`, host-tested in `tests/tx_e2e` |
| What a radio needs for itself | `key_to_rf_ms`, `components/radio_control/include/radio_control.h` |
| A far tone or a retune | `tx_plan()`, `tx_timing.h`, host-tested |
| The two dials handed to the radio | `radio_control_begin_tx()`, `components/radio_control/radio_control.cpp` |
| The QMX's retune, and its way back | `qmx_begin_tx()`, `qmx_end_tx()`, `components/radio_control/radio_control_qmx.cpp` |
| The retuned dial, while it lasts | `radio_control_tx_retuned_hz()`, `radio_control.cpp` |
| Tune's retune | `qmx_set_tune()`, `radio_control_qmx.cpp`; `radio_control_set_tune()`, `radio_control.cpp` |
| The test against a fake radio that refuses `FA` | `host_test_radio_control_qmx`, from `host_mock/test_radio_control_qmx.cpp` |
| The 0.5 s start for every radio | `radio_control_tone_lead_ms()`, `radio_control.cpp` |
| A late start on a whole tone | `tx_skip_tones_whole()`, `tx_timing.h` |
| The backend's `begin_cpfsk_tx`, `key_up`, `tx_status` and `clear_tx_latch` | `components/radio_control/include/radio_control_backend.h` |
| The on-air probe and its scorer | `tools/qmx_tx_probe/` |

## The amplifier switch

One switch says whether an amplifier is in use: the station's `amp` setting, Settings › Amplifier, **Amplifier** On or Off, off by default (maintainer, 2026-11-11). It covers everything the station does for an amplifier, the prime's carrier on a band change included.

**Off, the amplifier settings are kept but not in force.** The main board reads them only through three functions: `station_tx_min_delay_ms()`, `station_amp_swr_guard()` and `station_amp_prime_on_band_change()`. With `amp` off they answer the default delay, no, and no, whatever is saved. So Off needs no setting changed back, and On brings the saved values back. All three are in `components/station/station.cpp`, host-tested by `host_test_station`.

**Off changes nothing on the air but the two options and the delay.** The QMX's PTT outputs key whatever is wired to them, whichever way the switch is set.

The PTT check and **Set the radio's PTT outputs** (`amp_ptt`) belong to the web app, which shows them only while the switch is On ([webapp_settings.md](webapp_settings.md), **Settings › Amplifier: the PTT check**). The main board does not refuse the write with the switch off, because the write changes the radio's menu, not what the station does.

## Prime an RF-sensing amplifier on a band change

A prime is a short low-power carrier that puts an RF-sensing amplifier on a transmission's band before the transmission. The state machine that runs it is one component, `components/amp_band_prime`.

The prime is the station's `amp_prime_on_band_change` setting, Settings › Amplifier › **Prime RF-sensing amp on band change**. It is off by default, and in force only while the amplifier switch is on (**The amplifier switch**).

### Which band the amplifier is on

**An RF-sensing amplifier is on the band of the last RF, so the prime follows each transmission's band, and the station may transmit on as many bands as it listens to** (maintainer, 2026-12-18).

The main board keeps the band the amplifier was last put on. Every transmission, Tune and prime sets it to its band. A sweep leaves the amplifier on whichever band its last point sensed, so a sweep sets it to none, and whatever comes next primes. A transmission due on a band other than the kept one is primed first.

### The pulse

The prime puts the radio's Tune carrier on (**Tune is one operation**), gives the amplifier 500 ms of RF, and takes the carrier off. The carrier is on the dial of the transmission it is for, or with none queued, on the dial of the band's first channel.

The pulse is keyed at one of three moments, each described in a subsection below: ahead of the transmission, in the quiet end of the slot before it; before the transmission, in the same slot; or on a settings write.

The carrier is whatever the radio's Tune is.

**On a QMX,** the mode and the channel's dial are set, then `MD8;` is sent. The pulse ends by Tune's way back to the receive dial (**Tune and the amplifier prime retune the same way**). The QMX's SWR Tune uses the radio's configured Tune %.

**On an HL2,** the carrier is the HL2's, at the Transmit power setting and no more than 0.1 W. That is a level for the prime alone, lower than Tune's 0.5 W ([hl2.md](hl2.md), **Transmit**, Tune). The carrier is keyed ahead of its RF as a message is (**The minimum TX delay**).

The pulse is held longer by that lead, so the amplifier has its full pulse of RF on either radio. The lead is 0 for a QMX, whose Tune mode keys and sequences itself.

An HL2's stream makes a band change at its next packet, which comes after the main loop has asked for the prime. The first ask therefore finds the radio off the dial: the backend answers `ESP_ERR_NOT_FINISHED` and keys nothing. The prime asks again on each tick, for a second at most (`kBandChangeWaitMs`).

### Primed ahead, in the slot's quiet end

The prime runs ahead of the transmission whenever the transmission is known early enough (maintainer, 2026-12-18). As soon as the armed entry, the head of the queue, is on another band, the prime waits for the quiet end of the 15 s slot. A CQ, a queued call and the next QSO after an RR73 are all known that early.

The quiet end has two edges:

- **It opens 13.7 s into the slot,** when every FT8 and FT4 signal of the slot is over. The last one ends 13.14 s in when it is exactly on time (DT 0), so this allows a signal 0.5 s late (DT +0.5).
- **It closes at the last moment the lead and the pulse are off 100 ms before the boundary.** With an HL2's lead of 120 ms that is 14.28 s.

The longest lead, a Min TX delay of 500 ms, still fits.

The prime is keyed there because a carrier anywhere else in the slot has two costs. A keyed HL2 is deaf on every band, and a carrier in mid-slot lands on stations that are transmitting. At the slot's end neither costs anything, and the transmission goes out on time.

### Primed before the transmission, in its slot

An entry that comes too late for the quiet end is primed in the slot it transmits in. The usual case is a reply to a station just heard on another band, which is decided from the slot that ended.

The transmission waits out the pulse, then waits for the radio to be settled, and starts late in the same slot with its first tones dropped. FT4 does this as FT8 does (maintainer, 2026-12-18). The tones dropped follow the late-start rule (**The minimum TX delay**).

**Settled means the HL2's low-pass filter is back.** A prime on the lower of two bands moves the low-pass, holds it 200 ms after the carrier, and puts the receive one back ([hl2.md](hl2.md), **Safety**, 12). A transmission handed over before that never keyed: on the bench (2026-12-18) the radio refused with "its low-pass was not in line in time", and the CQ was re-armed for its next slot. Waiting costs about a quarter second more.

The TX trigger also waits for the previous slot's decode, which with four channels lands past the boundary. A CQ called 0.5 s into a slot on 40 m beside 20 m dropped 12 FT8 tones, the first sync array and 5 symbols of the message, and was sent whole after them (bench, 2026-12-18).

A station that copies the transmission at -15 dB or better decodes a late FT4 reply as it would one on time. Near the decoder's floor a late start costs some decodes (**Measured**, at the end of this section). Waiting a slot instead would cost 15 s every time.

### Primed on a settings write

A settings write that changes the one band the station transmits on primes that band once the radio has followed the write. The amplifier is then ready before anything is queued.

This applies to a write of `channels` or `rx_only_bands` that leaves exactly one band both listened to and not receive only.

### When the prime never keys

The prime never keys by itself at boot, at a reconnect, on a change of channels within the band, or on a pushed radio state. It keys only for a transmission that is wanted, or when the one band the station transmits on changes.

**A band set while the radio was away** is primed ahead of its first transmission, or before it. That covers a band set at boot, and one changed with CAT down, when the band change cannot move the QMX and so does not prime. The case was found on 2026-11-09: 40 m was set during a QMX power cycle and never primed, and the first 40 m transmission tripped the SWR protection at tone 2.

A trip's log line names the dial, the band last primed, and the seconds since the previous transmission. A trip with no band change behind it can therefore be told apart.

### The state machine and its guards

The component owns a bounded state machine. It is handed the carrier as two calls, on and off, so it holds nothing that belongs to any one radio.

- **While a request is pending or keyed, five things stay out:** a normal transmission, manual Tune, a sweep, another sync and the SWR-lock probe. A transmission due then waits (**Primed before the transmission, in its slot**).
- **A carrier the radio refused is still followed by the carrier off.**
- **A main-loop tick delayed by more than a second while keyed aborts the pulse.**
- **The TX watchdog times the pulse as a Tune key** (**The TX watchdog**).
- **If the loop stops altogether, the radio is the last resort.** The QMX's CAT timeout de-keys it, as for an SWR sweep. An HL2 unkeys by itself when its samples stop ([hl2.md](hl2.md), **Safety**, 5).

The prime is an opt-in transmission, not an FT8 message.

### Measured

**On a QMX** (bench, 2026-10-26, QMX 1_04_003 at Tune 25% with a Micro PA100+ amplifier, local image `cd17cd0-dirty`). Four band changes were tried: 20 to 40 m, 40 to 10 m, 10 to 80 m and 80 to 20 m. Each selected the amplifier's new filter during the pulse, did not show the QMX's protection lock, and returned to Digi receive. A queued CQ waited for the pulse and then transmitted normally.

**On an HL2, with a Micro PA100+.** The amplifier senses the HL2's prime.

| When | Setup | Result |
| --- | --- | --- |
| On a settings write | bench, 2026-12-18, main board `c4a97a1`, Transmit power 3 W | 20 m to 40 m selected the amplifier's 40 m filter |
| Before a transmission | bench, 2026-12-21, main board `5d43716` | an FT4 CQ on 20 m after a QSO on 40 m switched the amplifier to 20 m, then went out with its first 15 tones dropped |
| Ahead, in the slot's quiet end | | has not run on an HL2 |

**What a late start costs FT4** (`tools/decode_bench/score_ft4_late.py`, 2026-12-18). The table is the share of tries decoded by jt9 at its deepest (`-d 3`), on ft8_lib's FT4 waveform with the first tones zeroed, in white noise, 100 tries a cell. The SNR is jt9's for the same message on time.

| SNR on time | on time | 6 tones lost | 11 | 16 | 22 | 33 |
| --- | --- | --- | --- | --- | --- | --- |
| -14.6 | 100% | 98% | 95% | 100% | 98% | 97% |
| -15.6 | 100% | 96% | 96% | 93% | 96% | 88% |
| -16.5 | 98% | 90% | 87% | 91% | 83% | 63% |
| -17.5 | 84% | 69% | 62% | 62% | 61% | 22% |

No fading or other signals were in the test.

**In the code**

| What | Where |
| --- | --- |
| The state machine, host-tested by `host_test_amp_band_prime` | `components/amp_band_prime` |
| The carrier as two calls | `amp_band_prime_io_t`, `components/amp_band_prime/include/amp_band_prime.h` |
| The band the amplifier was last put on | `s_primed_band`, `poe_p4/main/porta_host.cpp` |
| A transmission or Tune recording its band | `porta_p4_amp_rf_on()`, `porta_host.cpp` |
| Whether a transmission must prime first | `amp_band_prime_needed()`, `components/amp_band_prime/amp_band_prime.cpp`, host-tested |
| The carrier on, on the transmission's dial | `prime_carrier_on()`, `porta_host.cpp` |
| The dial with nothing queued | `band_channel_hz()`, `porta_host.cpp` |
| How much longer the pulse is held | `tune_start_to_rf_ms()`, `components/radio_control/include/tx_timing.h` |
| Asking again while the radio changes band | `kBandChangeWaitMs`, `amp_band_prime.cpp` |
| Priming ahead | `porta_p4_amp_prime_ahead()`, `porta_host.cpp`, called from `check_slot_boundary()`, `poe_p4/main/tx_scheduler.cpp` |
| The quiet end's window | `amp_band_prime_quiet()`, `amp_band_prime.cpp`, host-tested |
| Priming before the transmission | `porta_p4_amp_prime_before_tx()`, `porta_host.cpp`, called from the TX trigger |
| Whether the radio is settled | `radio_control_tx_settled()`, `radio_control.cpp` |
| The one band the station transmits on | `station_tx_band()`, `components/station/station.cpp` |

## SWR protection trips on a QMX

The main board reads the radio's SWR-protection lock (**The SWR-protection latch**) and handles a trip itself. A trip then costs one slot, not every slot until someone presses a button on the radio. The policy is one header-only component, `components/swr_trip`, which is host-tested. The radio side is `radio_swr_lock_t`, and the sequencing is in the scheduler.

### The setting

The handling is the station's `amp_swr_guard` setting, off by default and in force only while the amplifier switch is on (**The amplifier switch**). It sits in Settings › Amplifier beside the minimum TX delay, which is the other half of running an amplifier from the QMX's PTT.

Off, the main board never sends `SR;` and a trip goes unseen. Turning the setting off in mid-run drops the stopped state, and leaves the radio's lock as it is.

### The firmware it needs, and the probe at connect

The handling needs the `SR` command, which is in QMX 1_04_004 and later. Which firmware is tested, and which the panadapter project reports working over CAT, is in **Firmware**.

At each link-up, while idle, the main board probes for `SR`:

1. It sends `SR;` and waits a second for a reply, up to five times (`kSrProbeTries`).
2. A reply of `SR0;` turns the handling on for the connection.
3. A reply of `SR1;` means the radio was locked before the station keyed. The handling starts in the stopped state (**Stop on a repeat**).
4. No `SR0;` or `SR1;` reply to any of the tries turns the handling off for that connection, and the log says why. The parser ignores the `?;` that a refusal sends.

The probe asks more than once because a QMX on 1_04_010 that is switched off and on while the main board stays up leaves the first `SR;` unanswered and answers the second (bench, 2026-11-14). Why is not known. The `Q9;` read-back beside it, asked once, goes unanswered the same way, though the radio is in IQ mode and decodes.

**A new connection starts clean, whichever way the probe goes.** A radio switched off and on has no lock set. A stop that outlived the connection with the probe unanswered could be cleared by nothing but a restart of the main board, which is what happened on 2026-11-14.

### Detecting a trip

While the radio is keyed, the TX HUD's meter poll runs every 500 ms, and with the handling on it is `PC;SW;SR;`. The scheduler's tick reads the latest `SR` reply every 10 ms. The reply to one poll is read on the next, so a trip is seen up to a poll after it happens.

A trip caused by a band change comes on the first RF of the transmission, at its first tone.

### A tripped transmission

A tripped transmission ends at once, with `RX;`. It is handled like a TX cancel ([autoseq.md](autoseq.md), **The slot cycle**): it is not counted, no try is charged, and the entry is re-armed for its next slot. As with a cancel, the RX/TX log line and an RR73 or 73 ADIF record were written when the transmission started.

After `RX;` the main board sends `SR0;SR;` to clear the lock and read it back, and logs if the lock is still set.

The web app's radio bar reads SWR protection tripped for the rest of that slot. It learns this through the TX HUD event's `aborted` and `reason` fields, so a trip adds nothing to Port A.

### Stop on a repeat

A band change through an amplifier trips once and then transmits. An antenna fault trips every time. Counting trips in a row tells the two apart.

A clean transmission resets the count. A second tripped transmission in a row leaves the lock set and stops the station:

- The main board ends the CQ and cancels every QSO, as a band change does.
- It skips each later slot, logging `skipped, not counted: SWR protection`.
- The stop ends when the operator calls CQ, replies or presses Tune, any of which sends `SR0;` first, or when the radio reconnects.

The operator's tap ends the main board's stop even on a connection where `SR;` went unanswered, when the radio has no lock the main board can clear.

A skipped slot shows in the debug log. In the web app it shows as Not keyed, through the TX HUD's `nk` flag ([webapp_operate.md](webapp_operate.md), **The radio bar**).

### The start that ends a stop

Ending a stop is the operator's decision, so two things keep a tap from ending one by accident. This is station policy (maintainer, 2026-12-25). It was decided after a reply, tapped as an HL2's latch stopped the station, keyed into the fault 30 s later.

1. **For 5 s after a transmission's trip stops the station, Call CQ and a reply are refused** (`kSwrStopHoldMs`). The refusal reads "Just stopped (SWR protection): check the antenna, then try again", and the stop stands. A tap already on its way, or made before a page showed the stop, clears nothing.
2. **After that, the page asks before the first Call CQ or reply** ([webapp_operate.md](webapp_operate.md), **The radio bar**).

The hold has two exceptions. Tune is not refused, because Tune is how the antenna is checked, and it ends itself on high SWR (**Tune**, later in this section). A lock found set at link-up starts no hold, because no tap races it.

### Tune

Tune ends on a trip and shows it the same way as a transmission. It never clears the lock itself; the next Tune press does. A lock left set by a Tune trip is met by the next transmission as a first trip.

**The main board ends Tune on high SWR itself,** because the radio's protection did not (**The SWR-protection latch**). The rule:

- **Tune ends above SWR 3.0** (`kSwrTuneLimit`), on one reading of the `SW;` that the TX HUD's poll asks for while Tune runs.
- **No reading is asked for in Tune's first 300 ms,** so none taken then can end it, and Tune ends within about a second of the press.
- **It applies whatever `amp_swr_guard` is set to,** and on a radio with no `SR`.
- **It is not counted as a trip.**

The limit is the QMX's SWR threshold at its default. The radio's setting is not read, since its `MM` reply has never been seen, and a fixed limit needs no setting of the station's.

One reading is enough because SWR Tune's readings stray by 0.3 at most (**QMX SWR Tune over CAT**).

Tune does not end on a reading taken at once, because a reading asked for as Tune keyed says nothing of the antenna. A QMX answered 0.0 W and SWR 8.25 on a good antenna, and Tune ended on it (bench, 2026-12-21, QMX 1_04_010).

The TX HUD reports the stop for 5 s: `aborted`, with a reason such as `Tune: SWR 9.98 over 3.0`. The radio bar reads **Tune stopped: high SWR** ([webapp_operate.md](webapp_operate.md), **The radio bar**).

### What this does not change, and why not

**The SWR sweep is not affected** by any of this handling (**The SWR sweep on the main board**).

**Why not set Protection reset to TX->RX over `MM`:** the write persists in the radio's EEPROM and changes the radio for every use. TX->RX also clears a real fault after every transmission, silently. Clearing the lock from the main board lets a second trip stop the station.

**In the code**

| What | Where |
| --- | --- |
| The policy: the count, the stop and the hold | `components/swr_trip/include/swr_trip.h`, host-tested |
| The radio's lock | `radio_swr_lock_t`, `components/radio_control/include/radio_control.h` |
| The sequencing | `poe_p4/main/tx_scheduler.cpp` |
| The probe's tries | `kSrProbeTries`, `tx_scheduler.cpp` |
| Reading the latest `SR` reply | `tx_tick()`, `tx_scheduler.cpp` |
| The operator's start, which clears the lock | `tx_scheduler_swr_operator_start()`, `tx_scheduler.cpp` |
| The hold after a stop | `kSwrStopHoldMs`, `swr_trip_start_held()`, `swr_trip.h`, host-tested |
| The hold's refusal | `tx_scheduler_swr_hold_refusal()`, `tx_scheduler.cpp` |
| Tune's SWR limit | `kSwrTuneLimit`, `swr_tune_over()`, `swr_trip.h`, host-tested |
| Tune's settle time | `swr_tune_settled()`, `swr_trip.h` |
| The TX HUD's poll, and ending Tune | `porta_p4_tx_hud_tick()`, `poe_p4/main/porta_host.cpp` |

## The TX watchdog

Tries bound how many times each message of a QSO, and a CQ, goes out ([autoseq.md](autoseq.md), **Tries**). The TX watchdog bounds what tries cannot: a radio whose key is never let go, and a QSO that keeps transmitting. Its policy is a header-only component, `components/tx_watchdog`, which the host tests run.

### A key held past its cap

The radio-control layer records what keyed the radio and when. Three things key it:

- a message, from the start of its transmission to the end;
- Tune, from its carrier going on to its stop;
- the amplifier prime's pulse, which is the same carrier as Tune and is timed as Tune.

A message's cap is one FT8 slot, 15 s. An FT8 message's tones last 12.64 s and an FT4 message's 5 s. Tune's cap is 30 s, which is time for an antenna tuner to match.

The main board's transmit scheduler checks the key against its cap on every pass, before it does anything else. Three choices keep the check sound when something else has gone wrong:

- **The clock is one that nobody sets.** The time is `esp_timer`'s, which a clock set from the phone does not move.
- **The key is recorded before the radio is told.** A key the radio refused is therefore timed until its caller sends the stop.
- **The station's state is not consulted.** The point is to catch a key that the state has lost track of.

### The stop

The watchdog stops a held key through the station's one stop control, `porta_host_tx_cancel()`. That control cancels the scheduler's transmission, turns Tune off, and cancels an amplifier prime and an SWR sweep.

What else stops depends on what was keyed:

- **A message.** A message held past its cap means nothing would have keyed it down. The station therefore stops as it does on a second SWR trip in a row (**SWR protection trips on a QMX**): the CQ ends and every QSO is cancelled, which parks it, set aside for a late message to revive.
- **Tune.** Tune just ends.

The watchdog also sends the radio the end of a transmission, `radio_control_end_tx()`. That call ends the timing as well, so a radio that went away while keyed is not stopped again on every pass.

The log says what was keyed and for how long. The radio bar reads **TX aborted · keyed too long** for the rest of the slot. The text reaches it through the TX HUD event's `aborted` and `reason` fields, as an SWR trip's does.

### A QSO makes at most 40 transmissions

The cap (`kTxWatchdogQsoTransmissions`) counts every transmission a QSO makes over its life. Every step and every reactivation is counted, and the count never starts over.

Tries alone do not bound a QSO. They start over at each step, and a parked QSO revived by a late message gets fresh ones. A station that keeps missing the station's RR73 and resending its report would therefore be answered without end.

At the cap the QSO ends outright. It is not parked, so nothing from that station revives it.

For scale, a QSO at the default tries sends at most 17 transmissions, and the cap is 20 minutes of transmitting in every other slot. A CQ is bounded by its tries and is not counted.

### Not covered

- **The SWR sweep.** It keys the radio through a separate set of operations, and its run bounds its key (**The SWR sweep on the main board**).
- **A radio whose transmit bypasses the radio-control layer.** Such a radio would have to record its key there to be watched. The HL2's transmission goes through `radio_control_begin_tx()`, as a QMX's does, so it is watched.

**In the code**

| What | Where |
| --- | --- |
| The policy: the two key caps and the QSO cap | `components/tx_watchdog/include/tx_watchdog.h`; `kTxWatchdogMessageMs`, `kTxWatchdogTuneMs`, `kTxWatchdogQsoTransmissions` |
| The policy's host test | `host_mock/test_tx_watchdog.cpp` |
| What keyed the radio, and since when | `radio_control_keyed()`, `components/radio_control/radio_control.cpp` |
| A message's key | `radio_control_begin_tx()` to `radio_control_end_tx()`, `radio_control.cpp` |
| Tune's key, and the prime's | `radio_control_set_tune()` and `radio_control_set_prime()`, on to off, `radio_control.cpp` |
| The check, first on every pass | `tx_watchdog_tick()`, called by `tx_scheduler_tick()`, `poe_p4/main/tx_scheduler.cpp` |
| The stop control | `porta_host_tx_cancel()`, `poe_p4/main/porta_host.cpp`; it calls `tx_scheduler_cancel()` |
| A QSO's count of transmissions | `QsoContext::tx_total`, `components/autoseq/include/autoseq.h`; counted in `autoseq_tick()`, `components/autoseq/autoseq.cpp` |
| The sweep's key, which is not watched | `radio_control_swr_io()`, `radio_control.cpp` |

## QMX SWR Tune over CAT

The QMX has an SWR Tune mode that keys a reduced carrier and reports the SWR it measures. One CAT command, `MD8;`, enters it. Operate's Tune, the amplifier prime and the SWR sweep (**The SWR sweep on the main board**) are all built on that mode. This section records what the bench showed about the mode and about the CAT commands around it: the SWR-protection latch, the Menu Manager, and which firmware has been tested.

Unless a paragraph says otherwise, the measurements are from a QMX on firmware 1_04_003, taken with a probe script on 2026-09-30.

### Entering SWR Tune

`MD8;` enters SWR Tune and keys the radio by itself: `KD;` and `TQ;` read `1`, and `MD;` then reads `3`. While the radio is keyed, `SW;` returns the SWR in hundredths. In receive, `SW;` returns an empty reply.

No `TX;` is needed, and a plain `TX;` does not measure. After a plain `TX;`, `KD;` stays `0` and `SW;` returns noisy, meaningless values.

### Operate's manual Tune

On a QMX, the Tune button on Operate drives SWR Tune. Start sets the channel's dial and sends `MD8;`. Stop takes the way back to Digi mode and the receive dial (**Tune and the amplifier prime retune the same way**).

The carrier therefore uses the Tune % configured in the QMX. The amplifier prime's pulse is this same Tune (**Prime an RF-sensing amplifier on a band change**), and the SWR sweep uses the same mode through a separate set of commands.

Bench-verified on 2026-10-26 on a QMX at 1_04_003, with the local build `cd17cd0-dirty`: 25% produced the reduced Tune carrier and a stable SWR, 10% produced lower power, and Stop returned the radio to Digi receive with decoding resumed.

### `TX;` keys PTT without RF

`TX;` asserts PTT and emits no RF. The first `TA` command, which sets a tone, is what puts RF on the air. `TA0;` keys down, and `RX;` releases PTT.

This was bench-verified with a Micro PA100+ amplifier keyed from the QMX's grounded PTT output. After `TX;` the amplifier's relay clicks, and the QMX and the PA100+ both read about 0 W. RF appears on the first `TA`.

With a gap between `TX;` and the first `TA`, the QMX does not trip its SWR protection on the relay's switching transient. That gap is what the main board's transmit timing leaves (**TX timing on a QMX**).

The behaviour was found by test, and the CAT manual for 1_04_004 says the same: "The first TA command does key-down". The manual's PDF text extracts with macOS PDFKit (`PDFDocument(url:).string`, a few lines of Swift).

### The frequency is taken when SWR Tune is entered

`FA` sent while keyed is refused with `?;`, and `MD8;` sent while already in SWR Tune keeps the old frequency. A sweep therefore leaves and re-enters the mode for every point:

1. `RX;`
2. `MD6;`
3. `FA<hz>;`
4. `MD8;`
5. Read `SW;`.

After the last point the sequence is `RX;`, `MD6;` and the original `FA`.

### Timing

Setters return nothing, and the next query answers within a few milliseconds, so the radio's latency is small.

| What | Result |
| --- | --- |
| First read after a 300 ms discard following `MD8;` | steady |
| Readings that stray | one in about 20, by 0.1 to 0.3 |
| What absorbs the stray reading | the median of three reads, 50 ms apart |
| Keyed time for one point | about 0.7 s |
| A sweep of 15 points | 11 s |

### The reading depends on the Tune %

The same dummy load on 20 m read differently at each Tune %:

| Tune % | SWR read |
| --- | --- |
| 50% | 1.14 to 1.15 |
| 25% | 1.19 to 1.22 |
| 10% | 1.28 to 1.32 |

At 10% the noise hides the small rise across the band. So 25% is the floor, and a curve must be labelled with its Tune %. The real antenna at 25% read a smooth 1.37 to 1.43 across 20 m, lowest at 14.175 to 14.200 MHz.

### `FA` is limited to the radio's configured bands

A sweep from 6 to 17 MHz in 200 kHz steps was refused with `?;` everywhere except inside 40 m (7.000 and 7.200 MHz) and 20 m (14.000 and 14.200 MHz). The points just outside, 6.8, 7.4, 13.8 and 14.4 MHz, were refused. A CAT sweep is therefore bounded by the radio's band table, not by micro-FT8.

The plot of the QMX's built-in terminal sweep spans 6 to 17 MHz by some other path. That is unexplained.

### What 1_04_003 lacks, and its CAT timeout

The bench found three commands missing or limited:

- `SR;`, which reads the SWR-protection lock, returns `?;`. A later firmware has it (**The SWR-protection latch**).
- `MD0;` is not a mode.
- `PC;` is get-only.

The CAT timeout is on (`QB1;`) and set to 120 s (`QC120;`). A sweep's polling keeps it alive.

### Firmware

**1_04_010 is the newest firmware tested here.** On the bench on 2026-11-02, the SWR-protection trip handling (**SWR protection trips on a QMX**) and an SWR sweep both passed on it. It is QRP Labs' newest Stable release. Versions 1_04_011 to 1_04_015 are betas.

The QMX panadapter project (`SteffenLav/qmx-panadapter`, watched in [maintainer/upstream.md](../maintainer/upstream.md)) warns off QMX firmware **1.04.011** (2026-09-19). One operator reports no transmit output when the radio is keyed over CAT, and others report the radio's SWR Tune screen freezing. The project reports 1.04.010 as fine, which matches the bench here.

The report on 1.04.011 is second-hand and not verified here. The sweep is built on exactly that mode, though, so check a sweep on any firmware newer than 1_04_010 before trusting it.

QRP Labs' changelog for 1_04_015 (beta, 2026-09-24) fixes "SWR Tune showing SWR but was not outputting RF". Whether that is the same fault is untested.

### The SWR-protection latch

The QMX protects its output stage from a bad antenna match, and once the protection trips it stays locked until something clears it. The facts here come from the QMX operating manual and the CAT manual for 1_04_004. Reading, tripping and clearing the lock over `SR;` was bench-verified on 2026-11-02 on 1_04_010.

**The trip.** The radio samples SWR every 1 ms. Above the Protection menu's **SWR threshold**, which defaults to 3, it stops transmitting and shows `S` beside the frequency. It does not check below 0.5 W.

**The reset.** The lock stays until the Protection menu's **Protection reset** setting clears it. The options date from 1_03_000:

| Protection reset | What clears the lock |
| --- | --- |
| None | a power cycle, or a visit to the menu |
| Button | the next press of any button |
| Timer | a set time after the next change from transmit to receive |
| TX->RX | the next change from transmit to receive |

**Over CAT.** From 1_04_004, `SR;` reads the lock, and `SR1;` means locked. `SR` with any digit, such as `SR0;`, clears it.

**In Tune.** The manual says protection is off while the radio's SWR tools run. On 1_04_010, Tune with the antenna off was not stopped: it ran past a second at SWR 9.98, as shown on the app and on the radio's display. Either protection is bypassed in Tune, or Tune's power is under that floor; the two were not separated. The main board therefore ends Tune itself on high SWR (**SWR protection trips on a QMX**).

**The panadapter's workaround.** The panadapter clears the lock with `TX;`, 150 ms, `RX;` after a burst that read over 4.0. `SR` makes that unnecessary.

**With an RF-sensing amplifier.** Through one, such as a PA100+, the first RF on a new band can trip the lock (operator, 2026-10-23).

### Menu Manager

The Menu Manager is a set of CAT commands that reach every item of the QMX's configuration menus (CAT manual, 1_04_004).

| Command | What it does |
| --- | --- |
| `MM<path>;` | reads an item |
| `MM<path>=<value>;` | writes it |
| `MM<path>?;` | describes it: type, list type and name |
| `ML<n>;` | lists a list item's allowed values, using the list type that `?` gave |
| `MU;` | makes pending writes take effect |

A path is menu names, or their zero-based indexes, joined by `|`, such as `MMProtection|Tune %;`. A name that is itself a number is reachable only by its index.

**A write is stored in EEPROM**, unlike the two-letter commands. It takes effect at once only when System config › CAT config › **MM Effect** is Immediate. Set to On demand, a write waits for a menu visit or `MU;`. A writer therefore sends `MU;` after its writes and depends on neither setting.

**Reading the menus over CAT leaves the radio where it was.** A read of every Band config. cell and every System config item took 18 s in all and left `IF;` unchanged (QMX 1_04_010, 2026-11-09, `tools/qmx_menu_probe/`). `MM` reads an item by its path and does not walk the menus. The panadapter project reports that leaving the Band config. menus drops the radio on 160 m; that was its v1.16.10, which walked the menus, so the report does not apply to `MM`.

The rest of this subsection is what that read found.

**Band config. is a table of 16 columns, one per band.** A cell is read with a subscript: `MMBand config.|Transmit[1];` answers `MMENABLED;`. Columns hold the bands in order from 0, and a QMX 60–15 m filled columns 0 to 5. Rows are read by name:

| Row | Value |
| --- | --- |
| `Band name (m)` | a number; `0` in a column with no band |
| `Frequency min.`/`center`/`max.` | Hz |
| `Transmit` | `DISABLED` or `ENABLED` |
| `TX PTT +5V`, `TX PTT grounded`, `RX PTT +5V`, `RX PTT grounded` | the four PTT outputs, each `DISABLED` or `ENABLED` |

**The PTT jack is keyed per band.** A Micro PA100+ keyed from the jack takes `TX PTT grounded` alone ENABLED on each band it is used on (operator, 2026-11-09). **System config|GPS & Ser. ports|Serial 6 on PTT** makes the jack a serial port instead, so keying an amplifier from it needs that item `DISABLED`.

**Protection** (QMX 60-15m, 1_04_010, 2026-11-15) holds these items:

- `Max. PA voltage`, which read `11.5`, a decimal;
- `SWR protection`, `SWR threshold`, `Protection reset`, `SWR timeout` and `SWR warn style`;
- `Tune %`, which read `25`, a byte;
- `GPS protection`;
- `Supply voltage`, which is OFF, Warn or Prevent TX, with its `Min voltage` and `Max voltage`.

A read reports only the item's value. It does not report a byte's limits or a decimal's number of places.

**A radio's model and band set are System config › Band version**: `QMX 60-15m`, `QMX 80-20m`, `QMX 20-10m` or `QMX+ 160-6m`. A QMX+ 160–6 m (2026-11-09) filled columns 0 to 11. They included 11 m (CB) with Transmit ENABLED, and every PTT output was DISABLED.

### Terminal display codes

The radio appends terminal display codes after some replies. A parser must strip them and read a reply by pattern, as the station's does (**CAT replies**).

**In the code**

| What | Where |
| --- | --- |
| The probe that took the 2026-09-30 measurements | `tools/qmx_swr_probe.py` |
| The bench prototype of the sweep | `tools/qmx_swr_sweep.py` |
| The bench prototype of the sweep's plot | `tools/qmx_swr_plot.py` |
| The probe that read the menus | `tools/qmx_menu_probe/` |

## The radio pushes its state (`AI2;`)

With `AI2;` set, the QMX sends its status reply, `IF;`, without being asked whenever its state changes. The dial's history (**The dial a decode was heard on**) and the radio bar are fed by those pushes; how the main board uses them is in [webapp_operate.md](webapp_operate.md), **The radio bar**. What follows was bench-verified on 2026-10-24 on a QMX at 1_04_003.

`AI2;` is accepted, and `AI;` reads back `AI2;`. The radio then sends `IF;` unprompted for:

- a knob click, about every 60 ms while the knob turns;
- a mode change;
- a VFO change;
- split;
- a transmission starting or ending.

It also sends one after every command that sets something: `FR0;`, `FT0;`, `FA…;`, `TX;` and `RX;`. A pushed `IF;` is therefore not always the operator's doing.

Replies arrive fragmented across USB reads, and the parser's frame buffer joins them.

During Tune and during an FT8 CQ, the `PC;SW;` replies stayed whole and no push arrived between them. The one exception was a single `IF;` with the TX digit set, right after the main board's `TX;`.

`SR;` was not exercised, because 1_04_003 does not have it.

## The dial a decode was heard on

Each decode is labelled with the dial frequency at the middle of its signal, and the band a QSO is logged and de-duplicated on comes from the same place. That place is `components/dial_history`, a short record of what the dial was on and from when.

### Where the frequency comes from

**The history holds what the radio reports, not what the main board asked for.** On every pass of the main loop, the radio-control layer looks at the count of changed `IF;` replies. Whenever the count has moved, it records the frequency of the radio's last `IF;`. The reply is one of two things:

- a push after a knob turn (**The radio pushes its state (`AI2;`)**);
- the answer to the `IF;` that a sync sends after its `FA`.

The reason is that a radio can refuse a frequency. A QMX without 80 m answers `FA00003573000;` with `?;` and stays where it was. A history fed from the request labelled every decode heard on 5.357 MHz as 80 m (a fresh install on a 60–15 m QMX, 2026-11-10).

### During a transmission

While the radio transmits, or is retuned for a transmission (**TX timing on a QMX**), nothing is recorded. The history therefore keeps the receive dial. The report that arrives once the radio is back on the receive dial is the one recorded.

### A radio that cannot report its frequency

Such a radio is recorded at the frequency the main board set, in one of two places:

- at a sync, for a backend that has no `get_state` operation;
- where the HL2's dial is set.

### When the reported dial is not the one set

The reported dial can differ from the one the main board set, after a knob turn or a refused frequency. While it does, the station listens to no channel and transmits nothing, and the queue ends after 2 s. The station never retunes back by itself ([autoseq.md](autoseq.md), **The station's channels**).

This is host-tested. What a real QMX reports after a refused `FA` is field-only (TEST_PLAN, Pending).

**In the code**

| What | Where |
| --- | --- |
| The history, and its host test | `components/dial_history/include/dial_history.h`; `host_test_dial_history` |
| Recording what the radio reports | `radio_control_dial_tick()`, `components/radio_control/radio_control.cpp` |
| Recording a set frequency at a sync | `radio_control_sync_frequency_mode()`, `radio_control.cpp` |
| Recording the HL2's dial | `hl2_transport_set_dial()`, `poe_p4/main/hl2_transport.cpp` |
| The host test of what is recorded, and when | `host_test_radio_control` |

## The SWR sweep on the main board

The operator ticks bands on a page of the web app, and the main board sweeps SWR across them and reports each reading. The sweep itself is a state machine on the main board, `components/swr_sweep`.

The page, `webapp/app/swr.html`, sends the plan to the sidekick with a token-guarded `POST /api/swr/start`. The sidekick passes it to the main board as a Port A `SWEEP_START` action, which carries the plan as `(lo, hi, step)` ranges. The main board's state machine drives the QMX over CAT, with `RX;`, `MD6;`, `FA`, `MD8;` and `SW;` for each point.

Results go back as Port A `SWEEP` events, each one a point, a skipped band, done or aborted. The sidekick serves them to the page through `/api/events`.

The action and the event arrived in version 4 of the Port A protocol ([sidekick.md](sidekick.md), **Port A: the link to the main board**).

```mermaid
flowchart LR
    page["swr.html<br/>band table, steps, plot"] -- "POST /api/swr/start<br/>token-guarded" --> sk["Sidekick"]
    sk -- "Port A SWEEP_START<br/>(lo, hi, step) ranges" --> main["Main board<br/>swr_sweep state machine"]
    main -- "CAT: RX; MD6; FA; MD8; SW;" --> qmx["QMX"]
    main -- "Port A SWEEP event<br/>point / band skipped / done / aborted" --> sk
    sk -- "/api/events" --> page
```

### The page and the Tune power

The page is laid out in the order it is used, with each note beside what it is about (maintainer, 2026-11-16): **Bands**, then **Tune power**, then the **Run SWR sweep** button with a note on what pressing it does.

Because the reading depends on the Tune % (**QMX SWR Tune over CAT**), the page reads the radio's value when it opens and again as a run starts. The value is the `radio_tune_pct` setting (**The radio's settings in Radio & bands**). The page labels the run's plot with it.

Below the floor of 25% (`TUNE_PCT_FOR_SWEEP`), the page says so in amber, under the field and on the run's result, with **Set it to 25%** beside the note. It warns and does not refuse.

**Tune power** shows the radio's Tune % and sets it as Settings does: the same `POST /api/radio/setting` and the same range. The field is disabled while a sweep runs. The page never changes the value on its own (maintainer, 2026-11-16).

An HL2 has no Tune %. The page shows the power of the HL2's carrier there, with nothing to set ([webapp_tools.md](webapp_tools.md), **The SWR sweep**).

### The state machine

The state machine does not block. Each call of `swr_sweep_tick()` sends at most one radio command, so USB, audio and Port A keep running during a sweep. The sequence for each point, and the bench facts behind it, are in **QMX SWR Tune over CAT**.

The state machine talks to the radio only through a table of operations, `radio_swr_io_t`, which a radio provides when its `can_swr_sweep` capability is set. That lets the host tests run it against a fake QMX. They cover a refused `FA`, a refused band, a cancel at any state, a silent radio, the restore, and the caps.

**An HL2 is given the same operations** and has nothing to ask over CAT. It keys one carrier for a band through its transmit session, moves the carrier from point to point, and answers from that ([hl2.md](hl2.md), **Transmit**, The SWR sweep).

For a radio that moves under its carrier (`holds_key`), the sweep goes from one point of a range straight to setting the next. There is no unkey and no mode command, and nothing is waited out or discarded. The sweep unkeys at the end of a range, and after 48 points (`kMaxHeldPoints`).

The same host test runs that path against a fake HL2. It covers one key for a band with both edges read, a band no filter is built for, the longest transmit delay, a long range that is keyed again, a range across two filters, a carrier the radio ended, and Stop.

### The phone owns the plan

The firmware takes `(lo, hi, step)` ranges in kHz and holds no band table. There is therefore nothing to keep in agreement between the C and the JavaScript.

The hardware-side limit is the radio's refusal of a frequency outside its configured bands, and it is not the firmware's to duplicate. A band whose first and last frequencies are both refused is reported as skipped and never keys. A probe that gets no answer is not a refusal.

### Caps

A request is refused above `SWR_SWEEP_MAX_POINTS` (200) points or `SWR_SWEEP_MAX_RANGES` (12) ranges.

The point cap is what bounds the keyed time. Every keyed phase is bounded by the reply timeouts, and the sweep aborts after three silent queries in a row. The largest request, at about 0.85 s a point, is under three minutes keyed. An HL2's points take about 0.3 s each.

### Threads

Three calls belong to one task, the one that ticks: `swr_sweep_start()`, `swr_sweep_tick()` and `swr_sweep_cancel()`. Port A handlers run on another task. They use `swr_sweep_request_start()`, `swr_sweep_request_cancel()` and `swr_sweep_busy()`, which hand the work to the ticking task's next tick.

The tick must run at least every 100 ms, and the main board's main loop runs it every 10 ms. If a tick comes more than a second late while the radio is keyed, the next tick un-keys the radio and aborts the sweep (`SWR_SWEEP_ABORT_STALLED`). If ticks stopped altogether, only the radio's CAT timeout would un-key it; its length on the bench unit is in **QMX SWR Tune over CAT**.

### What the P4 refuses

The main board refuses to start a sweep in any of these cases:

- the selected radio cannot sweep;
- no callsign is set;
- CAT is not ready;
- a transmission is on;
- a CQ or a QSO is queued;
- Tune is on;
- an amplifier prime is running;
- the radio gives a reason of its own, through the `refusal` operation: an HL2 with a latch set, or with Transmit power at the bench level;
- the station has no band frequency;
- a range reaches into a receive-only band;
- a sweep is running.

While a sweep runs, the scheduler does not key a transmission and Tune is refused.

The page asks the operator first. It then ends whatever is running through the existing endpoints and sends the start again.

### Stop

Stop is the `PORTA_ACT_TX_CANCEL` action. That action means "stop transmitting" wherever it is sent from, so one stop control ends a sweep on every surface. The main board's stop control (**The TX watchdog**) also requests a sweep cancel, and the next tick de-keys the radio.

### The restore

After a sweep, the radio goes back to the station's band frequency, not to a frequency the operator typed on Operate. On a QMX the restore uses the steps of a sync: `MD6;`, `FR0;`, `FT0;`, then `FA`. An HL2's receivers never moved, so its restore is the carrier off.

### The station says when a sweep runs

The main board's config reply carries `swr_sweep=1` while a sweep is waiting to start or running. The app shows that on every tab, in its top row, and with a Stop on Operate's radio bar ([webapp_operate.md](webapp_operate.md), **The radio bar**).

### A sweep outlives its page

The sweep runs on the main board, and the main board does not hold the result. The page collects the result from polled events, and the sidekick's event ring holds only the station's last 128 events. A phone that sleeps through a sweep therefore misses points. The page shows those as missing, never as zero.

The page keeps the run as it goes, in the browser's local storage under `microft8_swr_run_v1`. It keeps the run's bands, its readings, and where in the event stream the run began and how far the page had read.

- **The page is opened again during the run.** It rejoins the run and reads the events it missed. Events that have left the ring are lost, and the result says some points were not seen.
- **The run ended while the page was closed.** The end is read back if it is in the ring. Otherwise the page ends the run itself, as it does whenever the host's end never arrives ([webapp.md](webapp.md)).
- **A page with no kept run, in another browser.** It shows that a sweep started on another device is running, with Stop and no plot. It shows that until the station says the sweep has ended, by an end event or by `swr_sweep` going back to 0.

All of this is host-tested by the same test file as the page's Tune power note, and checked in a browser against a fake station.

### Decoding stops while it runs

During a sweep the radio is keyed and out of digital mode. The slots a full run spans, two or three, are not decoded.

### The simulator

The simulator, `host_mock/sim_station.cpp`, runs the real state machine behind `/api/swr/start`. Its fake QMX reads like a 40 m end-fed half-wave antenna, so the page can be built and tested without a radio.

### Why not

- **A band table in firmware, or a saved plan:** two copies would drift, and a plan the phone can change is the point.
- **Measuring with `TX;`:** it does not measure (**QMX SWR Tune over CAT**).
- **A cap on keyed time:** it would be a second rule that can never fire (**Caps**).

**In the code**

| What | Where |
| --- | --- |
| The page | `webapp/app/swr.html` |
| The Tune % floor | `TUNE_PCT_FOR_SWEEP`, `webapp/app/radio_settings.js` |
| The amber note under the field and on a result | `SwrCore.tuneNote()`, `webapp/app/swr_core.js`; host-tested by `webapp/tests/test_swr_core.js` |
| Setting Tune % from the page | `setTunePct()`, `swr.html`; the range from `radio_settings.js` |
| The state machine | `components/swr_sweep/`; `swr_sweep_tick()`, `components/swr_sweep/swr_sweep.cpp` |
| The radio's sweep operations | `radio_swr_io_t`, `components/radio_control/include/radio_control.h`; from `radio_control_swr_io()` |
| A radio that moves under its carrier | `holds_key` in `radio_swr_io_t`; `kMaxHeldPoints`, `swr_sweep.cpp` |
| The host test, with its fake QMX and fake HL2 | `host_mock/test_swr_sweep.cpp` |
| The caps | `SWR_SWEEP_MAX_POINTS`, `SWR_SWEEP_MAX_RANGES`, `components/swr_sweep/include/swr_sweep.h` |
| The `swr_sweep` flag in the config reply | from `swr_sweep_busy()`, in `poe_p4/main/porta_host.cpp` |
| Starting and cancelling from another task | `swr_sweep_request_start()`, `swr_sweep_request_cancel()`, `swr_sweep_busy()`, `swr_sweep.h` |
| What the P4 refuses | `porta_host_sweep_start()`, `poe_p4/main/porta_host.cpp` |
| No transmission keyed during a sweep | `tx_start()`, `poe_p4/main/tx_scheduler.cpp` |
| The stop action | `PORTA_ACT_TX_CANCEL`, `components/porta_proto/include/porta_proto.h` |
| The restore | the `restore` operation of `radio_swr_io_t`; on a QMX, the steps of `radio_control_sync_frequency_mode()` |
| The kept run | `SwrCore.resumable()`, `swr_core.js` |
| Events lost from the ring | `SwrCore.missedSince()`, `swr_core.js` |
| Another device's sweep ending | `SwrCore.sweepEnded()`, `swr_core.js` |
| The simulator | `host_mock/sim_station.cpp` |
