# HL2 support (epic knpp)

The Hermes-Lite 2 (HL2) as a second radio on the P4, beside the QMX: receive, then transmit, at home, then in the park. Rows: [abkw](#abkw), [kgyh](#kgyh) ([ROADMAP.md](../ROADMAP.md)). Receive on one band has shipped: how it works is [hl2.md](../architecture/hl2.md). Transmit is built behind a build switch that is off, and has not run on a radio ([abkw](#abkw)). Several HL2 bands at once is epic [u8mc](several-channels.md)'s several-HL2-bands slice.

## Goal

Operate FT8 from an iPhone anywhere in the house, asynchronously, on the home station (HL2, N2ADR filter board, antenna), and the same station in the park for POTA. The HL2 is the station's several-band radio: up to four receivers, each a source of channels that epic [u8mc](several-channels.md) decodes and operates.

## Constraints

* **One codebase, one main board.** The P4 stays the only main board ([main_board.md](../architecture/main_board.md)); the HL2 is a second `radio_control_ops_t` backend, and the sidekick and web app serve the phone as they do today.
* **The QMX station is unchanged.** A P4 running the QMX decodes and transmits exactly as today; the recall floors and `tx_e2e` goldens hold.
* **Offline in the park** ([system.md](../architecture/system.md), constraint 1): everything runs over the sidekick's AP.
* **Each QSO on the air is a WSJT-X QSO** ([AGENTS.md](../../AGENTS.md), **WSJT-X is the on-air standard**).
* **Transmit ships off,** behind **Safety** below.
* **Our own code.** Written from the protocol documents and the gateware's behaviour; nothing copied from Quisk (GPL) or another client. Their formulas are facts we cite.
* **An amplifier is in scope** (maintainer, 2026-12-15, after the first QSOs: yes to the Min TX delay and the band-change prime on an HL2). What the station does for one is the station's, by one rule for both radios: the Min TX delay is built, the band-change prime follows Tune (**Parity**), and the HL2's protections then watch the amplifier's input, not the antenna.
* **Out of scope:** SOTA (on a summit the QMX station wins on weight and cabling); a host main board on a computer.

## Decided

* **Feature parity with the QMX station is the goal.** Every operator-facing feature works on the HL2 as it does on the QMX, or this file says why not (**Parity**). A feature that differs only because the HL2 has no front panel is not a gap.
* **A private link,** built for receive ([hl2.md](../architecture/hl2.md), **The link**), and what makes transmit safe to add: Safety 11.
## Design

### Backend

* **Radio control:** built, as a `radio_control_ops_t` table of the HL2's own ([hl2.md](../architecture/hl2.md), **Transmit**; [radio.md](../architecture/radio.md), **TX timing on a QMX**, its last bullet).
* **The web app** changes only where the radio does: its name, the drawer, and a latch's stop on the radio bar ([webapp.md](../architecture/webapp.md), **The radio bar**). Power and SWR show where the QMX's do.

### Receive

* **As a source of several channels** (epic [u8mc](several-channels.md), [xhk6](several-channels.md#xhk6)): four receivers, each on its own band; FT8 and FT4 on one band are two front-end instances on one receiver, as one receiver does now ([hl2.md](../architecture/hl2.md), **Receive**). The N2ADR receive filter serves every receiver, so it is set for the highest band listened to (as Quisk does), and ADC overload is counted per slot and reported as the source's reason when it rises.

### Transmit

* **One transmission at a time,** on the channel epic [u8mc](several-channels.md) chooses. It sets the HL2's TX NCO and the N2ADR transmit filter for that channel; no receiver moves.
* **The waveform, its timing and the session that keys it** are built and host-tested, and wired into the firmware where transmit is built in ([hl2.md](../architecture/hl2.md), **The transmit waveform**, **The transmit session**, **Transmit**). ft8_lib's encoder is held to WSJT-X's `ft8code` and `ft4code` ([ft8_lib.md](../architecture/ft8_lib.md), **Against WSJT-X's `ft8code`**).
* **The samples ride packets the P4 already sends,** and a transmission does not share the cores with a decode. Receive answers every packet from the HL2 with one of ours, about 383 a second, each with room for 126 transmit samples and today carrying zeros ([hl2.md](../architecture/hl2.md), **Facts**; [main_board.md](../architecture/main_board.md), **Ethernet**): transmitting fills them and adds no stream. A decode starts late in its slot and ends near the boundary, our first tone is 0.5 s after it, and a channel decodes no slot of its own that we transmit over ([decode.md](../architecture/decode.md), **Deaf by overlap**), so with FT8 alone or FT4 beside it nothing is decoding while we are keyed. Two things are left to measure on the bench: the hand-off, since a transmission waits for the previous slot's decode and one that ends 200 ms late, as measured with both channels on ([decode.md](../architecture/decode.md), **FT4**), leaves about 250 ms to choose the message, encode it and start the lead-in; and the stream with no gap while keyed, beside the receive work that goes on.
* **PTT before RF:** built: the operator's Min TX delay or the HL2's own 60 ms, whichever is more, by the rule a QMX is keyed by ([hl2.md](../architecture/hl2.md), **Transmit**). Whether 60 ms is enough for the T/R relay and the PA's bias is the bench's to say.
* **The filter:** built as a refusal, not a write. The low-pass a signal needs is the one receive already has in line for the dial, so no relay moves for a transmission, and a signal it was not built for is not sent (Safety 9). Once several receivers share one filter (**Receive**), the highest band's, a transmission on a lower band is refused by the same rule until this is designed.

### Safety

Each item as built is in [hl2.md](../architecture/hl2.md), **Safety**; what each still owes is the bench ([TEST_PLAN.md](../TEST_PLAN.md), **Pending**). Item 7 is not built.

1. **Transmit is off by default,** a build switch (`CONFIG_HL2_TRANSMIT`) that no release sets. Enabling it in a release, and where the operator's switch then lives, is decided only after the bench procedure (8) has passed and is recorded in [TEST_PLAN.md](../TEST_PLAN.md).
2. **SWR protection in the client.** Γ = √(P_rev / P_fwd), forward the larger reading. Evaluated only above a minimum forward power (Quisk uses 0.05 W); K consecutive readings over the limit trip it; it latches transmit off until the operator resets it in the web app. Power from a calibration table, Quisk's `HL2FilterE3` until this unit is calibrated.
3. **A power cap:** output is the operator's setting, made by the samples' amplitude with register 0x09's drive [31:28] at its top step, and held to the setting by the HL2's own forward reading from one transmission to the next; a compile-time maximum caps every setting.
4. **Never sent while transmit is enabled:** a PTT hang of 31, or either watchdog-disable bit. The codec refuses to encode them, host-tested.
5. **Stream loss** relies on the gateware's two dead-man layers ([hl2.md](../architecture/hl2.md), **Facts**), and the bench proves them: pull the cable and reset the P4 mid-transmission into a dummy load; record how long RF takes to stop, and the watchdog's period.
6. **A runaway transmitter** is bounded by the TX watchdog ([radio.md](../architecture/radio.md), **The TX watchdog**), which times a key noted in `radio_control`: the HL2's transmit notes its key there, or it is not watched.
7. **A filter write that fails stops the transmission.**
8. **The bench procedure:** a dummy load through an attenuator; occupied bandwidth against WSJT-X's; harmonics and spurs through each band's LPF; RF start and stop against the slot boundary.
9. **A signal no N2ADR low-pass is built for is refused** (maintainer, 2026-12-14, in place of a band table): before key-down the backend checks the TX NCO plus the audio offset, and the signal's bandwidth, against the bands each low-pass is built for, and against the filter in line. It is a filter's coverage, which keeps harmonics inside the board's design, not a band plan: where in a band one may transmit stays the control operator's to know, as on a QMX.
10. **A gap in transmit samples ends the transmission.** The P4 never fills a gap with samples carrying PTT: that would hold the transmitter keyed and defeat the gateware's first dead-man layer. If the writer falls behind by more than a set time, or the TX FIFO's recovery flag (address 0's C3) reports it ran dry, the transmission stops, PTT drops, and the slot is counted and marked unclean. Host-tested against a stalled writer. No browser heartbeat: transmission is autonomous by design, so the station-side bound is item 6.
11. **Who may key it:** the pairing token guards our API, not the radio. Protocol 1 has no authentication, so anything that can send the HL2 a packet can stop, start or key it, and anything that restarts it takes our stream (seen as stream loss). Hence the private link; the phone's path stays through the sidekick, behind the token ([system.md](../architecture/system.md), **Who may key the transmitter**).

## Parity

Every feature the QMX station has, against what the HL2 needs for it. **Fits**: the design above covers it. **Work**: a known build with a named challenge. **Open**: feasibility not yet known. **None**: nothing to build, and why.

| Feature (QMX today) | On the HL2 | |
|---|---|---|
| Decode FT8 from I/Q through the front end | One receiver through the same front end (**Receive**). | Fits (built) |
| FT4 (receive beside FT8 shipped on both radios, [decode.md](../architecture/decode.md), **FT4**; replies beside FT8 shipped on a QMX, [autoseq.md](../architecture/autoseq.md), **The slot cycle**) | Receive: two front ends on the one receiver ([hl2.md](../architecture/hl2.md), **Receive**). On transmit, BT 1.0. | Receive built; transmit fits |
| Transmit: the QMX makes the tones from `TA` | The P4 makes the waveform and fills the packets it already sends, 381 a second, with no gap allowed (Safety 10); no decode runs while it is keyed (**Transmit**). The hand-off from a late decode, and the stream's margin while keyed, are unmeasured. | Work ([abkw](#abkw)) |
| Band change: `FA`, and the QMX's own filters | NCO plus the N2ADR byte, both ours, re-chosen on every band change; its relays click. The receive filter is shared once several receivers run (**Receive**). | Fits (built) |
| Power and SWR while transmitting (`PC;SW;`, slot bar) | Forward and reverse telemetry through a calibration table. Which word is forward on this unit, and how often telemetry refreshes while keyed, are unread; until calibrated, the watts are Quisk's table, not this unit's. | Work ([abkw](#abkw)) |
| SWR protection: the QMX's own latch, which the P4 reads (`SR;`, `amp_swr_guard`) | The HL2 has no latch of its own that we found, so the client latch (Safety 2) is the only one. Its reaction time is set by the telemetry rate and must be measured on the bench, not assumed. | Work ([abkw](#abkw)) |
| Tune: SWR Tune (`MD8;`) at the QMX's Tune %, SWR shown, ended by a trip | A carrier from the P4 at a Tune drive level of ours (the HL2 has no Tune %), SWR from telemetry, ended by the client latch, which is the QMX's Tune stop on high SWR ([radio.md](../architecture/radio.md), **SWR protection trips on a QMX**) built in. A continuous carrier needs the TX watchdog's Tune cap ([radio.md](../architecture/radio.md), **The TX watchdog**) and the stream-loss dead-man. At low drive the forward power may be under the latch's minimum, so the latch may not see a bad antenna. | Work (later slice) |
| SWR sweep: per point `FA`, `MD8;`, `SW;`; the QMX refuses frequencies outside its configured bands | Per point: NCO, the band's LPF, a short carrier at sweep drive, telemetry, unkey; or stay keyed across a band and move the NCO, if the HL2 retunes while keyed. Unknown: telemetry settling time after keying or retuning, and T/R relay wear from keying per point. `radio_swr_io_t` is QMX-shaped (`MD8`, `SW`) and becomes "carrier at f, read SWR". The filter's coverage (Safety 9) replaces the QMX's own refusal of out-of-band points. The sweep's Tune-% label ([radio.md](../architecture/radio.md), **The SWR sweep on the main board**) becomes our sweep drive. | Open (later slice) |
| Prime an RF-sensing amplifier on a band change | Out of scope with the amplifier. If it returns, it is a 500 ms Tune. | None |
| Radio bar: **CAT** and **Audio** ✓/✕ | The HL2's chip states (no link, silent, busy, found, streaming, lost; **Receive only**) and the slot bar's receive cues ([webapp.md](../architecture/webapp.md), **The slot bar's receive cues**). Getting started quotes **CAT** and **Audio**, so the site audit applies when this ships. | Fits (built) |
| **Radio firmware** in the drawer (`VN;`), and the warning before 1.04.010 | The gateware version from the discovery reply, in the drawer, marked untested off 74.2 ([hl2.md](../architecture/hl2.md), **Gateware**). | Fits (built) |
| Read-back and pushed state (`IF;`, `AI2;`): **Put it back** / **Use it** when the radio moved | No front panel, so the HL2 is only where we set it. Its "radio moved" is another client holding the stream (Protocol 1), shown as **busy**; a lost stream is **Stream lost**. | None; the fault is built |
| Setting the radio's clock (`can_set_time`) | The HL2 has no clock. | None |
| The IQ-mode probe at link-up (`Q9`) | The HL2 is always I/Q. | None |
| Bands offered from the radio (the QMX's: its band table, [radio.md](../architecture/radio.md), **The QMX's settings, read at link-up**) | The HL2 covers 160–10 m. Which bands may transmit follows the N2ADR filters, and whether the board can be detected (the MCP23008 read-back, Open) is unknown; if not, it is a setting. Listen-only bands are per radio, in the radio's section of the settings file ([main_board.md](../architecture/main_board.md), **The settings file**). | Open |
| Per-radio settings ([main_board.md](../architecture/main_board.md), **The settings file**) | Identity is the MAC from discovery ([radio.md](../architecture/radio.md), **The radio's identity**). | Fits |
| Receive gain: none to set on a QMX | The LNA starts at +20 dB and steps down 3 dB a second while the ADC clips, never back up within a stream; on 80 m at night it settled at +11 dB. Stepping back up would gain nothing measured ([hl2.md](../architecture/hl2.md), **Receive**). | Fits (built) |
| Frequency accuracy: the QMX's own reference | The HL2's reference sets every NCO. An error of a few ppm is tens of Hz on 10 m, within FT8's search but visible in `df`; unmeasured. A correction is per radio, in the radio's section of the settings file ([main_board.md](../architecture/main_board.md), **The settings file**), if one is needed. | Open (Later) |
| Listen on the phone (row [fc6w](ideas.md#fc6w)): the QMX demodulates | The front end already makes upper-sideband audio, so listening on the FT8 window is nearly free; other modes need demodulators of ours. | Work ([fc6w](ideas.md#fc6w)) |
| Field power from one bank | 12 V for the HL2; its receive and transmit current unmeasured. | Work ([kgyh](#kgyh)) |
| TX watchdog ([radio.md](../architecture/radio.md), **The TX watchdog**), AP decoding (row [qauk](../ROADMAP.md#qauk)), autoseq, the log | Independent of the radio; the log names the HL2. | Fits |
| The simulator: a fake QMX behind `sim_station` | The codec is held by golden frames from this unit (built). A fake HL2 behind `sim_station`, so receive, transmit and safety run in `host_mock` end to end, is not built. `radio-utils-emu` stays a smoke test, not a model. | Work (Later) |
| Heat: the QMX's own business | The HL2 reports its PA temperature. FT8 keys about half the time, so a temperature cutoff becomes a safety item, its limit to be set from the bench. | Work ([abkw](#abkw)) |

**Lands in:** each row with the slice named in its last column. When the epic ends, every row still None or not at parity becomes a **Differences from the QMX** list in `hl2.md`, one line each with its reason (no Tune %, no clock, no front panel), so a reader does not file them as bugs.

## Children

Only the next child is a row in the index ([ROADMAP.md](../ROADMAP.md)); none is yet: [abkw](#abkw) is next, and the rest wait here, in order.

* <a id="abkw"></a>**abkw: transmit, barefoot.** Waveform, PTT lead, filter, the power setting and its cap, SWR latch, stream loss, the filter-coverage refusal, transmit off by default. **Built and host-tested, behind the build switch; nothing has run on a radio.** Left: the bench, and what it changes. **Done-when:** which telemetry word is forward on this unit, read while transmitting; the bench procedure (Safety, 8) passes into a dummy load and is recorded in TEST_PLAN; then a QSO on the air at 5 W (field). **Lands in:** `hl2.md` (**Transmit** and **Safety** are there as built: each item gains its bench result, and every number the bench changes); radio.md (TX timing beside the QMX's, there as built); webapp.md (power and SWR for the HL2, once calibrated on this unit); TEST_PLAN (the bench procedure's result); the site, what is verified on the air.
* <a id="kgyh"></a>**kgyh: in the park.** After [abkw](#abkw). AP mode with the HL2, field power measured, listen-only bands (the settings file holds them per radio, [main_board.md](../architecture/main_board.md), **The settings file**). **Done-when:** a POTA activation on the HL2 station, with the power draw recorded (field). **Lands in:** main_board.md (**Field power** with the HL2); `hl2.md` (its current draw).

**Later** (slices not yet rows; grooming makes each one a row when it is next):

* **The HL2 against the QMX on a split antenna:** one antenna through a passive 2-way splitter into both radios (the same loss into each), recorded on the same slots with `tools/hl2_record.py` and `tools/qmx_record.py` side by side. The same station's SNR on both, slot by slot, is their relative sensitivity with the band taken out; decodes only one radio makes, and losses beside a strong signal, show the rest. Receive only: neither radio may transmit into the splitter. A scorer that pairs stations across the two, on top of `tools/decode_bench/score_snr.py`. Different days on one radio each cannot answer this: the band changes more between days than the radios differ. Lands in `hl2.md` and the corpus's README.
* **`jt9` on a capture beside the P4:** the capture and the P4 against the host are built ([hl2.md](../architecture/hl2.md), **A capture beside the P4**); left is `score_ab.py`'s `jt9` on the same slots, beside the P4's own network and CPU counters. Lands in `hl2.md` and the corpus's README.
* **Tune on the HL2,** after [abkw](#abkw) (**Parity**). Lands in radio.md (Tune beside **QMX SWR Tune over CAT**) and webapp.md, if the drive becomes a setting.
* **The SWR sweep on the HL2,** after Tune, once the settling and keyed-retune questions are answered. Lands in radio.md (**The SWR sweep on the main board**, with `radio_swr_io_t` generalised) and webapp.md (the drive in place of the Tune % label).
* **Frequency accuracy** measured, and a per-radio correction if it is needed (**Parity**). Lands in `hl2.md`.
* **A fake HL2 in the simulator** (**Parity**). Lands in the simulator's own docs and TEST_PLAN's Automated table.
* **Which bands transmit:** the N2ADR filters detected, or set (**Parity**, bands offered). Lands in `hl2.md`, and webapp.md where Settings offers the bands.

## Open

* **Discovery while running:** the source does not gate discovery on `run`, but a broadcast while the HL2 streamed got no reply, with SparkSDR and again with no other client.
* **LAN operation:** the HL2 on a home LAN, the P4 taking a DHCP lease first and link-local after. Not yet run on the bench: the P4 and the HL2 through a switch rather than the direct cable. Transmit only on a private link, or on a LAN too? Protocol 1 has no authentication (Safety 11), so anything on the LAN could key the radio.
* **A QMX and an HL2 at once:** channels from each (epic [u8mc](several-channels.md)), all decoding, a reply on any of them transmitted by the radio whose channel heard it. Needs a queue entry carrying its radio as well as its band, and one backend per radio in place of one selected backend.
* **The receive high-pass's loss on 80 m,** where it is in line: about 2.5 MHz at −3 dB is computed from the netlist, not measured. A signal generator, or b6 set and clear on alternate slots on 80 m.
* **Whether the MCP23008 reads back** over the HL2's I2C read, for Safety 7 ([abkw](#abkw)).
* **Bench instruments** for Safety 8: dummy load, attenuator, a second receiver or a spectrum analyser ([abkw](#abkw)).
* **The HL2's enclosure and I/O board** (before [kgyh](#kgyh)).
* **How the operator marks a band listen-only** for the antenna in use ([kgyh](#kgyh)).
* **Telemetry while keyed:** how often forward and reverse power refresh, which sets the client latch's reaction time ([abkw](#abkw)).
* **Retuning while keyed,** and telemetry settling after a key or retune (the SWR sweep).
* **Tune's drive level** against the latch's minimum forward power (Tune).
* **A temperature limit** for the PA ([abkw](#abkw)).

**Lands in:** each answer, as a measured fact with its source, in `hl2.md` with the child that settles it; an answer that changes the design edits **Design** here first.

## Why not

* **A second P4 for more bands:** worth designing only once one P4's capacity is measured; epic [u8mc](several-channels.md) keeps it as a direction.
* **RigPi's transmit guard and its zero-IQ fill** (`hlnurse/rigpi-sdr` `7c0c913`, MIT): its HackRF guard (a band list, one transmission, a time cap) informs Safety 9; its filling of missing audio with zero IQ is what Safety 10 forbids on an HL2, where samples carry PTT.

The rest of the epic's why-nots moved to [hl2.md](../architecture/hl2.md), **Why not**, when receive shipped.
