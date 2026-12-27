# The Hermes-Lite 2

The Hermes-Lite 2 (HL2) is the second radio the main board can drive, beside the QMX. It is a software-defined transceiver on an Ethernet cable: it sends the main board raw samples of up to three bands at once, and takes the samples of every transmission. **It receives and transmits** (**Transmit** and **Safety**), and the first release that carries transmit waits on the bench checks owed (**bench checks owed: row [abkw](../roadmap/hl2-support.md#abkw)**). What is planned is in the HL2 epic ([knpp](../roadmap/hl2-support.md)).

This document covers the codec's contract, the link, how receive is set up and why, how the station transmits safely, and the facts about the radio that the code rests on. Four other docs describe the rest:

* the transport on the main board (the PHY, discovery, the stream, the states the app shows, RAM): [main_board.md](main_board.md), **Ethernet**
* choosing the HL2 in Settings › Radio, live: [radio.md](radio.md), **How it works**
* its channel through the I/Q front end: [decode.md](decode.md), **I/Q front end**
* the radio chip and the slot bar's receive cues: [webapp.md](webapp.md)

Three ideas organise this area:

1. **The samples key the radio.** A packet keys the HL2 only by carrying transmit samples, and it unkeys by itself when they stop.
2. **Every receiver shares one filter board.** The receivers sit behind one low-pass filter, one gain stage and one ADC, so the filter in line decides what is heard and what may be transmitted.
3. **What ends a transmission is ours, and it fails safe.** The HL2 has no standing-wave protection, so the station checks its telemetry while it transmits, and no code can switch off the protections it does have.

**Terms.** Main board (the P4), sidekick, web app, QMX, slot, band, dial, channel, autoseq, CAT, SWR, and WSJT-X with its decoder jt9 are defined in [system.md](system.md), **Terms**. This document adds:

- **Gateware** is the firmware of the HL2's FPGA (**Gateware**).
- **openHPSDR Protocol 1** is the HL2's UDP protocol: samples, with register writes going down and **status words** coming up.
- **I/Q** is a signal as pairs of samples, and an **NCO** is the frequency a receiver or the transmitter is tuned to.
- A **front end** turns a receiver's I/Q into one channel's audio ([decode.md](decode.md), **I/Q front end**).
- **Keyed** means transmitting; **MOX** is the bit that keys, and the **PTT hang** is how long the HL2 stays keyed after its samples stop.
- The **N2ADR board** is the HL2's filter board: low-pass filters on relays, a receive high-pass and a power sensor. A filter **in line** is in the signal's path. The **filter byte** selects the filters, and goes out in the **config register**, register 0x00.
- The **LNA** is the gain stage ahead of the ADC, which **clips** on too large a signal.
- The **PA** is the HL2's power amplifier, and "an amplifier" is an external one. The **T/R relay** switches the antenna between receive and transmit.
- A **latch** is a fault that stays set until the operator clears it.
- The **buffer latency** is how long the HL2's **transmit FIFO** gathers samples before playing them.
- A **carrier** is one steady tone, sent by **Tune**, the **amplifier prime** and the **SWR sweep** ([radio.md](radio.md)).
- The **bench level** is the lowest Transmit power setting, about 2 mW. A **dummy load** is a resistor in place of an antenna.
- **Quisk** is the reference client, whose author designed the N2ADR board (**Facts**).
- **This unit**, or the operator's unit, is the maintainer's HL2, which every measurement here is from.
- **Host-tested** means held by a test that runs on a computer.

The flow, end to end: the main board finds the HL2 with a broadcast on their private link and starts its stream. The HL2 sends packets of I/Q from one to three receivers, with status words such as temperature, forward and reflected power and the transmit FIFO's depth. The transport writes the samples to a ring, and one front end per channel makes the decoder's audio from it. For every 126 samples of a receiver that come up, one packet goes down with the register writes that tune the receivers, choose the filters and set the gain. To transmit, the TX scheduler hands over a whole transmission, a waveform generator turns its tones into I/Q, and the transmit session decides whether each downstream packet is keyed. The status words are its evidence: a high SWR, no forward power, a hot board or a late packet ends the transmission.

```mermaid
flowchart LR
    subgraph p4["Main board"]
        sched["TX scheduler<br/>hands over a whole transmission"] --> session["Transmit session<br/>keyed or not, packet by packet"]
        wave["Waveform generator<br/>tones to I/Q"] --> session
        session -- "samples" --> transport["Transport<br/>a packet down for each 126 samples up"]
        transport -- "status words" --> session
        transport --> ring["Ring of I/Q"]
        ring --> fe["Front ends<br/>one per channel"]
        fe --> decoder["Decoder"]
    end
    subgraph radio["Hermes-Lite 2"]
        gw["Gateware<br/>receivers and a transmitter"] --- n2adr["N2ADR board<br/>filters, power sensor"]
    end
    transport -- "register writes, and samples when keyed" --> gw
    gw -- "I/Q and status words" --> transport
```

## The codec

The codec turns the station's intent into the HL2's wire format and back, and the first safety rule lives in it: what cannot be encoded cannot be sent. It is one component, `components/hl2_proto`.

The codec covers openHPSDR Protocol 1 as the HL2 speaks it: discovery, start and stop, the receive and transmit registers, downstream packets with and without transmit samples, and upstream receive packets with their status words. It is a pure codec, with no sockets, no globals and nothing allocated, so it is host-tested.

### The contract

**The codec's contract is its header plus the golden frames in `host_mock/hl2_golden/`.** The frames were recorded from the operator's HL2 on gateware 74.2, and include the downstream packet the radio streamed on. This follows the repo's rule that a contract is code and a test, not a document ([README.md](../README.md), **No prose specs**). The codec is written from the gateware's behaviour and the openHPSDR documents; no client's code was copied.

A second implementation is held to the same frames. The recorder that records the HL2 on a computer (**Scored against jt9**) writes the same wire format in Python, and its test checks it against the golden frames.

### Two encoders, and one cannot key the radio

The control-packet encoder, `hl2_encode_control_packet()`, builds a packet that only receives: MOX clear, zero transmit samples, and no register but the config register, the receivers' NCOs, the LNA and the relay read (**What neither encoder will write**). Every packet of Listen's stream is one. In an image built with transmit switched off (`CONFIG_HL2_TRANSMIT`), it is the only encoder present, so nothing in that image can key an HL2 (**Safety**, 1).

The transmit encoder, `hl2_encode_tx_packet()`, is the only code that can set MOX, and it sets it only together with a full packet of 126 samples. The HL2 takes a frame's samples only when the frame's MOX bit is set, and stays keyed only while samples arrive. There is therefore no keying without samples, and a transmission is led in and tailed off with packets of zeros. In an image that transmits, this encoder builds the stream's packets all the time: given no samples, it leaves MOX clear and the samples zero.

The transmit encoder also takes the transmit registers, as the codec makes them and in no other form:

| Register | What it sets |
| --- | --- |
| 0x01 | The transmit NCO |
| 0x09 | The drive step, with the PA on |
| 0x0e | The receiver's gain while keyed |
| 0x17 | The buffer's latency and the PTT hang |

### What neither encoder will write

Neither encoder will write anything that takes away one of the gateware's protections. The codec's host test holds each of these refusals:

- A PTT hang of 31, which keeps the radio keyed after our samples stop.
- Register 0x39, the watchdog's switch.
- Register 0x09 with VNA mode, a tune request, or the T/R relay disabled.
- Any bit of register 0x00 that the config-register function does not make. That covers the PA's EER mode, bit 16, and band volts, bit 11, which hands the fan's pin to another use and takes the over-temperature cut-out with it.
- Any command to an I2C bus but one, the read of the N2ADR board's relays. The bias and the clock chips are on those buses, and a write there is not ours to make.

The transport sends the relay read only ahead of a transmission, to confirm that the filter byte the transmission needs is in line (**Safety**, 12). A band change's filter write is not read back when it is made (**Safety**, 7).

### The transmit filter

The codec also says which N2ADR low-pass a signal needs, and whether the signal may go out through the filter that is in line. One function gives the low-pass built for where a whole signal sits, or none:

| Low-pass | Built for |
| --- | --- |
| 160 m | 1.8–2.0 MHz |
| 80 m | 3.5–4.0 MHz |
| 60/40 m | 5.25–7.3 MHz |
| 30/20 m | 10.1–14.35 MHz |
| 17/15 m | 18.068–21.45 MHz |
| 12/10 m | 24.89–29.7 MHz |

Below a filter's bands the second harmonic is still inside its passband, and above them the signal is cut off. The table is a filter's coverage, not a band plan: where in a band one may transmit is the operator's to know.

With a receiver on one band, the transmit filter is the one receive already has in line. Wherever the function names a filter, it is the low-pass that receive chooses for the same frequency, which is host-tested across every band. Transmitting on the one band being received therefore moves no relay.

**Whether a signal may go out is asked of the filter byte in line, not of a dial.** The answer is yes only when the one low-pass in line is the one built for the signal. Receivers on two bands leave the higher band's low-pass in line (**Receive**). That filter passes the lower band's harmonics, so a signal on the lower band may not go out through it, which is host-tested for a signal on each band of every pair of bands. For such a transmission its low-pass is put in line first, and receive's is put back afterwards (**Safety**, 12).

### Telemetry in units

Four functions turn the HL2's raw codes into units: the samples waiting in the transmit FIFO, watts, the SWR, and the amps the PA draws.

Watts follow the N2ADR E3 board's calibration, the ten points its designer measured from 2.6 mW to 5.0 W (**Facts**), with volts taken as linear between two of them. That is within 0.5% of Quisk's spline through the same points from 0.07 W up, and within 6% down to 3 mW. The table is needed because the detector is a diode: a square law through the top point reads a quarter low at 0.1 W. Above the top point, code 3,383, nothing is measured, and power goes as the code squared, as Quisk takes it. No wattmeter has checked any of this on this unit.

The SWR function takes each of the two power codes to watts and treats the larger as forward, because which word is forward depends on how the N2ADR board's sense transformer is wired. The reflection coefficient is √(P_rev / P_fwd).

**In the code**

| What | Where |
| --- | --- |
| The codec and its contract | `components/hl2_proto/include/hl2_proto.h`; the golden frames in `host_mock/hl2_golden/` |
| The codec's host test | `host_test_hl2_proto`, a target of `host_mock/Makefile` |
| A packet that only receives | `hl2_encode_control_packet()`, `components/hl2_proto/hl2_proto.cpp` |
| A packet that can key | `hl2_encode_tx_packet()`, `hl2_proto.cpp` |
| The only bits of register 0x00 that are written | `hl2_config_register()`, `hl2_proto.cpp` |
| The relay read, and the check of its answer | `hl2_n2adr_readback_register()`, `hl2_n2adr_readback_check()`, `hl2_proto.cpp` |
| The low-pass built for a signal | `hl2_n2adr_transmit_filter()`, `hl2_proto.cpp` |
| The filter byte receive chooses | `hl2_n2adr_receive_filters()`, `hl2_proto.cpp` |
| Whether a signal may go out through the byte in line | `hl2_n2adr_may_transmit()`, `hl2_proto.cpp` |
| Telemetry in units | `hl2_tx_fifo_samples()`, `hl2_power_watts()`, `hl2_swr()`, `hl2_pa_current_a()`, `hl2_proto.cpp` |
| The same wire format in Python, and its test | `tools/hl2_record.py`; `tools/test_hl2_record.py` |

## The link

The HL2 is on one Ethernet cable, and this section says why that link is private and how both ends get an address with no server (`hl2_link_local_ipv4()`, `components/hl2_proto/hl2_proto.cpp`).

### A private link

One Ethernet cable runs from the main board to the HL2, with nothing else on it. The main board does not route and the sidekick has no Ethernet, so the home LAN cannot reach the radio.

This matters for transmit. Protocol 1 has no authentication (**Facts**), so anything that can send the HL2 a packet can stop, start or key it, and anything that restarts it takes our stream ([system.md](system.md), **Who may key the transmitter**).

Two other arrangements:

- **On a LAN, through a switch: not run yet** (epic [knpp](../roadmap/hl2-support.md), **Open**).
- **The internet is out of scope:** the main board sits beside the radio, and a VPN looks like a LAN.

### Static link-local addresses

With no DHCP lease the HL2 takes the address 169.254.MAC[15:8].MAC[7:0]. Each main board takes the same from its MAC, with no conflict probe. RFC 3927 reserves 169.254.0.x and 169.254.255.x, so a main board moves those in by one.

**Why no DHCP server on a main board:**

- An HL2 that boots first falls back to link-local anyway.
- A server plugged into a home LAN by mistake would break that LAN.
- The DHCP client of gateware 74.2 failed once on the bench, for reasons not found.

## Receive

Receive is a stream of I/Q from one to three of the HL2's receivers. This section covers how the station's channels are placed on those receivers, how the shared filters and gain are set, and what was measured. One pure function, `hl2_rx_place()`, decides the placement, and the transport's stream loop carries it out.

### One receiver, tuned to the dial

The station uses a receiver per band at 48 kHz: one, unless another band is listened to. The first receiver's NCO sits on the dial, so the station's channel is 1,500 Hz above it, with no IF and no image to correct.

Q is negated, because this HL2 sends it the other way round from the usual convention. With Q taken as sent, 40 m found 256 candidates a slot and decoded none; with it negated, it decoded 9 to 30 (bench, 2026-11-03).

### FT4 beside FT8 on one receiver

Wherever one receiver holds both, FT4 is a second front end on FT8's receiver, not a second receiver; the arrangement is host-tested. A second receiver would send 1.75 times the packets (the table under **The stream with several receivers**). It would also take a receiver that another band could have (the several-channels epic, [u8mc](../roadmap/several-channels.md)).

**The NCO stays on FT8's dial wherever FT4's channel then fits**, which means FT4's audio lies within 20 kHz of the NCO. That is every standard pair of dials but three. **Where it does not fit, the NCO sits midway between the two dials.** Midway brings in 40 m, where FT4 is 26.5 kHz below FT8: FT8's channel is then 14,750 Hz above the NCO and FT4's 11,750 Hz below.

With the NCO midway, the two dials may be up to 34 kHz apart either way. The pairs on 15 m and 10 m are 66 and 106 kHz apart, so they do not share a receiver and take one each.

**That edge is chosen, not measured.** It is 4 kHz inside the stream's edge, and 40 m's pair reaches 16.25 kHz.

The dial that the station reports, and that each decode carries, stays FT8's. Where the NCO sits is the transport's business alone.

### Placing a plan on receivers

A placement puts each channel of the plan, the channels listened to, on a receiver ([decode.md](decode.md), **The source and its placement**). The rules above are the HL2's placement: each receiver's channels, with its NCO on its first channel's dial or midway between the furthest two.

**A second band is a second receiver, and so is a band's FT4 too far from its FT8.** The placement takes each channel of the plan, in the plan's order, and puts it on the first receiver whose channels it fits beside, or else on the next receiver. With no receiver left it refuses the channel by its dial: "28.180 MHz: no receiver is free". Because a band's FT8 and FT4 share a receiver wherever one holds both, a pair never takes a receiver it does not need. Which bands are in the plan is the station's channel list ([decode.md](decode.md), **Channels**).

**Three receivers at most.** The gateware has four, but three is what the main board carries with its front ends on one core: a fourth leaves decode no time on core 0 ([decode.md](decode.md), **The work budget**). So three bands may each have a channel, and 20 m and 10 m may have both modes each, with 20 m's pair on one receiver and 10 m's FT8 and FT4 on one each.

The front ends, one for each channel placed, are set up together by every pipeline run, from the placement's centres and on the ingest task, so they decimate in step.

A fourth receiver, with the front ends spread over both cores, is planned: **not yet built: row [zykw](../roadmap/several-channels.md#zykw)**.

### The stream with several receivers

The transport streams as many receivers as the placement uses. More receivers leave room for fewer samples of each in a packet, so more packets arrive:

| Receivers | Samples of each in a packet | Packets a second |
| --- | --- | --- |
| 1 | 126 | 381 |
| 2 | 72 | 667 |
| 3 | 50 | 960 |

A packet that only receives carries one receiver's NCO beside the config register or the LNA. Each receiver's NCO goes out in turn, for two packets running, so the filters and the LNA go out beside every one. What the packets of a station that transmits carry is under **The transmit session**.

The ring holds the frames as the packets do, each receiver's I and Q in turn, so the receivers stay in step. The reader takes one receiver's frames out for each front end on it.

A placement on another number of receivers ends the stream and starts a new one, because the packet's layout changes. Another band on the second receiver retunes it live.

`ring_drops` in the console's `HL2 rx packets` line starts each run at a few thousand and should stay there. Those are the packets that arrived while the run waited for its first slot boundary, with nothing reading yet, and one receiver shows the same.

### The bands an HL2 has

An HL2's bands are those the N2ADR board has a low-pass for, 160 m to 10 m. An HL2 reports no bands of its own, so the config reply carries these as `radio_bands`, where a QMX's are what the radio reported, and the page offers neither 6 m nor 2 m ([webapp_operate.md](webapp_operate.md), **Band and frequency**). `band_room` and `band_alone` are reported for these bands alone.

A `channels` write that names another band is refused: "6m is not a band this radio has". A list from the settings file that names one is cut to these bands, at load or at the change to the HL2 ([main_board.md](main_board.md), **The settings file**). The cut is needed because the HL2 streams nothing while any receiver is out of its range.

### The N2ADR's filters

The filter byte is chosen again on every band change, and the board's relays click. It selects two things.

The first is the band's low-pass, which is in the receive path as well as transmit. On 40 m at night it alone stopped the ADC clipping.

The second is the receive high-pass, which is in line on every band but 160 m. Bit 6 of the byte (b6) puts it in line, and its corner would cost 160 m 17 dB. The corner is about 2.5 MHz at −3 dB, computed from [the N2ADR board's netlist](https://github.com/softerhardware/Hermes-Lite2/blob/master/hardware/companions/n2adr/n2adr.net).

**The sense of b6 is the designer's, not ours** (**Facts**). Until 2026-12-15 this code read the netlist the other way round and set b6 on 160 m alone. The band survey of 2026-11-04 was recorded that way, and it fits the designer's sense ([the corpus](../../tools/decode_bench/corpus/hl2-2026-11-04/README.md)). 160 m, through the high-pass, was the one band of ten whose ADC never clipped at +20 dB, and the nine with no high-pass each stepped the LNA down. The two senses are not yet compared on an antenna ([TEST_PLAN.md](../TEST_PLAN.md), **Pending**).

### Several receivers behind one filter

All the receivers share one filter, one LNA and one ADC. The filters are chosen for every receiver at once: the low-pass for the highest band, which the lower bands pass too, and the high-pass in line only while the lowest receiver is above it. With 10, 15, 20 and 40 m at once, all four go through the 10 m low-pass. What that costs the lower bands is under **Measured**.

The shared low-pass also decides how a transmission goes out: one on a band lower than the low-pass in line is built for has its low-pass put in line first (**Safety**, 12).

A transmission on a channel that has a receiver to itself on the station's band, such as 10 m's FT4 beside its FT8, goes out on that channel's dial, as one on another band does. It goes through the low-pass the band already has in line.

### The LNA

**The gain starts at +20 dB and steps down 3 dB a second while more than 1% of a second's ADC status words read clipped.** It stops at −12 dB, and it never steps back up within a stream.

With no filter chosen, the ADC clipped all the time on 40 m. Every stream clips in its first second and steps down at once, as in the 2026-11-04 band survey and every stream of 2026-11-05, and later bursts step it again.

**The steps cost no decodes that were measured, and the 1% trigger is far more sensitive than decoding needs** (**Measured**). So the rule stands as it is: ignoring the start-up second, or stepping back up, would gain nothing that was measured.

### Tools › Listen

The Listen page replaces all of this with one wide receiver ([listen.md](listen.md)). The receiver runs at 48 to 384 kHz, at the centre the page asks for, with the N2ADR filters chosen as for any stream (**The N2ADR's filters**) and no decoding. Its LNA steps down while the ADC clips by Listen's rule ([listen.md](listen.md), **The stream**). Its packets are built only by the control-packet encoder, so Listen cannot key the radio.

### Gaps, and the sample clock

**A sequence gap is zero-filled** with that many packets' samples, so a slot's timeline and each block's date hold. **A late or duplicate packet is dropped**, because its place was already written.

Blocks are dated by their audio, as for the QMX; the HL2's sample clock is not UTC. **The sample clock tracks UTC closely** all the same, within about 1 ppm (**Measured**).

### The radio drawer has no VFO line

With an HL2 the drawer shows no VFO line at all (bench, 2026-12-12). The main board sends the radio's state only for a CAT radio, so on 40 m with both modes nothing says that FT4 is heard below the dial. This is a defect, to be fixed, though not in the beta that was being cut at the time (maintainer, 2026-12-12). Its check is in [TEST_PLAN.md](../TEST_PLAN.md), **Pending**.

### Measured

**Two receivers on the air** (2026-12-15 and -16, 40 m with 80 m and then 30 m; [decode.md](decode.md), **The work budget**). No packet was lost in two hours and more. The front ends took 2.5 s of core 0 in each 15 s with a channel on each receiver, and 5.0 s with two on each.

**Three receivers** (2026-12-19, a throwaway build with transmit compiled out; 20 m with both modes, and 10 m's two on a receiver each). None of 1.1 million packets was lost in 20 minutes, and the front ends took the same 5.0 s for four channels. The front ends' time follows the channels, and a receiver adds its packets.

**The LNA held at +20 and +14 dB in alternate turns** (40 m after dark; [2026-11-05 corpus](../../tools/decode_bench/corpus/hl2-2026-11-05/README.md)):

| LNA | `jt9` decodes a slot |
| --- | --- |
| +20 dB | 48.8 |
| +14 dB | 49.0 |

The paired difference was −0.43 ± 1.06 for `jt9` and +0.13 ± 0.71 for our decoder, though +20 dB flagged a clip in 42% of its status words. From +5 to +20 dB no band's decodes moved.

**Four bands at once through one low-pass** (the 40 m end-fed antenna; [2026-11-05 corpus](../../tools/decode_bench/corpus/hl2-2026-11-05/README.md)). The LNA settled at +8 dB. Against one band at a time through its own filter, in the same clock window a day apart, the shared filter cost 10, 15 and 20 m nothing that was measured:

| Band | `jt9` decodes a slot, four bands at once | One band at a time |
| --- | --- | --- |
| 10 m | 6.0 | 5.7 |
| 15 m | 25.4 | 22.2 |
| 20 m | 51.7 | 50.0 |

Our share of `jt9` was the same or higher. A cost over about 10% would show; the days differ, so the band moves the counts too. This is not measured on another antenna, or on a quiet 10 m on a short one.

**Listen at 384 kHz** (bench, 2026-12-22). The HL2's 3,048 packets a second arrived with none lost over a minute, and the rows and audio took 62% of core 1.

**The sample clock** (the 2026-11-04 survey). Over each band's 30 minutes, each slot's first packet arrived within −1 to +2 ms of its boundary on a computer's NTP clock. The QMX ran about 150 ppm fast.

**In the code**

| What | Where |
| --- | --- |
| Placing a plan on receivers | `hl2_rx_place()`, `components/hl2_proto/include/hl2_rx_frontend.h`; host-tested by `host_test_hl2_frontend` |
| The NCO on FT8's dial or midway | `hl2_iq_nco_shift_hz()`, `hl2_rx_frontend.h` |
| How far apart two dials on a receiver may be | `hl2_iq_channel_refusal()`, `hl2_rx_frontend.h` |
| The limit of three receivers | `kHl2RxReceivers`, `hl2_rx_frontend.h` |
| The dial the station reports | `hl2_transport_set_dial()`, `poe_p4/main/hl2_transport.cpp` |
| Setting up the front ends together | `hl2_audio_set_placement()` and `ensure_frontends()`, `hl2_transport.cpp` |
| The stream loop, which also asks the transmit session for every downstream packet and runs the low-pass sequence | `stream()`, `hl2_transport.cpp` |
| The filters for every receiver at once | `hl2_n2adr_receive_filters_span()`, `components/hl2_proto/hl2_proto.cpp` |
| The dial of a transmission on a channel with a receiver to itself | `tx_plan()`, `components/radio_control/include/tx_timing.h` |
| The HL2's bands | `hl2_band_mask()`, `poe_p4/main/porta_host.cpp`, from `hl2_n2adr_transmit_filter()` |
| The radio's state, sent only for a CAT radio | `porta_p4_radio_push_tick()`, `porta_host.cpp` |
| Listen's stream | `listen_stream()`, `hl2_transport.cpp` |

## The transmit waveform

The HL2 is handed I/Q, not tones, so the main board makes each FT8 or FT4 transmission as complex baseband samples. One component does it, `components/gfsk_tx`, and its only caller is the transmit session (**The transmit session**).

### The waveform

The waveform is the one WSJT-X makes: continuous-phase FSK, with tones one symbol rate apart and each step smoothed by a Gaussian pulse, BT 2.0 for FT8 and 1.0 for FT4. The first and last symbols are carried on by a symbol of themselves, and the first and last eighth of a symbol are ramped by a raised cosine.

Tone 0 sits at a base frequency given in hertz from the carrier, negative below it. Positive frequencies are I = cos, Q = sin.

### A stream, not a buffer

An FT8 transmission is 606,720 samples at 48 kHz, and the HL2 takes them one packet at a time, so the generator makes the next few on each call. It works in single precision, because the P4's FPU has no doubles, from a 32-bit phase and two small tables.

A cancel ramps the transmission down early, because a carrier cut at full amplitude clicks.

### What the test holds it to

One test holds the generator to three things:

1. **ft8_lib's synthesiser,** `demo/gen_ft8.c` from the pinned fork, compiled into the test. The two agree sample by sample within the 5e-3 that its float phase allows, where FT8 shaped with FT4's pulse is out by more than 1.
2. **The definition, evaluated in double precision at 48 kHz.** Amplitude agrees within 2e-5, which checks the sine table, where any error is a spur. Phase agrees within a milliradian, which checks the per-sample step: it is rounded to 2^-32 of a turn, a drift of microhertz.
3. **Our decoder,** which reads the message back from the 48 kHz stream in both modes.

**In the code**

| What | Where |
| --- | --- |
| The generator | `components/gfsk_tx/gfsk_tx.cpp`; `components/gfsk_tx/include/gfsk_tx.h` |
| The next samples | `gfsk_tx_read()`, `gfsk_tx.cpp` |
| Ramping down early | `gfsk_tx_stop()`, `gfsk_tx.cpp` |
| The test | `test_gfsk_tx`, in `tests/tx_e2e` |

## The transmit session

The transmit session is one transmission on an HL2, decided packet by packet, together with everything that may end it early. It is one component, `components/hl2_tx`. It is pure policy, host-tested against a model of the HL2's transmit FIFO as the gateware runs it (**Facts**), and the firmware calls it only where transmit is built in (**Transmit**).

### A run of keyed packets

A transmission is a run of keyed packets. The HL2 is keyed by the samples themselves (**The codec**), so the session is asked once for every downstream packet whether that packet is keyed and what it carries. It carries, in order: silence, the waveform (**The transmit waveform**) at the station's amplitude with Q negated (**Facts**, I and Q on transmit), then zeros. When the session stops handing out samples the HL2 unkeys by itself, so there is no unkey command to forget.

**It ends on zeros.** The HL2 holds the last sample it was given through the PTT hang, so the waveform ramps to nothing and a packet of keyed zeros follows it.

### The first tone, to the sample

The first tone plays at the moment asked for. The HL2 gathers samples for the buffer latency before it plays them, so a sample is on the air that long after it is sent. The session therefore keys at least 60 ms before the first tone:

- 40 ms of latency, which is written to register 0x17 together with a PTT hang of 12 ms;
- 20 ms of keyed silence, in which the T/R relay and the PA's bias settle.

It sizes the silence so that the first tone's first sample lands on time.

A request may ask for a longer silence, up to 500 ms, and more is refused. That is how an amplifier keyed from the HL2 gets its time (**Transmit**, Timing: the key ahead of the first tone). A request for less gets the 20 ms. The session's report says how long before RF it keyed.

A session that is begun with less notice than it needs, or reached late because its task stalled, keys at once. The tones start as soon as the latency allows, and the report says how late. Past the limit in the table under **What ends a transmission early**, it never keys. The reason is that its caller counts the tones by the clock and takes the radio back 85 ms after an on-time session ends, so a later one would lose its last tone and still count as sent.

### A carrier

A carrier is a transmission of one tone. It is the waveform's largest number of symbols, all tone 0 and each 0.3 s long, which is one frequency throughout for 31.5 s. Its first and last 37.5 ms are the waveform's ramp.

Nothing in the session knows a carrier from a message, which is the point: every check and every fault in this section applies to a carrier too, and a host test holds that. Who asks for a carrier, at what level, and what ends it are under **Transmit**, Tune.

### What ends a transmission early

Each of these is host-tested.

| Cause | When | What happens |
| --- | --- | --- |
| The standing-wave latch | The ratio is 3.0 or more for 100 ms on end. It is read only with 0.05 W or more of forward power, and forward is the larger of the two power words. | The carrier ramps down over 5 ms and tails off; RF is off a quarter of a second into the tones. **Latched:** nothing transmits until the latches are cleared (**Transmit**, When the HL2 ends a transmission by itself). |
| The forward latch | At a level of 0.5 W or more, the first half second of steady carrier, 190 readings, averages under the forward power the standing-wave latch needs. | Ramped down the same way; RF is off some 0.6 s into the tones. **Latched** the same way, and cleared with it. |
| Temperature | Over 50 °C at begin or at the moment of keying; while keyed, over it for 100 ms on end. An HL2 that has reported no temperature does not transmit. | Refused, or ramped down as above. Not latched. |
| The TX-inhibit input | Asserted, at the same three moments. | The same. |
| A writer that fell behind | Two keyed packets more than 30 ms apart, by when the HL2's FIFO is nearly empty; or the moment of keying missed by so much that the first tone would be more than 30 ms late. | No further keyed packet, ever. Late at keying, it never keys. |
| A dry FIFO | The HL2's recovery flag is set while keyed, from 30 ms after keying. | The same. |
| The stream stopping | The transport reports the stream lost. | Idle at once. |
| A stop | A cancel. | An armed transmission never keys; a keyed one ramps down and tails off. Not a fault. |

Some of these rows need their reasons:

- **The forward latch** covers what the standing-wave latch cannot. A carrier that reads no forward power means the meter is blind or nothing is going out, and either way nothing would catch a bad antenna. It looks only at those first readings: a carrier that read well then belongs to the standing-wave latch from there on. It is not kept at 0.1 W or at the bench level, where a weak band's first transmission, which starts low (**Transmit**, Holding a level to the forward reading), may fairly read that little.
- **The temperature limit** is under the 55 °C at which the gateware cuts the transmitter off without saying so (**Facts**).
- **A gap is never filled,** so the HL2's hang unkeys it within its latency and hang of the last sample.
- **The recovery flag is not believed straight after keying,** because it reads set whenever nothing is being sent, and a status word is up to two reads old.

A stop or a fault that comes in the keyed silence, before the first tone sample, leaves nothing to ramp: only zeros follow, and no tone is sent. The session is Idle a few packets after any of these. The HL2 goes on playing what it was sent, so RF ends later by the latency, the ramp and the hang, some 60 ms.

### Readings just after keying

No reading taken just after keying is believed by itself. In the first packets after it is keyed, this unit's temperature and forward-power words have read 0, 250 °C and 5 W with nothing yet played (**Measured**). Three rules follow:

- A temperature word of 0 is no reading, and the last one stands.
- The temperature and standing-wave checks each need their condition for the time in the table above.
- A transmission's reported power and temperature are taken only once the HL2 is playing, a latency after keying.

The transmission's console line counts the keyed packets that read over the limit.

### Stalls and gaps

**A stall shorter than the FIFO costs nothing.** The packets that queued behind a 20 ms stall, sent at once, refill the FIFO, and no sample is held; this is host-tested. A sequence gap upstream is made up the same way, with extra packets (**Transmit**, The HL2 as a radio backend).

### The registers of a station that transmits

The registers go out in turn, two a packet: the config register, the LNA, the drive, the buffer and the keyed gain, beside the receive and transmit NCOs. Each is written again at least every fifth packet.

**Every limit and time above is a choice, and none is measured on this unit.**

### Measured

**False readings after keying** (bench, 2026-12-15, gateware 74.2, the operator's HL2). 2 of 10 transmissions ended "too hot" at 27 °C on a word of 0, and 4 of the next 62 at 31 °C on a reading near 250 °C. A second receiver heard no burst with them.

**In the code**

| What | Where |
| --- | --- |
| The session, and its host test | `components/hl2_tx/include/hl2_tx.h`, `components/hl2_tx/hl2_tx.cpp`; `host_test_hl2_tx` |
| The latency and the hang | `kHl2TxLatencyMs`, `kHl2TxHangMs`, `hl2_tx.h` |
| The least and the most keyed silence | `kHl2TxLeadInMs`, `kHl2TxMaxLeadInMs`, `hl2_tx.h` |
| How late a first tone may start | `kHl2TxMaxLateMs`, `hl2_tx.h` |
| A carrier | `kHl2TxCarrierSymbols`, `kHl2TxCarrierSamplesPerSymbol`, `kHl2TxCarrierMs`, `hl2_tx.h` |
| A carrier under every check and fault | `test_carrier()`, `host_mock/test_hl2_tx.cpp` |
| The standing-wave latch | `kHl2TxSwrLimit`, `kHl2TxSwrTripMs`, `kHl2TxSwrMinForwardWatts`, `hl2_tx.h` |
| The forward latch | `kHl2TxForwardFromMilliwatts`, `kHl2TxNoForwardReadings`, `hl2_tx.h` |
| Clearing both latches | `hl2_tx_clear_latches()`, `hl2_tx.cpp` |
| The temperature limit | `kHl2TxMaxTemperatureC`, `kHl2TxTemperatureTripMs`, `hl2_tx.h` |
| The gap between keyed packets | `kHl2TxGapMs`, `hl2_tx.h` |
| The stream stopping, and a stop | `hl2_tx_stream_lost()`, `hl2_tx_stop()`, `hl2_tx.cpp` |
| A temperature word of 0 is no reading | `hl2_apply_status()`, `components/hl2_proto/hl2_proto.cpp` |
| The registers in turn | `hl2_tx_register_pair()`, `hl2_tx.cpp` |

## Transmit

This section follows a transmission on an HL2 from the TX scheduler to the antenna: how it is handed to the radio and timed, where it may go out, how its power is set and read, how Tune and the SWR sweep use the same path, and what the station does when the radio ends a transmission early. The board's part of it is one file, `poe_p4/main/hl2_radio.cpp`, which is thin glue: what a transmission is and what ends it early is the session's (**The transmit session**), and the wire format is the codec's (**The codec**).

**Bench checks owed: row [abkw](../roadmap/hl2-support.md#abkw).** Transmit has run into a dummy load and on the air (2026-12-15). The steps of the bench procedure that have not run yet are in [TEST_PLAN.md](../TEST_PLAN.md), **Pending**, and no release is cut until they have (**Safety**, 1).

### The HL2 as a radio backend

The HL2 is a `radio_control` backend, `RADIO_CONTROL_HL2` ([radio.md](radio.md), **How it works**). The TX scheduler, autoseq, the TX watchdog and the web app therefore drive it exactly as they drive a QMX. Its table of operations has Tune and the SWR sweep (**Tune**, **The SWR sweep**), and no CAT state (epic [knpp](../roadmap/hl2-support.md), **Parity**).

The backend reports ready once three things hold: the HL2's stream is up, the HL2 has reported a temperature, and the station's dial is one the transmit NCO can reach.

Two tasks touch the transmit session, under one lock. The main loop begins and stops transmissions. The HL2's task asks the session about every downstream packet (**The transmit session**), and builds each with the codec's transmit encoder. While the HL2 is keyed, a gap in the upstream sequence is made up with that many extra downstream packets, at most 16, so the HL2's transmit FIFO keeps its depth.

The transmit registers (**The codec**) are written all the time, not only while keyed, in turn with the registers receive writes (**The transmit session**). The drive is therefore at its top step with the PA on in receive too. Standard clients leave the PA enabled in receive. Whether receive is unchanged by that on this unit is a bench step.

### Handing over a transmission

The scheduler hands the HL2 a whole transmission in one call, `radio_control_begin_cpfsk_tx()`. A QMX is sent each tone as it falls due; the HL2 is given the tones still to send, the Gaussian pulse's BT, and how long it is until the first tone is due. The backend begins a transmit session with that moment on esp_timer's clock, and from there the HL2's sample clock times every tone.

The scheduler walks the tones on its clock all the same, sending nothing. The TX HUD (the main board's report of a transmission to the web app), the tail after the last tone and the call that ends the transmission therefore run as they do for a QMX ([radio.md](radio.md), **TX timing on a QMX**).

### Timing: the key ahead of the first tone

The first tone plays 0.5 s after the slot boundary, as on a QMX. The HL2 is keyed ahead of that tone by the same rule as a QMX ([radio.md](radio.md), **TX timing on a QMX**): the operator's Min TX delay or what the radio itself needs, whichever is more.

- **Min TX delay** is in Settings › Amplifier, and is 50 ms with the amplifier switch off.
- **The HL2 itself needs 60 ms**: its buffer latency and its least keyed silence (**The transmit session**).

With no amplifier the HL2's own need is therefore the larger, and sets the key. With a Min TX delay of 250 ms it keys that long ahead, and the extra is keyed silence.

The scheduler hands the transmission over at least 60 ms before the key, which is the backend's hand-over time, and passes the key-to-RF gap with it. The hand-over time covers a pass of the main loop, a packet or two in which the session is first asked, and the time to move the low-pass for a transmission that needs it moved (**Safety**, 12).

Because the HL2 is handed a waveform and cannot start inside a symbol, a late start begins on a whole tone: the first tone that is still the key-to-RF gap and the hand-over time away (host-tested). A Min TX delay over about 430 ms costs every transmission its first tone, since the hand-over would have to come before the slot.

### Keying an amplifier

An amplifier is keyed from the HL2's EXTTR output, an RCA jack labelled EXTTR whose centre is grounded while the HL2 is keyed. The gateware grounds it for as long as the HL2 is keyed (`assign pa_exttr = int_tx_on`, `control.v:361`, gateware 74.2), and there is no register to write. It is released when the PTT hang (**The transmit session**) ends after the last sample, which is a zero.

Settings › Amplifier consequently has nothing to set for an HL2's keying. It shows a QMX's PTT outputs and its SWR-protection recovery for a QMX alone ([webapp_settings.md](webapp_settings.md), **Settings**).

A Micro PA100+ keys from this output, the jack wired to the amplifier's PTT input (**Measured**, below).

### Where a transmission may go out

Several checks stand between a transmission and the key: its dial, the low-pass in line, and whether a band change is still settling. One function, `begin_waveform()`, makes the low-pass check for a message, a Tune carrier and a sweep's carrier alike.

**The transmit NCO sits on the transmission's dial.** That is the receive dial, or FT4's dial where FT4 is heard below FT8's ([radio.md](radio.md), **TX timing on a QMX**, the retune). The audio offset is in the samples, and no receiver moves. The NCO stays there after the transmission, because a stopped transmission is still ramping down on it.

**A dial the receiver is not on.** A transmission planned against a dial the receiver is not on is refused, with the reason "HL2 off the dial".

**A dial the transmit NCO cannot reach.** Above 38.4 MHz, which is 6 m, the HL2 is not ready to key at all. Its packets are then receive's alone, whatever dial the last transmission was on.

**No low-pass built for the signal.** A signal no low-pass is built for is refused before anything is keyed, with the reason "no TX filter here" (**The codec**).

**The low-pass not in line at the key.** A transmission whose low-pass is not in line when it is due to key never keys, and ends with "TX filter not ready" (host-tested). The transport gives each packet the filter byte known to be in line, and the session asks once, as it keys. A byte counts as in line once it has read back, or when the stream started with it. A relay moves only for a transmission on the lower of two bands listened to (**Safety**, 12).

### A band change never moves a filter relay under RF

Two holds keep a relay still while RF is up:

1. The main loop refuses a band change while a transmission is under way, with "TX active".
2. RF outlasts the transmission by the buffer's latency, the ramp and the hang. The stream therefore holds a change of dial back until 200 ms after the last keyed packet, and the receiver stays where it was.

The dial the backend checks against is the dial the transport has applied. A transmission begun against the new dial during that hold is therefore refused with "HL2 off the dial", and goes out in its next slot. The amplifier prime, which the band change itself asks for, is told the change is not finished and asks again until it is ([radio.md](radio.md), **Prime an RF-sensing amplifier on a band change**).

### Transmit power: the setting and the cap

Output is the operator's setting, under the build's cap. The setting is Settings › Radio & bands › **Transmit power**, the config key `hl2_power_mw` ([webapp_settings.md](webapp_settings.md), **Settings**).

**The levels.** The setting is one of a list:

- about 2 mW, which is the *bench level* and where every HL2 starts;
- 0.1 W;
- 0.5 W to 5 W in steps of half a watt.

Half-watt steps were chosen because a whole watt of drive is too coarse a step into an amplifier: a Micro PA100+ tripped at 3 W and wanted less than 2 (maintainer, 2026-12-26). The setting is a list and not a range so that each level is one the forward reading can hold and the web app can name. The half-watt levels between whole watts are held like any other, and have not each been measured on a load.

**Where it is kept.** The setting lives in the radio's section of the settings file ([main_board.md](main_board.md), **The settings file**). Each HL2 has its own value, and an HL2 the station has never seen starts at the bench level whatever the last one was left at.

**How a level is made.** The samples alone make a level: the drive register stays at its top step, and the amplitude of the samples, below full scale, sets the output. Quisk does the reverse (**Facts**). At the bench level the samples are some 2% of full scale. What that does to the DAC's spurs against so small a carrier is not measured.

**When a level takes effect.** A transmission takes the level in force as it begins and keeps it to its end, so a change applies to the next transmission. The session refuses an amplitude of zero or one over full scale; it does not clamp one (`host_test_hl2_tx`).

**The build's cap** is `CONFIG_HL2_TX_MAX_MILLIWATTS`, 5000 unless a build sets it lower.

- A write of the setting is refused when it is over the cap, when it is not one of the levels, when the station's radio is not an HL2, and in a build that does not transmit.
- A saved level over the cap is read as the largest level under it.
- The config reply carries the cap as `hl2_tx_max_mw`, and only from firmware that transmits on an HL2. That key is how the web app knows to offer the control, and which levels to offer.

`host_test_station` holds the refusals and the reading of a saved level.

**The bench level is for a dummy load.** It is under the forward power that the standing-wave latch reads from (**The transmit session**), so the latch reads nothing there, and Settings says so.

### Holding a level to the forward reading

What full-scale samples put out differs from unit to unit, from band to band, and with the level itself, so no single number makes a level true (**Measured**, below). A level is therefore held by the HL2's forward-power reading, in the structure `Hl2TxLevels` (`host_test_hl2_tx`).

A transmission's mean forward reading (**Power and SWR**, below) says what full scale would have read. The next transmission on that band at that level takes its amplitude from that figure. Figures are kept for each of ten bands, 160 m to 10 m, and for up to eight levels on a band, the oldest giving way to a ninth. Nothing changes a transmission that is under way.

**A band and level never read starts low.** It starts from a figure of 8 W of full scale, which is more than a unit is expected to have. A band's first transmission at a level is therefore under the level, and the second is on it.

**Only a clean reading teaches.** A transmission that ended on a fault, or that had under a second of steady carrier, changes nothing.

**Nothing is kept past a stream.** An HL2 that streams again may be another unit, or the same unit on another supply, so every band and level starts low again. The figures are not in the settings file either.

**A level is as true as the meter.** The meter is the N2ADR board's calibration (**The codec**), which no wattmeter has checked on this unit. This is the calibration Quisk leaves to the operator, who turns each band's level down until a 50 Ω load shows 5 W, "to avoid driving the power amp too hard" ([the designer's page for the board](https://james.ahlstrom.name/hl2filter/)).

### When the forward reading is low

The amplitude does not follow a reading up without limit. A reading that says full scale is under 3 W means one of three things: the meter reads low, the filter board is one the calibration is not for, or the unit is weak on that band. The amplitude then stops where that least figure would give the level, and the console line and the sidekick's log say `power reads low: drive held`.

For a level of 3 W or more that amplitude is full scale. So if it is the meter that reads low, and not the amplifier that is weak, more goes out than was asked for, up to all the unit has.

The operator is told:

1. The station keeps what the last transmission to read low read, with its band and level. It keeps one such reading, because a figure for every band and level is static RAM the station does not have.
2. The config reply carries it as `hl2_tx_low_mw`, beside the cap, for the band the station is on at the level it holds, and 0 otherwise.
3. The radio bar reads **TX power low**, in amber, with what was read and what was set ([webapp_operate.md](webapp_operate.md), **The radio bar**).

The warning stays until a transmission there reads as it should, the level or the band is changed, or the stream restarts.

Two more rules bound the amplitude. Where the level is more than full scale gives, full scale is sent and no more. A reading that says more than expected is always followed down.

### Power and SWR

The power and SWR of a transmission are means over its steady carrier: from 50 ms after the first tone plays until the last tone sample is handed over. Neither the ramps nor one bad reading is in them, and a latch that trips at 100 ms still leaves a reading. Quisk's SWR is from a mean of readings too, begun afresh at key-down.

Two means are taken, for two uses:

- **The mean over the whole steady carrier** is what a transmission reports, what teaches the next transmission its amplitude, and what the forward latch judges.
- **The mean of the last whole quarter second**, 95 readings, is what is shown while the transmission lasts. Before there is a whole quarter second, it is the mean of what there is. The short mean exists because a Tune carrier is watched while a tuner is adjusted, and a mean over half a minute of carrier would lag the antenna by most of that time (`host_test_hl2_tx`).

Both are shown where a QMX's are. Under the forward power that the standing-wave latch reads from (**The transmit session**), neither is shown.

### Tune

Tune is a carrier through the same transmit session. It arrives by the one operation that is every radio's Tune, which callers reach through `radio_control_set_tune()` ([radio.md](radio.md), **How it works**). Operate's Tune and the pulse of the amplifier prime ([radio.md](radio.md), **Prime an RF-sensing amplifier on a band change**) both reach the session there and nowhere else.

To the session a carrier is a transmission like any other: the waveform with one tone throughout (**The transmit session**), at a dial plus the tone the caller asks for.

- Operate's Tune goes out on the dial of the channel it was pressed on. That may be any band the station listens to that is not receive only.
- The prime goes out on the dial of the transmission it is for.

Off the first receiver's band, the low-pass is moved for the carrier as it is for a reply there (**Safety**, 12).

Being an ordinary transmission, a carrier gets everything a message gets:

- It is checked against the low-pass in line.
- It is keyed ahead of its RF by the same rule as a message, Min TX delay or the HL2's own need. The key comes the hand-over time after the carrier is asked for.
- It is sent at the amplitude its level last read on that band.
- It is ended by everything that ends a message: both latches, a hot board, the TX-inhibit input, a gap, a lost stream.

### Tune's level

A Tune carrier goes out at the Transmit power setting, and at no more than 0.5 W.

A carrier is for reading an antenna, adjusting a tuner, or letting an amplifier sense its band. None of those wants the station's whole output held for half a minute. The cap is therefore the least of the station's levels at which this unit's SWR reading is true, not the most the station has. It was found the way the QMX's Tune % was ([radio.md](radio.md), **QMX SWR Tune over CAT**), and the figures are in **Measured**, below.

**It is the reflected power that has to be read.** With nothing reflected, the reverse power word rests at 8 to 15, which the calibration reads as half a milliwatt. Under that floor (**Measured**, below) the SWR reading is pulled toward about 1.2 from either side: a good load reads high and a mismatch reads low. At an SWR of 1.3 the reading is true from about a quarter watt.

**At a setting under that cap, Tune's SWR is not to be trusted,** and Settings says so beside Transmit power. The evidence is one unit, two bands and one SWR. A better match than 1.3 reflects less, and needs more power to read as true: an SWR of 1.1 reflects 1.1 mW of 0.5 W. There the error is bounded by what a dummy load reads high, 0.06.

**The level is held like any other.** A Tune carrier's level is one of the station's levels, so the forward reading holds it. A carrier long enough to teach (**Holding a level to the forward reading**) sets that band's figure for the level. The prime's half second is too short.

### The amplifier prime's carrier

The amplifier prime's carrier is lower than Tune's: the Transmit power setting, and no more than 0.1 W. A prime only has to be sensed, and through the amplifier it goes out a fifth as strong as it would at Tune's level. The cap is the least of the station's levels that a Micro PA100+ picked its band from (bench, 2026-12-18): that level switched it, 20 m to 40 m, as Tune's level did, and the bench level did not.

**How the latches stand for a carrier** depends on the level:

- At a setting of 0.5 W or more, a Tune carrier keeps the forward latch, and the standing-wave latch reads.
- At 0.1 W the standing-wave latch still reads a ratio of 3, which reflects a quarter of the power.
- At the bench level neither latch acts, as for a message there.

### How a carrier ends

A carrier lasts until its caller takes it off. Taking it off is the same stop that ends any transmission: a 5 ms ramp, the zeros, the hang.

Left alone, a carrier would end after its length, 31.5 s. That is longer than the 30 s the TX watchdog lets Tune hold a radio keyed, and a compile-time check holds the two in that order. A carrier is therefore always ended by its caller or the watchdog, never by its length.

**What the HL2 ends by itself ends Tune.** The main board's TX HUD tick asks the radio's status through `radio_control_tx_status()`. When the radio has stopped the carrier, Tune goes off, and the TX HUD carries the radio's reason for five seconds. A latch stays set until the next Tune press, CQ or reply (**When the HL2 ends a transmission by itself**).

**A carrier refused before it keyed is not left showing as on.** A latch still set, a hot board or a frequency with no filter refuses the carrier, and the Tune request answers with the reason.

**Where Tune is offered.** The web app offers Tune for an HL2 that can be keyed, on firmware that transmits on one, which it knows by `hl2_tx_max_mw` ([webapp_operate.md](webapp_operate.md), **The radio bar**).

### The SWR sweep

The SWR sweep is one carrier for each band, through the same session, moved from point to point while keyed ([radio.md](radio.md), **The SWR sweep on the main board**). The HL2 is given the sweep's radio operations as a QMX has them, in a table named `k_swr_io`, so the sweep's caps, Stop and the web app's page are the same for both radios. Two things differ:

- Where a QMX is asked over CAT, the HL2 answers from its session.
- Where a QMX is unkeyed and keyed again for every point, the HL2 is not. The table's `holds_key` flag tells the sweep so.

A band's carrier is one of Tune's carriers: one tone, at Tune's level, keyed ahead of its RF by the same rule as a message, through the low-pass built for it. Where a receiver on a higher band holds another low-pass in line, the carrier's low-pass is moved and read back first (**Safety**, 12).

The receivers are not moved. The transmit NCO places the carrier, as it places Tune's on a channel's dial, and each later point of the band moves that NCO while keyed. The T/R relay and the low-pass therefore switch once a band, not once a point, and a point takes about 0.3 s. This was decided after a sweep keyed a point at a time clicked both relays at every point (maintainer, 2026-12-18).

The carrier comes off in three cases, so that no relay moves under RF and no carrier runs out its length:

- **At the band's end.**
- **Before a point another low-pass is built for.** The carrier is taken off first, and the next is begun once the old one has played out.
- **After 48 points.** The sweep takes the carrier off and keys again, which is 15 s and under a carrier's length (**How a carrier ends**).

### Where a sweep's carrier sits

The carrier sits at the point's frequency and 32 Hz up. At the top of what a low-pass is built for, which is a band's upper edge, it sits from that far below the point up to it. Both edges of a band are therefore points (`host_test_hl2_proto`).

A frequency no low-pass is built for is answered the way a QMX answers one outside its bands. The sweep therefore skips a band with no low-pass, 6 m, and keys nothing there.

### A sweep point's reading

The reading is the session's, and is of the point in hand alone (`host_test_hl2_tx`):

1. The 57 readings after the key or a move are passed over, 0.15 s, because the HL2's power words take that long to follow a move (**Measured**, below).
2. The mean of the readings after those is given once there are 19 of them, 50 ms.
3. No reading is given under the forward power that the standing-wave latch reads from.

The sweep takes three readings and reports their median, as on a QMX. A sweep's carrier leaves a console line that reads `HL2 sweep`, one for each band, and the SWR in it is the band's mean.

### The latches and a sweep

The standing-wave latch and the forward latch do not trip on a sweep's carrier (maintainer, 2026-12-18; `host_test_hl2_tx`). A high reading is the sweep's result. A Tune carrier on 30 m into an antenna for 20 m and 40 m read 5.6 and latched the station in 0.2 s (bench, 2026-12-18), so a latch would end a sweep at the first band the antenna is not cut for. The exposure is small: Tune's level at most, for the short time a point takes.

Everything else ends a sweep's carrier as it ends any carrier: heat, the TX-inhibit input, a gap, a lost stream, the filter read-back, the TX watchdog, Stop. A carrier the radio ended by itself ends the sweep.

Two conditions refuse a sweep before it starts:

- a latch that is already set;
- Transmit power at the bench level, which the meter does not read.

**A carrier whose sweep stopped asking is taken off by the session,** 1.5 s after its last point was begun, whatever became of the main loop's sweep.

**The sweep under one carrier a band has not run on a radio:** [TEST_PLAN.md](../TEST_PLAN.md), **Pending**. What has run, by hand and a point at a time, is in **Measured**, below.

### When the HL2 ends a transmission by itself

What the HL2 ends by itself reaches the scheduler through `radio_control_tx_status()`. In every case the transmission is not counted, and no try is charged. What happens next depends on the cause:

- **The standing-wave latch** stops the station at once: the CQ ends and every QSO is parked. Nothing transmits until the operator calls CQ, replies or presses Tune, which clears the latch. The radio bar reads **Stopped: high SWR**.
- **The forward latch** stops the station the same way, and is cleared the same way. The radio bar reads **TX aborted**, "no forward power read".
- **Anything else**, such as a hot board, samples that fell behind or a lost stream, re-arms the entry for its next slot. A second in a row stops the station, as two trips of a QMX's SWR-protection lock do.

The operator's CQ, reply or Tune press does not clear a latch in the first 5 s after the stop, and clears it only once the web app has asked ([radio.md](radio.md), **SWR protection trips on a QMX**, Stop on a repeat).

A refusal before keying is not an ending: it skips the slot with its reason, uncounted, as "CAT not ready" does.

### The receiver while keyed

The receiver hears its own transmitter. While the HL2 is keyed, its gain is therefore taken to the least, −12 dB, through register 0x0e, which is written with the other transmit registers. Quisk does the same by default (**Facts**, The LNA). Receive's gain setting is untouched, and is back when the HL2 unkeys.

ADC clipping while keyed, and for the same 200 ms after the last keyed packet that a dial change waits out, does not step receive's LNA down (**Receive**). The LNA never steps back up, so a step taken for the station's own transmitter would be lost for good. The console line counts the keyed packets that said the ADC clipped.

No decode runs on a slot the station transmits in ([decode.md](decode.md), **Deaf by overlap**).

### The console line

A transmission leaves one console line when it ends: `HL2 tx` for a message and `HL2 tune` for a carrier. A carrier ended by its caller reads `taken off`. The line gives, in order:

- the level it was set to, and the amplitude that level took, in decibels under full scale;
- how long before RF it keyed;
- packets keyed, and tone samples sent;
- how late it started, and the longest gap between keyed packets;
- the FIFO's least and most;
- the two power codes as means over the steady carrier, and whether the words read swapped;
- watts and SWR;
- the PA's current;
- the highest temperature;
- how many keyed packets said the ADC clipped.

The supply's volts times those amps is the most the watts can be. That is the one check on the power reading that needs no wattmeter.

The line also goes to the sidekick's log when the transmission ended on a fault, started late or read low.

### Not measured: what a flash write costs a transmission

A sector erase can stall both cores for tens of milliseconds. The QSO log is written as the RR73 or 73 that ends a QSO is handed over ([logging.md](logging.md), **The store on the main board**), which can be as little as the hand-over time before the key.

- A stall there that makes the first tone more than 30 ms late means that transmission never keys ("samples fell behind"). It goes out in its next slot.
- A stall of more than 30 ms while keyed ends the transmission.

Both fail safe. Every transmission's console line gives its longest gap and how late it started, so the bench's on-air QSOs measure the cost.

### Measured

**Tune's SWR against level** (2026-12-15, `tools/hl2_swr_levels.py` with the console recorded). Each figure is the mean of a whole FT8 transmission, and the 5 W reading is the reference.

| Load | Forward power | SWR read |
| --- | --- | --- |
| The operator's antenna, 20 m | 5 W | 1.32 |
| | 0.78 W | 1.31 |
| | 0.54 W | 1.30 |
| | 0.50 W | 1.30 |
| | 0.10 W | 1.25 |
| | 0.063 W | 1.22 |
| The operator's antenna, 40 m | 5.0 W | 1.34 |
| | 3.7 W | 1.34 |
| | 0.55 W | 1.34 |
| | 0.26 W | 1.33 |
| A dummy load | 7.2 W | 1.03 |
| | 0.5 W | 1.06 |
| | 0.1 W | 1.16 |
| | the bench level | 2.4 |

**The reflected-power floor:**

| Reflected power | Reverse code | Reading |
| --- | --- | --- |
| 5 mW | 52 | true |
| 1.2 mW | 18 | 0.07 low |

A band's first carrier at Tune's level, which starts low, was 0.26 W on 40 m and 0.33 W on 20 m: over the floor.

**What full scale puts out** (2026-12-15, a dummy load on 20 m). Every level was sent as its share of a 5 W full scale.

| Asked for | Read | Forward code |
| --- | --- | --- |
| 0.1 W | 0.096 W | 400 |
| 0.5 W | 0.59 W | 1,121 |
| 1 W | 1.31 W | |
| 2 W | 2.95 W | |
| 3 W | 4.74 W | |
| 4 W | 6.15 W | |
| 5 W | 7.21 W | 4,070, over the calibration's top point |

By those readings full scale was 4.8 W at the lowest level and 7.9 W at 3 W. A second receiver put the steps between the levels within about a decibel of the readings.

**An amplifier keyed from EXTTR** (bench, 2026-12-18, P4 `c4a97a1`, a Micro PA100+). With a Min TX delay of 50 ms, the HL2 keyed its own lead ahead of RF. The amplifier's relay was in before the first tone, and 3 W from the HL2 gave 56 W out, as the same amplifier gives on a QMX.

**Moving under a carrier** (bench, 2026-12-18). Tune's carrier at its cap was stepped 25 kHz every half second, six times, with the raw power words logged every 50 ms. The HL2 moved cleanly under the carrier.

| Load | What the words did at a step |
| --- | --- |
| A dummy load, 20 m and 40 m | Forward and reverse did not move |
| The operator's antenna, 7.074 to 7.199 MHz | The reverse word stepped down the antenna's curve: 82, 69, 56, 46, 39, 35. Forward stayed at 1015 to 1034 |

On the antenna, the reading taken at a step was still the old frequency's, the reading 50 ms later was most of the way, and by 150 ms it had settled. The transmit FIFO's depth did not change at a step.

**The sweep's points by hand** (bench, 2026-12-18, Tune's carrier, a point at a time):

| Load | Frequency | SWR read |
| --- | --- | --- |
| A dummy load | 20 m and 40 m, repeated | 1.1 |
| A dummy load, Transmit power at 0.1 W | | 1.2 |
| The operator's antenna | 14.000 MHz | 1.3 |
| | 14.074 MHz | 1.2 |
| | 14.340 MHz | 1.2 |
| | 7.000 MHz | 1.5 |
| | 7.074 MHz | 1.3 |
| | 7.290 MHz | 1.2 |

The 0.1 W row is the floor again: under Tune's cap a good match reads high (**Tune's level**, above), and the sweep's page says so.

A sweep keyed a point at a time read the antenna the same on 40 m and 20 m that day, over 31 points, with no latch. Its carriers were too short to teach the band's level, and ran at 0.24 and 0.32 W.

**In the code**

| What | Where |
| --- | --- |
| The backend, its table of operations and its lock | `poe_p4/main/hl2_radio.cpp`; `RADIO_CONTROL_HL2`, `components/radio_control/include/radio_control.h` |
| Handing over a whole transmission | `radio_control_begin_cpfsk_tx()`, `components/radio_control/radio_control.cpp` |
| Beginning a message's session, at the level in force | `op_begin_cpfsk_tx()`, `hl2_radio.cpp` |
| Ending a transmission, and taking a carrier off | the backend's `end_tx` operation, `op_end_tx()`, which `op_set_tune(false)` calls, `hl2_radio.cpp` |
| The key ahead of RF: one rule for every radio | `tx_key_to_rf_ms()`, `components/radio_control/include/tx_timing.h` |
| The HL2's own lead, and its hand-over time | `key_to_rf_ms` and `handover_ms` in the backend's capabilities, `hl2_radio.cpp` |
| A late start on a whole tone | `tx_skip_tones_whole()`, `tx_timing.h` |
| The low-pass check, for a message or a carrier | `begin_waveform()`, `hl2_radio.cpp` |
| A low-pass not in line at the key | `Hl2TxFault::Filter`, `components/hl2_tx/include/hl2_tx.h` |
| Refusing a band change under a transmission | `sync_vfo()`, `poe_p4/main/porta_host.cpp` |
| Holding a dial change until RF is down | `kTxRfHoldUs`, in `stream()`, `poe_p4/main/hl2_transport.cpp` |
| The dial the transport has applied | `hl2_transport_dial()`, `hl2_transport.cpp` |
| The list of levels | `kStationHl2PowerMw`, `components/station/include/station.h` |
| Refusing a write of the setting | `station_hl2_power_refusal()`, `components/station/station.cpp` |
| A saved level over the cap | `station_hl2_power_in_force()`, `station.cpp` |
| The figures kept by band and level | `Hl2TxLevels`, `hl2_tx_band()`, `kHl2TxLevelsKept`, `hl2_tx.h` |
| The amplitude for a level | `hl2_tx_level_amplitude()`, `components/hl2_tx/hl2_tx.cpp` |
| What a transmission teaches the next | `hl2_tx_level_note()`, `hl2_tx.cpp` |
| The starting figure, the least figure, and the least carrier that teaches | `kHl2TxFullStartMilliwatts`, `kHl2TxFullLeastMilliwatts`, `kHl2TxLevelMinReadings`, `hl2_tx.h` |
| The low reading kept, and sent to the web app | `hl2_tx_level_low()`, `hl2_tx.cpp`; `hl2_radio_tx_low_mw()`, `hl2_radio.cpp` |
| Forgetting every figure when a stream starts | `hl2_radio_stream()`, `hl2_radio.cpp` |
| The steady carrier, and the short mean shown | `kHl2TxPowerSettleMs`, `kHl2TxRecentReadings`, `hl2_tx.h`; `hl2_tx_power_swr()`, `hl2_tx.cpp` |
| Tune and the prime, as one operation of the backend | `op_set_tune()`, `hl2_radio.cpp` |
| The calls that reach it | `radio_control_set_tune()`, `radio_control_set_prime()`, `radio_control.cpp` |
| Tune's dial, and the prime's | `tune_carrier_on()`, `prime_carrier_on()`, `porta_host.cpp` |
| A carrier's key ahead of RF | `tune_start_to_rf_ms()`, `tx_timing.h` |
| The caps on Tune's level and the prime's | `kTuneMaxMilliwatts`, `kPrimeMaxMilliwatts`, `hl2_radio.cpp` |
| Ending Tune when the radio ends its carrier | `porta_p4_tx_hud_tick()`, `porta_host.cpp` |
| The sweep's operations, and the flag for a held key | `k_swr_io`, `hl2_radio.cpp`; `radio_swr_io_t` and its `holds_key`, `radio_control.h` |
| Moving the carrier to a point | `sweep_set_frequency()`, `hl2_radio.cpp` |
| Where a point's carrier sits | `hl2_n2adr_carrier_low_hz()`, `components/hl2_proto/hl2_proto.cpp` |
| A point's reading | `hl2_tx_sweep_point()`, `hl2_tx_sweep_point_swr()`, `hl2_tx.cpp` |
| A sweep's carrier trips no latch | `Hl2TxRequest::sweep`, `hl2_tx.h` |
| Refusing a sweep before it starts | `sweep_refusal()`, `hl2_radio.cpp` |
| Taking off a carrier whose sweep stopped asking | `kHl2TxSweepHoldMs`, `hl2_tx.h` |
| The radio's stop, as the scheduler handles it | `radio_control_tx_status()`, `radio_control.cpp`; `tx_radio_stopped()`, `poe_p4/main/tx_scheduler.cpp` |
| Clearing a latch on the operator's CQ or reply | `radio_control_clear_tx_latch()`, `radio_control.cpp` |
| The receiver's gain while keyed | `hl2_tx_lna_register()`, `hl2_proto.cpp`; `kHl2TxReceiveGainDb`, `hl2_tx.h` |

## Safety

This section lists the protections around an HL2 transmission. They are the safety items of the HL2 epic ([knpp](../roadmap/hl2-support.md)), as built. Most of them are policy in one component, `components/hl2_tx`, which holds the transmit session and the low-pass sequence.

**None has run on a radio: row [abkw](../roadmap/hl2-support.md#abkw)**, the row for the bench checks that transmit owes. Each item's bench check is in [TEST_PLAN.md](../TEST_PLAN.md), **Pending**, or in **Unverified** where the bench cannot provoke it.

The items keep their numbers, because other sections and comments in the code cite an item as "**Safety**, 12". Items 1, 2 and 12 are stated in a line here and in full in the subsections that follow.

1. **Transmit is built into every image, and a release waits on its bench checks** (maintainer, 2026-12-15). What holds a station back is its Transmit power setting (**The build switch**, below).
2. **The standing-wave latch is ours, and so is the forward latch.** The HL2 has no standing-wave protection, and Quisk has neither latch (**The two latches**, below).
3. **The power cap is the build's**, `CONFIG_HL2_TX_MAX_MILLIWATTS`. What it refuses, and how a saved level over it is read, are under **Transmit**, Transmit power: the setting and the cap. The cap is checked again as each transmission begins. Because the setting is held by the HL2's forward reading, the cap is on watts read from a band's second transmission at a level onward, since the first starts low. No transmission is stopped for reading over the cap.
4. **Never written:** a PTT hang of 31, the watchdog's switch, and the rest of what **The codec** refuses. Neither encoder writes them (`host_test_hl2_proto`).
5. **Stream loss.** The session stops handing out keyed packets the moment the stream is lost or the task that writes its packets falls behind, and the HL2's PTT hang then unkeys the radio. A main board that resets or loses power sends nothing, which is the same thing to the HL2. Both cases rest on the gateware's two dead-man layers (**Facts**), which are read from its source and not yet timed.
6. **A runaway transmitter** is bounded by the TX watchdog ([radio.md](radio.md), **The TX watchdog**). An HL2 transmission is keyed through `radio_control_begin_tx()` like any other, and its Tune carrier through `radio_control_set_tune()`, so each key is noted and timed there (`host_test_radio_control`).
7. **A filter write that fails.** The N2ADR's relays are written through the HL2's config register, which is written again every fifth downstream packet, in turn with the other registers (**The transmit session**). A band change's write, the one receive depends on, is not read back when it is made, and a transmission on the band of a lone receiver moves no relay (**Transmit**). The write a transmission does depend on, the low-pass moved for the lower of two bands, is read back before the key, and so is a byte that a band change wrote (item 12).
8. **The bench procedure** is in [TEST_PLAN.md](../TEST_PLAN.md), **Pending**: milliwatts into a dummy load first.
9. **A signal no low-pass is built for is refused** (**Transmit**). The test is a filter's coverage, not a band plan.
10. **A gap in transmit samples ends the transmission** (**The transmit session**). The gap is never filled, and no keyed packet follows it.
11. **Who may key it:** [system.md](system.md), **Who may key the transmitter**, and **The link**.
12. **Several receivers, one low-pass, moved for a transmission on a lower band and read back before the key** (**Moving the low-pass for a lower band**, below).

### The build switch (item 1)

`CONFIG_HL2_TRANSMIT` is on by default, so CI's images carry transmit. The first release to carry it is not cut until the Pending rows that gate it have passed ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Cutting a versioned release**). What holds a station back is its setting: Transmit power starts at the bench level (**Transmit**), so an HL2 puts out nothing more until its operator sets it.

The switch reaches the code as a constant, `kHl2TransmitBuilt`. Because it is a constant, a build with the switch off drops the transmit path and everything behind it: the image holds no code that can set MOX or write a transmit register. Such a build also selects no radio backend for an HL2 (`RADIO_CONTROL_NONE`).

The proof is a count of symbols in the ELF. This command prints 0 with the switch off, and 30 with it on:

```
riscv32-esp-elf-nm -C poe_p4/build/poe_p4.elf | grep -ci "hl2_tx\|gfsk_tx\|hl2_encode_tx_packet\|hl2_radio"
```

### The two latches (item 2)

Both latches are station policy of ours. Once one trips, nothing transmits until the operator clears it.

- **The standing-wave latch** ends a transmission into a bad match. Its numbers are in the table of **The transmit session**, and `host_test_hl2_tx` holds it with either power word taken as forward. Its reaction time on a radio is not measured: it is set by how often the HL2 reports power while keyed.
- **The forward latch** stops a transmission that the standing-wave latch could not have protected: one whose forward power reads as nothing (**The transmit session**; `host_test_hl2_tx`).

**Neither trips on an SWR sweep's carrier,** for the reasons under **Transmit**, The latches and a sweep. A latch that is already set refuses a sweep all the same, and every other stop in this list ends one.

### Moving the low-pass for a lower band (item 12)

With receivers on two bands or three, the low-pass in line is the highest band's (**Receive**). A transmission on that band, or on a band that shares its low-pass, such as 30 m beside 20 m, moves nothing. A transmission on a lower band needs the low-pass built for it in line first.

For such a transmission the transport runs one sequence, declared in `hl2_filter_seq.h`. The sequence starts at the hand-over, when the scheduler hands the transmission to the radio, at least 60 ms before the key (**Transmit**, Timing: the key ahead of the first tone):

1. The transmission's filter byte goes out in a packet of its own.
2. The board's relay driver is read back, through register 0x3d, until it holds that byte.
3. 20 ms pass for the relay contacts.
4. The byte then counts as in line.

The session keys only with the byte in line. Otherwise it never keys: the transmission ends with "TX filter not ready", and the scheduler sends it in a later slot, as after any refusal.

**No relay moves under RF.** The byte does not change from step 4 until 200 ms after the last keyed packet. Then receive's byte is written and read back the same way. While the sequence runs, the stream is not replaced and no other filter change is sent. The other band listens through the lower low-pass from the hand-over to the restore, which are slots it is deaf in anyway.

**Nothing is handed over until the sequence is over.** The scheduler and the amplifier prime both wait for it, because a transmission handed over while a low-pass is held or being put back cannot have its low-pass in line by its key. The case that showed this was found on 2026-12-18: an amplifier prime's carrier on 40 m beside 20 m, and a CQ handed over as the carrier ended, which never keyed ([radio.md](radio.md), **Prime an RF-sensing amplifier on a band change**).

**The read-back is the fail-safe, and the latches are the backstop.** A transmission on a lower band depends on a fresh relay write, which a transmission on a lone receiver's band (item 7) does not. The read-back is the fail-safe for that write. The forward and standing-wave latches are the backstop behind it, because a read-back shows that the driver holds the byte, not that a contact closed.

**A byte that a band change wrote is read back by the next transmission.** When receive's byte changes within a stream, the new byte is written but not read, and it does not count as in line. The next transmission then runs the same sequence for its byte, even when that byte is receive's and no relay moves, and keys only once the byte has read back. The byte a stream starts with counts as in line without a read.

Each move ends with a console line, `HL2 low-pass 0x.. for a transmission, 0x.. back`, with its packets and reads.

### Transmit packets with several receivers (item 12)

The transmit packets carry every receiver's NCO in turn beside the transmitter's, in the rotation of registers under **The transmit session**. They are paced by the samples received per receiver, so the HL2's transmit FIFO keeps its depth at any number of receivers. Both behaviours are host-tested.

A change in the number of receivers waits until RF is down. A reply to a decode on either band goes out on that band ([autoseq.md](autoseq.md), **The station's channels**).

### Measured

All three runs were on the air on 2026-12-17. The read-back's timing in receive, measured the same day, is in **Facts**, The N2ADR filter board.

| Run | Result |
| --- | --- |
| 40 m with 20 m listened to, an antenna, 2 mW and then 5 W | Eight transmissions on 40 m, each whole and on time. Each left `HL2 low-pass 0x44 for a transmission, 0x48 back: in line after 12 packets, 2 reads`, with no read differing, dropped or unanswered. 20 m decoded in every slot between them, and a QSO completed. A transmission on 20 m with 40 m listened to moved nothing. |
| 40 m beside 80 m, 5 W, the higher band | Seven transmissions whole and on time, and two QSOs completed. The FIFO's depth, flat at 1,760 with one receiver, moved within 1,600 to 1,856, since a receive packet brings 72 samples of each receiver (144 in all) and a transmit packet holds 126. |
| 40 m with 20 m listened to, 5 W | Two QSOs on 20 m, FT4 and FT8, with nothing moved, and one on 40 m with the low-pass moved and read back for each transmission. Each was logged on its band. |

Not measured: the second harmonic with the low-pass moved, against a lone receiver's ([TEST_PLAN.md](../TEST_PLAN.md), **Unverified**: HL2 transmit's spectrum).

**In the code**

| What | Where |
| --- | --- |
| The build switch, and the power cap | `CONFIG_HL2_TRANSMIT`, `CONFIG_HL2_TX_MAX_MILLIWATTS`, `poe_p4/main/Kconfig.projbuild` |
| The switch as a constant | `kHl2TransmitBuilt`, `poe_p4/main/hl2_radio.h` |
| No backend for an HL2 with the switch off | `RADIO_CONTROL_NONE`, chosen in `radio_select_apply()`, `poe_p4/main/radio_select.cpp` |
| Keying a transmission and a Tune carrier, each timed by the TX watchdog | `radio_control_begin_tx()`, `radio_control_set_tune()`, `components/radio_control/radio_control.cpp`; `host_test_radio_control` |
| The low-pass sequence | `components/hl2_tx/include/hl2_filter_seq.h`; `host_test_hl2_filter_seq`, against a model of the gateware's I2C bus |
| Starting the sequence at the hand-over | `hl2_transport_tx_filter()`, `poe_p4/main/hl2_transport.cpp` |
| The contacts' settle time, and the hold before the byte is put back | `kHl2FilterSettleMs`, `kHl2FilterHoldMs`, `hl2_filter_seq.h` |
| Waiting for the sequence before a hand-over | `hl2_transport_filter_idle()`, `hl2_transport.cpp`; the radio's `radio_control_tx_settled()`, `radio_control.cpp` |
| A changed receive byte, unread until a transmission reads it | `hl2_filter_seq_set_rest()`, `hl2_filter_seq_in_line()`, `components/hl2_tx/hl2_filter_seq.cpp` |
| Pacing transmit packets by the samples received | `hl2_tx_packets_due()`, `components/hl2_tx/include/hl2_tx.h` |

## Gateware

The gateware is the HL2's FPGA image, and the station is tested on one: the standard `hl2b5up_main`, version **74.2** (`883a338`), which has four receivers and a transmitter.

- 74.3 changes only DHCP and address handling. It exists only as a testing release in the gateware's repository (`74p3`, `f0247d4`), not on its Releases page.
- The receive-only variants cannot transmit: `cicrx` with 10 receivers, `6rx` with 6, and `4000` with 5.

The radio drawer shows the version the HL2 answered discovery with, so that a report names it. The main board puts the version in the config reply as `hl2_gw`, and the drawer shows it in a row labelled **Gateware**, marked untested when it is not 74.2.

**In the code**

| What | Where |
| --- | --- |
| The version from the discovery reply | `hl2_transport_gateware()`, `poe_p4/main/hl2_transport.cpp` |
| `hl2_gw` in the config reply | `porta_host_config_snapshot()`, `poe_p4/main/porta_host.cpp` |
| The drawer's row, and its test | `hl2GatewareRow()`, `webapp/app/op_radio.js`; `webapp/tests/test_hl2_gateware.js` |

## Facts

This section records what the code takes as given about the radio. The facts are read from the [HL2 wiki](https://github.com/softerhardware/Hermes-Lite2/wiki), the gateware's source, the openHPSDR documents and other clients. The gateware is `softerhardware/Hermes-Lite2` at `41d75b8` unless another commit is named. A citation from Quisk, hl2_tcp or the wiki names its source.

The facts inform the code. The wire contract is the codec's header and the golden frames in `host_mock/hl2_golden/` (**The codec**).

### Where this station differs from Quisk

**Where the gateware does not decide, Quisk does** ([AGENTS.md](../../AGENTS.md), **Operating notes**). Quisk is the reference for how a client drives the radio and for everything about the N2ADR board, because the board's designer wrote it. It was read at `jimahlstrom/quisk` `96c7d12` (2026-12-08).

This station differs from Quisk by choice in four places. They are recorded here so that nobody "fixes" them back.

- **Output is set by the samples, with the drive register left at its top step.** Quisk does the reverse: full-scale samples, and the register's sixteen 0.5 dB steps set per band (`SetTxLevel()`, `hermes/quisk_hardware.py:667`). The register's whole range is 7.5 dB, which cannot reach the bench level. A level is also held to the HL2's forward reading (**Transmit**), where Quisk leaves each band's level to the operator and a dummy load.
- **The transmit buffer is 40 ms of latency and 12 ms of hang.** Quisk writes 10 and 4 (`hermes_tx_buffer_latency`, `hermes_PTT_hang_time`, `quisk_conf_defaults.py:430`), which are also the gateware's defaults. This station's values are longer because its sender has stalled for longer than a PC's (**The transmit session**).
- **What ends a transmission is ours.** Quisk has no standing-wave trip and no temperature stop, and it counts a buffer that ran dry without stopping for it (`quisk.c:3685`).
- **Listen's signal meter reads dBm at the antenna, with the gain taken off** ([listen.md](listen.md), **The page**). The next subsection has the detail.

### The signal meter's full scale

Listen's meter takes full scale in the stream to be +16 dBm at a gain of 0 dB. The gain that is set comes off the reading, since Listen moves the gain by itself.

Quisk shows decibels under full scale, and S units from a constant that is not the HL2's (`correct_smeter`, `quisk_conf_defaults.py:1317`). It takes no gain off for an HL2: `CorrectSmeter()` returns at once (`n2adr/hl2_hardware.py:56`). Quisk's figure for the level is what ours is too: true power in the filter's width against a full-scale tone (`quisk.c`, its graph's FFT; `help.html`).

The +16 is not from Quisk or from this bench. It comes from two operators with signal generators, read on 2026-12-24:

| Source | What it showed |
| --- | --- |
| AB8WU, hermes-lite group, 2023-08 | An S9 signal, with the generator's level taken to be −73 dBm, read −88.7 to −89.0 dB in Quisk at a gain of 0 dB on 80 to 20 m with the N2ADR board, and −90.5 without it. The reading tracked the gain within about 1 dB up to +33. |
| AetherSDR issue 7842, 2026-12 | −73 dBm read 12 dB low in a client that assumes +3. |

Two other clients assume other figures, piHPSDR +14 and Thetis +20. Neither figure is measured on an HL2.

### Discovery, and who gets the stream

- Discovery is `EF FE 02` plus 60 zero bytes, broadcast to UDP port 1024. Byte `0x0A` of the reply is the board ID, which is `0x06` for an HL2. Source: the wiki's [Protocol](https://github.com/softerhardware/Hermes-Lite2/wiki/Protocol) page; gateware `ethernet/network.v:428`.
- **Port 1025 is a command side channel, not a second IQ client.** IQ goes to one host: whichever sent to port 1024 last while the radio was stopped. Source: `dsopenhpsdr1.v:317`–`:325`; `network.v:717`–`:728`.
- **Protocol 1 has no authentication.** Any host can stop the radio, and the next host to send while it is stopped gets the stream. Source: `ethernet/ip_recv.v`, `udp_recv.v`, `network.v:686`.
- **`radio-utils-emu` is not a faithful HL2.** It has two receivers, Hermes-style telemetry and up to 32 clients, and no watchdog or PTT hang. It is a smoke-test peer only. Source: [docs.rs](https://docs.rs/crate/radio-utils-emu/latest).

### Frames

A packet is a 1032-byte UDP payload: `EF FE 01`, an endpoint, a sequence number, and two 512-byte frames. Each frame is `7F 7F 7F`, five control bytes, and samples.

- The sequence number is 32 bits on the wire, but the HL2's receive stream counts it in 20. It therefore wraps to 0 every 1,048,576 packets, which is 45.6 min of one receiver.
- Receive is 24-bit I/Q per receiver plus a 16-bit mic word, which gives ⌊504 / (6N + 2)⌋ samples per frame for N receivers.
- Transmit is 16-bit L/R and then 16-bit I/Q, 63 samples per frame. The HL2 has no audio codec, so L/R are zeros.

Source: openHPSDR USB_protocol V1.60; `software/ft8/rx4000.py:115`; `usopenhpsdr1.v:89`.

### Keying, the transmit FIFO and the dead-man layers

**A frame's transmit samples are taken only when its MOX bit (C0[0]) is set,** and the bit rides with them into the transmit FIFO. A frame with MOX clear adds nothing. Source: `dsopenhpsdr1.v:297`, `:351`–`:370`.

**The transmit FIFO holds 4,096 samples,** which is 85 ms at 48 kHz. When it is full it drops writes until it is down to 1,024 samples. Its status byte is a recovery flag and the top seven bits of the count, in units of 32 samples. The flag is set whenever the FIFO is empty or refusing writes between two samples, so it reads 1 all the time nothing is sent and means something only while keyed. Source: `fifos.v:52`–`:116`.

**The first sample with PTT at the FIFO's head turns transmit on:** the T/R relay and the PA's bias. The HL2 then waits the buffer latency (register 0x17 [6:0], in ms) before playing, so the FIFO fills to that depth and RF starts that long after the first sample arrived. **When the FIFO runs empty it holds the last sample** for the PTT hang (register 0x17 [12:8], in ms) and then unkeys, so a transmission has to end on zeros. A stop command, or the watchdog, ends transmit at once. Both fields of register 0x17 outlast a client: the next client inherits them. Source: `radio_openhpsdr1/radio.v:925`–`:1056`.

**Two layers unkey a radio whose client goes quiet.** The first is the PTT hang: PTT is a bit on every transmit sample, so when samples stop, the hang runs and the radio unkeys. A hang of 31 is software PTT and never unkeys by itself ([issue #178](https://github.com/softerhardware/Hermes-Lite2/issues/178)). The second is the watchdog, which clears `run` and PTT after 4,096 ticks with no downstream packet. Bit 7 of the start command, or register 0x39, disables it. Source: `radio.v:935`–`:1047`; `dsopenhpsdr1.v:128`, `:399`, `:409`.

**The watchdog's switch is reset by every start command.** A start with bit 7 clear turns the watchdog back on, whatever an earlier client did. Register 0x39 [27] with [26:24] = 1 turns it off, and with [26:24] = 0 turns it on. Source: `dsopenhpsdr1.v:395`–`:412`.

### Registers 0x09 and 0x00

**Register 0x09** holds the drive in [31:28], which is the AD9866's transmit gain; VNA mode in [23]; PA on in [19]; and, in [18], the T/R relay disabled when the PA is off. With the PA on, the board's RF switch is on the PA's path in receive too. Transmit is on only while `run` is set, the external TX-inhibit input is not asserted, and the board is not over temperature. Source: `control.v:211`–`:214`, `:357`–`:365`; `ad9866ctrl.v:134`.

**The gateware stops transmit above 55 °C** and allows it again below 50 °C, with the fan's logic. Register 0x00 [11], which puts band volts on the fan's pin, bypasses all of it. Register 0x00 [16] is the PA's EER mode, not a PA enable. Source: `control.v:600`–`:645`; `radio.v:269`–`:274`.

### The LNA

Register 0x0a with bit 6 set gives a gain of −12 to +48 dB. With the bit clear it gives the Hermes-style −12 to +20 dB. ADC overload is reported in address 0's C1[0]. Source: the wiki's Protocol page, "LNA Gain".

**While transmitting,** register 0x0e [15] enables a separate gain for as long as the HL2 is keyed. Bit [14] is its direct mode and [13:8] its code, as in register 0x0a. When it is not enabled, the gain stays at receive's, except under the gateware's CW keyer, which takes it to the least. Quisk enables it at −12 dB by default ("Use -12 for Pure Signal"). Source: gateware `ad9866.v:137`–`:152`; Quisk `hermes/quisk_hardware.py:649` (`ChangeTxLNA()`), `quisk_conf_defaults.py:424` (`hermes_TxLNA_dB`).

### Telemetry and status words

The HL2 reports temperature, forward and reverse power, and PA current. They are in RADDR 0x01–0x02 of the stream and in bytes 0x1C–0x23 of the discovery reply. It reports no supply voltage.

- °C = (3.26 · code / 4096 − 0.5) / 0.01
- A = (3.26 · code / 4096) / 50 / 0.04 ÷ (1000 / 1270)

Watts come from a table for each hardware. Quisk's `HL2FilterE3` table is:

| Code | Watts |
| --- | --- |
| 25.87 | 0.002550 |
| 101.02 | 0.012752 |
| 265.29 | 0.050601 |
| 647.92 | 0.21646 |
| 1196.59 | 0.66548 |
| 1603.70 | 1.15572 |
| 2012.33 | 1.81189 |
| 2616.77 | 3.00858 |
| 3173.82 | 4.39274 |
| 3382.79 | 4.97913 |

The table's four entries above those are each the one before with the code times 1.1 and the watts times 1.21. They carry a square law on and are not measurements.

Quisk takes both codes to watts through a spline and takes the larger as forward. It computes Γ = √(rev / fwd), and shows SWR only from 0.05 W forward. Which word is forward depends on the N2ADR's sense transformer.

Source: the wiki's Protocol page; [Quisk](https://github.com/jimahlstrom/quisk) at `96c7d12`: `hermes/quisk_widgets.py:132`–`:182`, `quisk_conf_defaults.py:500`, `hermes/quisk_hardware.py:937`; [hl2_tcp](https://github.com/hotpaw2/hl2_tcp) `hl2_tcp.c:1001`.

**Each address's status comes every fourth frame.** Address 0's C1 is `000111`, then TX-inhibit input not asserted in [1] and ADC clipped in [0]. Each of addresses 0 to 3 comes every fourth frame, about 190 times a second with one receiver. The slow ADC behind temperature, power and current is read on every other response request while running. Forward power is its input 3, and reverse its input 0. Source: `control.v:261`, `:472`–`:475`.

**Byte 27 of the discovery reply is `resp_control`:** external CW key, PTT, EXTTR, internal T/R, `tx_on`, `cw_on` and a 2-bit clip count. Address 0's upstream C3 is the TX FIFO's `dsiq_status`: a recovery flag, and the FIFO's count in [6:0]. Source: `control.v:899`, `fifos.v:116` at `f0247d4`.

### I and Q on transmit

**Transmit I and Q are swapped into the up-converter** ("to give correct sideband out"). A tone above the carrier is therefore sent with Q the other way round from I = cos, Q = sin, as it is received. This is read from the source and not yet seen on the air. Source: `radio.v:1145`–`:1157`; `cpl_cordic.v:134`.

### The N2ADR filter board

**The filters are one byte,** sent over I2C to address 0x20, an MCP23008 port expander, from register 0x00 [23:17]. GP0 is unused, and GP1 to GP6 are bands 1 to 6. The bits of the byte are:

| Bit | Filter |
| --- | --- |
| b0 | 160 m low-pass |
| b1 | 80 m low-pass |
| b2 | 60/40 m low-pass |
| b3 | 30/20 m low-pass |
| b4 | 17/15 m low-pass |
| b5 | 12/10 m low-pass |
| b6 | The receive high-pass, in line when set |

No byte written is no transmit filter.

The sense of b6 is the designer's: "Bit 6 controls a 3 MHz high pass filter to reject strong AM broadcast band interference on receive. The high pass filter should be used on all bands except 160 meters", and "when transmitting … the high pass filter is switched out by the hardware". Quisk's table for the board sets b6 on 80 m to 10 m and clears it on 160 m. In the netlist the high-pass relay, K7, is driven from a NAND (U5) of b6 and the HL2's INTTR, which does not say which way the contacts are wired.

Source: the wiki's Protocol page, "Filter Selection"; [the designer's page for the board](https://james.ahlstrom.name/hl2filter/); Quisk `quisk_conf_defaults.py:509` (`Hermes_BandDict`); [the N2ADR board's netlist](https://github.com/softerhardware/Hermes-Lite2/blob/master/hardware/companions/n2adr/n2adr.net).

**The power sensor is after every filter,** between the filters' output and the antenna connector. It is a one-turn link through a 10-turn toroid, two Schottky detectors and an op-amp, to the HL2's forward and reverse inputs. A reading is therefore of the antenna, whatever filter is in line.

**Each low-pass relay joins its resting contacts,** so with no low-pass selected the path is straight through, unfiltered. Nothing but our refusal (**Safety**, 9) keeps an unfiltered carrier off the air.

Source for both: the board's netlist, `hardware/companions/n2adr/n2adr.net` in `softerhardware/Hermes-Lite2`, read 2026-12-18: JP1, L3, the BAS40 pairs and the AD8692 between FilterOut and CN4; K1 to K6.

**The byte is written to the MCP23008 only when it changes.** A write that finds the I2C bus busy is dropped, and the next config register that differs from the last written value tries again. Source: `i2c_bus2.v:195`–`:207`.

**The MCP23008 can be read back.** The request is a command to register 0x3d, the second I2C bus, with:

- C1 0x07 (0x06 writes);
- the chip's address, 0x20, in [22:16];
- the chip's register in [15:8];
- C0's request bit 7 set.

The answer is an upstream frame's control bytes with C0 bit 7 set and [6:1] 0x3d. The first byte read is in C4, then C3, C2 and C1. Read at the chip's register 0x09, the bytes are the pins (C4), the output latch (C3), the direction (C2, 0x00) and the polarity (C1, 0x00). A read needs the stream running and is not gated on transmit. Quisk reads other chips this way (`hermes/quisk_hardware.py:1086`), never the filter board. Source: `i2c_bus2.v:182`–`:189`, `:287`–`:306`, `control.v:469` at `883a338`; the wiki at `af3c81a` says an answer comes within 5 ms.

**A read that meets the gateware's filter write is dropped, and answered with its request bytes, not an error.** The wiki says an error comes. An echo has 0x07 in C1 and the address in C2. Two rules in the code follow from this: the read is not sent in the packet that carries changed filter bits or the one after (`kHl2FilterReadGapPackets`, `components/hl2_tx/include/hl2_filter_seq.h`), and the answer's payload is checked, which tells an echo from an answer (**The codec**). Three more facts bound the read:

- **An absent chip answers too,** with whatever the bus read, since the gateware ignores a missing acknowledge. What that is has not been looked at on a radio.
- Only one request may be outstanding.
- A read can delay the gateware's filter write by one round of the config register, and never lose it.

Source: `i2c_bus2.v:151`, `:190`–`:208` at `883a338`.

**Measured on a radio** (2026-12-17, gateware 74.2 with the N2ADR board, in receive):

| What | Result |
| --- | --- |
| C1 to C4 of an answer | `00 00 <byte> <byte>`, the byte last written |
| A read answered, with one receiver | 2.0 to 2.3 ms after the request, over 23 reads |
| A read answered, with two receivers | 0.9 to 2.3 ms, over 17 reads |
| Reads dropped | None |
| A byte changed from 0x44 to 0x42 and back | Read back new 10.4 to 13.2 ms after its write, seven times each way |

### The operator's unit

The operator's HL2 runs gateware 74.2, with `BOARD` 5, 4 receivers, and no static IP stored. Its discovery reply, with the MAC zeroed, is the golden frame `host_mock/hl2_golden/discovery_reply_2026-10-30.hex`.

The reply's byte map follows from the gateware: an offset is 9 + 0x32 − the case label (`rtl/usopenhpsdr1.v:250`–`:306`).

| Offset | Holds |
| --- | --- |
| 2 | Status: `02` stopped, `03` running |
| 3–8 | MAC |
| 9 | `VERSION_MAJOR` |
| 10 | `0x06` |
| 13–16 | The EEPROM static IP |
| 19 | Receivers |
| 20 | Bandscope bits and `BOARD[5:0]` |
| 21 | `VERSION_MINOR` |
| 27 | `resp_control` |
| 28–29 | Temperature |
| 30–31 | `fwdpwr` |
| 32–33 | `revpwr` |
| 38 | `tx_buffer_latency` |
| 40 (low five bits) | `ptt_hang_time` |

Four notes on this unit:

- **Transmit settings at power-on:** `tx_buffer_latency` is 10 ms and `ptt_hang_time` 4 ms, which are 74.2's defaults in source (`usopenhpsdr1.v:108`–`:109` at `883a338`). The wiki gives 20 ms and 12 ms, which are the wiki's alone.
- **The watchdog cleared `run` about 43 s** after our last downstream packet (an Ethernet pull, one sample, ±1 s). Until then the HL2 answered discovery as running. After its link returns it answers nothing, ARP included, for about 16 s: 46 s from the pull to streaming again.
- **One receiver at 48 kHz is about 383 packets/s.** The main board saw 0 gaps in 404,000 packets (2026-11-03).
- **Discovery while running:** the source does not gate discovery on `run`, but a broadcast while the HL2 streamed got no reply, with SparkSDR and again with no other client (epic [knpp](../roadmap/hl2-support.md), **Open**).

## Scored against jt9

The HL2's receive chain is judged by comparing our decoder with `jt9`, the decoder inside WSJT-X, on the same samples. One tool, `tools/hl2_record.py`, records the HL2 on a computer, driving it as the P4 drives it, and writes one I/Q WAV per slot per receiver. A second, `tools/decode_bench/score_ab.py`, scores the slots with our decoder and with `jt9`, run with `--center-hz 1500 --iq-flag=--negate-q`.

The result: the HL2's receive chain costs the decoder nothing measured. On every band but a crowded one, our decoder finds the share of `jt9`'s decodes that it finds on the QMX's I/Q.

### Measured

| Run | Band | Our share of `jt9`'s decodes |
| --- | --- | --- |
| Band survey, 2026-11-04 | Every band up to about 22 decodes a slot | 62–75%; on the QMX's I/Q it is 68% on 15 m |
| Band survey, 2026-11-04 | Crowded 20 m | 48%, the plateau the QMX showed too |
| Four receivers at once through a day, 2026-11-05 | 20 m | 52.6%, the same plateau where a band is crowded |
| Four receivers at once through a day, 2026-11-05 | 10, 15 and 40 m | 61–64% |

The survey's figures per band, and how it was run, are in [the corpus's README](../../tools/decode_bench/corpus/hl2-2026-11-04/README.md). The four-receiver day is in [that corpus's README](../../tools/decode_bench/corpus/hl2-2026-11-05/README.md).

## A capture beside the P4

The P4 decodes the HL2 while a computer between them captures the same packets. The P4's decodes and the host's are then compared on identical slots, and the host can decode those slots again under any setting. The capture is receive only: nothing on the computer talks to the radio.

Two tools do the work. `tools/hl2_pcap.py` cuts the capture into the slot WAVs and manifest that `hl2_record.py` writes, by the capture's timestamps. `tools/decode_bench/capture_ab.py` scores them. The run of 2026-11-06 is in [the corpus's README](../../tools/decode_bench/corpus/hl2-capture-2026-11-06/README.md).

### Keeping the link private

The computer bridges its two Ethernet ports, with the HL2 on one and the P4 on the other, and captures on the bridge:

```
tcpdump -i br-hl2 -w FILE udp src port 1024
```

A capture is about 1.5 GB an hour. On Linux the bridge is an `nmcli` bridge with no address on it (`ipv4.method disabled`, `ipv6.method disabled`). A switch's mirror port does the same job.

The computer's network connection moves to Wi-Fi meanwhile. A network profile that claims one of the ports, such as one for `hl2_record.py`, has to be off, or it takes the port from the bridge.

### Cutting slots where the P4 does

The P4's clock is not UTC. Its decode sync holds it about 0.5 s behind, where signals start ([time.md](time.md), **Where it settles**). Slots cut on UTC end their decode window half a second before the signals do: the host's `dt` read +0.4 to +0.8 where the P4's read −0.7 to 0.0. The option `--start-offset-s 0.7` cuts the slots where the P4 does.

### Scaling before 16 bits

On a quiet band the HL2's channel comes out of the front end with the band noise under one LSB of a 16-bit WAV. The host then loses the weak decodes that the P4, which decodes floats, keeps: 40 decodes at −13 to −20 dB in 48 slots on 12 m. `capture_ab.py` therefore scales each slot to −24 dBFS first.

### Measured

The host matches the P4. At the P4's decode budget:

| Band | Slots | Messages both decoded | The P4 alone | The host alone |
| --- | --- | --- | --- | --- |
| 12 m | 47 | 178 | 3 | 4 |
| 20 m | 83 | 1,874 | 78 | 78 |

The difference on 20 m is what is left of the alignment: the P4's offset moves with each sync step.

## Why not

Approaches turned down, and why.

- **A host main board on a home computer.** It runs `jt9` and four bands with room to spare, but it needs a third main board (shared station logic, an OS seam for decode, two API servers, pairing on the host), and it stays home.
- **Two clients on the HL2, or SparkSDR beside us as a live reference.** Protocol 1 sends IQ to one host, and port 1025 carries none. Recorded slots are scored against `jt9` instead.
- **WSJT-X, SparkSDR or RigPi as the station.** They lose our autoseq, log and phone UI. RigPi (MIT, read at `hlnurse/rigpi-sdr` `7c0c913`) has no HL2 client, does receive-only FT8 on one band, and lets anything on the LAN drive the radio.
- **Receive-only gateware for more receivers.** It cannot transmit.
- **A DHCP server on the main board.** The reasons are under **The link**.
