# Time: one soft clock, set by whatever knows UTC

FT8 and FT4 run on UTC. Every station transmits in slots that start on UTC boundaries, 15 s long in FT8 and 7.5 s in FT4, and the log's stamps and days are UTC dates. A clock that is grossly wrong produces no decodes, and nothing on the air can correct it. This document covers where the station's clock comes from, how it stays right, and what the station refuses to do without it.

Three ideas organise this area:

1. **One soft clock.** One value on the main board, which every task reads without a lock.
2. **Unset is a real state.** Until the clock is set, the station neither transmits a message nor logs a QSO.
3. **The browser sets, decodes nudge.** A paired browser sets the clock, and decode timing then trims it.

**Terms.** Slot, main board (the P4), sidekick, Port A, QSO, channel and the other terms every doc shares are defined in [system.md](system.md), **Terms**. This doc adds:

- A **soft clock** is kept in software, not in a clock chip, and is **unset** until something gives it the time.
- A **set** replaces the clock's time. A **nudge** moves it by a fraction of a second.
- The **ESP RTC** is the clock built into the P4 chip, as distinct from the soft clock.
- **DT** is the time shown beside a decode: how far its signal's start is from where the receiver expects it.
- The **Cardputer ADV** is an earlier main board that the project dropped ([main_board.md](main_board.md)).
- A **DS3231** is a battery-backed clock chip, and **BLE CTS** is Bluetooth's Current Time Service.

The flow, end to end: the main board boots with its clock unset and counts time from its uptime. A paired web app sends the phone's time when it loads and every few minutes after, and at once when the main board reports its clock unset. The sidekick passes the time to the main board over Port A, and the main board decides whether to apply the set, hold it, or disregard it. Once set, the clock times capture, transmission, the log and Port A events. From then on, each well-decoded FT8 slot measures how far its signals started from the slot's start. That measurement nudges the clock, and tells the set decision whether the clock is on its slots.

## One clock

Everything that needs the time of day reads it through one function, `rtc_now_ms()`. This section covers how the clock is held, what reads it, how it is set, and what the station does while it is unset. The component is `components/rtc_core/`.

### How wrong the clock may be

Decode tolerates only a couple of seconds of error, because the candidate search looks for a signal that starts between 1.6 s before and 3.2 s after capture starts (`time_offset` −10 to 20 blocks, in `ft8_lib`'s `decode.c`).

### How the clock is held

The clock is an epoch base plus the time that has elapsed on `esp_timer` since the base was set. It is held as one atomic value, UTC minus uptime, so every task reads it with no lock. A read never sees half a set, and a decode nudge never writes over a set. A host test pins both.

### What reads it

The readers of wall time are:

- the capture task, for its slot boundaries;
- the TX trigger and the tone schedule;
- the decode slot index;
- the log, for a QSO's ADIF `qso_date` and `time_on`, and for the name of today's day (`YYYYMMDD.adi`), which guards today's QSOs against a delete;
- Port A event stamps.

### Setting the clock

A set is a step, not a slew: it replaces the base. Every full set also mirrors the time into the ESP RTC.

### UTC throughout

The clock is UTC and nothing converts it. Where the code breaks a time into a date and time of day, it uses `localtime_r` for the log's date, time and day name, and `gmtime_r` for today's date, which marks a station already worked today. `localtime_r` gives UTC only because the device's time zone is never set, and the same would hold for `mktime`. Do not set a time zone.

### Unset is a real state

Until a source sets the clock, it reads uptime. Slot phase is then arbitrary, and decode does not work. The station treats this as a state, with four consequences:

- **Event stamps are 0.** A Port A event's stamp goes out as 0, which the web app takes as no time, so nothing shows a 1970 time.
- **Slot indexes are 0.** The slot index on a decode or an undecoded slot also goes out as 0. That includes a slot that began before the clock was set: an index whose start falls before the plausibility floor for a set (**Browser sync over Port A**, step 3) was counted on uptime. The web app dates such a batch by its arrival.
- **The TX trigger refuses an unset clock.** The slot is skipped and not counted, and the web app's radio bar reads Not keyed with "clock not set". The armed entry, the message autoseq has ready, goes out in its next slot once a browser has set the clock ([autoseq.md](autoseq.md), **The slot cycle**).
- **No QSO is logged.** It would be dated in 1970 ([logging.md](logging.md), **The store on the main board**).

Tune and the SWR sweep, which transmit a plain carrier, are not gated: a carrier has no slot.

**In the code**

| What | Where |
| --- | --- |
| The clock, and the atomic value behind it | `rtc_now_ms()`, `components/rtc_core/rtc_core.cpp` |
| The host test of reads, sets and nudges from several tasks | `host_mock/test_rtc_core.cpp` |
| Slot boundaries in the capture task | `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| The TX trigger and the tone schedule | `poe_p4/main/tx_scheduler.cpp` |
| A QSO's date and time, and no QSO logged while unset | `adif_log_qso()`, `components/qso_log/adif_logger.cpp` |
| The name of today's day | `today_qso_file_name()`, `poe_p4/main/porta_host.cpp` |
| Port A event stamps, 0 while unset | `rtc_epoch_secs_or_zero()`, `rtc_core.cpp` |
| Replacing the base | `rtc_seed_epoch()`, `rtc_core.cpp` |
| Mirroring into the ESP RTC, with `settimeofday` | `rtc_sync_to_esp_rtc()`, `rtc_core.cpp` |
| Whether the clock is set | `rtc_is_set()`, `rtc_core.cpp` |
| A slot index, or 0 for one counted on uptime | `porta_proto_dated_slot_idx()`, `components/porta_proto/porta_proto.c`; tested in `host_mock/test_porta_proto.cpp` |
| The TX trigger's refusal | `tx_start()`, `tx_scheduler.cpp` |

## Sources

This section lists what can change the clock, and says why the main board starts every boot without the time.

**The P4 at boot is always unset.** It has no clock chip, and it does not read back the ESP RTC it mirrors into. It therefore runs on uptime until a paired browser syncs it, which an open web app does within seconds.

| Source | Sets the clock | Precision |
| --- | --- | --- |
| **Browser sync** | Automatically while a paired web app is open (**Browser sync over Port A**, below) | milliseconds |
| **Decode auto-sync** | Never sets, only nudges (**Decode auto-sync**, below) | a capped step each slot |

Decode auto-sync removes the error a set leaves, once there is traffic to decode.

The DS3231, GPS, BLE CTS and manual-entry sources went with the Cardputer ADV (dropped 2026-10-02); `git log --diff-filter=D -- main/time` finds them.

## Browser sync over Port A

On the headless station the browser is the primary source of time, and has to be. The time travels in three steps, from the web app through the sidekick to the main board, and the main board decides every set in one function, `porta_host_set_clock()`.

### Why the browser

Every other source needs something a field station may not have. GPS needs a cap (an add-on module) and a view of the sky. A DS3231 must already have been set. Manual entry needs a keyboard. NTP on the sidekick needs internet, which is missing in exactly the field case where a cold radio will not decode until UTC is right. The phone knows the time without any of that.

### Step 1: the web app sends the phone's time

The web app syncs only when paired, that is, when it holds the station's token, because setting the clock is a write ([system.md](system.md), **Who may key the transmitter**). It syncs at these times:

- **On load, on pairing, and then every 3 minutes.** The sync rides the 5 s status poll, so there is no extra timer.
- **At once when the main board says its clock is unset**, at most every 10 s. The sign is a `SLOT_STATE` event, sent each second, that carries `t` 0. It means the main board restarted with the page open, or a set has not landed. Without this the main board would run on uptime until the next periodic sync.
- **3 s after a failure.**

The request body is `Date.now()` in milliseconds. There is no latency correction: the code's "round-trip halving" is computed before the request is sent, so the body is the time the request started.

A request that waits in a stalled sidekick therefore carries an old time. One set the clock 31 s back on 2026-11-07, which is why the main board decides each set (step 3).

### Step 2: the sidekick relays it

The sidekick's handler for `POST /api/time` encodes the time as a `PORTA_ACT_SET_CLOCK` action, with epoch seconds plus milliseconds. It returns the main board's ACK or NAK.

### Step 3: the main board decides

The main board first refuses any time before epoch 1,700,000,000. This is a plausibility floor, there because this is the one path that sets the clock with no human looking. It then decides the set by these rules, in order:

1. **An unset clock** takes the set as sent.
2. **Within 2 s of the clock**, nothing changes. A held step (rule 4) is dropped, because this set agrees with the clock.
3. **While decodes show the clock on its slots**, only a whole number of slots can be wrong. A step that is not a whole number of slots, to within 0.5 s, is **disregarded**. One that is applies as exactly that many slots.
4. **A backward step is held**, not applied, until the next set asks for the same step to within the gate of rule 2.
5. **A forward step applies**, because a stale set cannot move the clock forward.

Decodes show the clock on its slots when a slot of the station's channel in the last two minutes was clean, had four decodes or more, and had a median start within 0.5 s. Decode times measure the phase within a slot, not which slot it is, which is why rule 3 still allows a step of whole slots.

Rule 4 exists because a set that waited in a stall carries an old time, so it can only move the clock back. Such a set is a one-off: the next set, prompt, agrees with the clock and drops the held step. A clock that really runs ahead is confirmed by the next set, normally at the next periodic sync.

An applied set seeds the clock, mirrors it, and logs `clock set epoch=… (+N ms)` on the console. A set that is disregarded, held or dropped writes a `CLOCK` line to the console and the Port A log, so a stall is seen, not silent.

### Why the 2 s gate

The browser syncs on every page load and at every periodic sync. Acting every time would fill the log with entries about nothing changing. The gate also leaves decode auto-sync's sub-second offset alone.

The cost is that a set has no TX guard. It fires only when the clock is off by the gate or more, though, and a TX would be mistimed then anyway.

### The slot bar uses the phone's clock

The slot bar on the web app's Operate screen runs on the **phone's** clock (`Date.now()` modulo the slot period), not the main board's. The two differ by auto-sync's offset and are not reconciled.

**In the code**

| What | Where |
| --- | --- |
| The web app's sync | `autoSyncClock()`, `webapp/app/page.js` |
| The sidekick's handler | `post_time()`, `sidekick/main/host_link.c` |
| The main board's handler | `porta_host_set_clock()`, `poe_p4/main/porta_host.cpp` |
| The plausibility floor | `PORTA_CLOCK_FLOOR_SECS`, `components/porta_proto/include/porta_proto.h` |
| The decision, host-tested | `clock_set_decide()`, `components/decode_pipeline/include/decode_sync.h`; `host_mock/test_decode_sync.cpp` |
| Whether decodes show the clock on its slots | `decode_pipeline_phase_good()`, `components/decode_pipeline/decode_pipeline.cpp` |

## Decode auto-sync

Decode auto-sync trims the clock from the signals themselves, one small step a slot. The step is applied by `rtc_apply_decode_sync()`, on the decode task.

A slot nudges the clock when all of these hold:

- it is a slot of the station's channel, in FT8 ([decode.md](decode.md), **Channels**: FT8 on the band's standard dial while that is listened to);
- its capture was clean ([decode.md](decode.md), **The time budget**);
- it has more than three decodes.

The measure is the median `time_s` of the slot's decodes, where `time_s` is where a signal starts relative to the start of capture. If the median is more than 0.3 s from zero, the clock moves to cancel it: back when signals start late, forward when they start early. A step is capped at 320 ms per slot. An unset clock is not moved.

Each nudge also rewrites the ESP RTC, as a set on the main loop does. The two can cross and leave the ESP RTC holding the time from before a set, until the next nudge or set rewrites it. Nothing reads it back (**Sources**).

### FT8's slots only

When the station listens to FT4 alone ([decode.md](decode.md), **Channels**), decodes neither nudge the clock nor mark it as on its slots. The browser's set is then decided without slot snapping (**Browser sync over Port A**, step 3), as on a band with no decodes. FT4's start time is not measured here.

### It fixes fine error, never gross error

Auto-sync needs decodes, and a clock off by more than a couple of seconds produces none. Gross error needs a full set. What makes gross error visible is the slot bar's clock cue ([webapp_decodes.md](webapp_decodes.md), **The slot bar's activity trace**).

### Where it settles

This is derived from the code and is **unmeasured**.

FT8 transmitters start 0.5 s after the UTC boundary, and capture starts at the main board's boundary. A clock set exactly to UTC therefore sees a median of about that half second, plus any audio-path latency. Auto-sync pulls the clock back until the median is inside its threshold. After a browser set, then, the main board's clock runs a few tenths of a second **behind** UTC.

The consequences, all inferred:

- **Decode cuts less of a signal.** Capture starts roughly when signals do. The decode trigger at 13.28 s therefore cuts less of a typical signal than the "last ~0.5 s" figure in [decode.md](decode.md), which assumes a clock exactly on UTC.
- **A transmission starts on the board's slots.** The command that keys a QMX, `TX;`, goes out on the main board's slot boundary, and the first tone follows by the same half second, the start that WSJT-X, the reference FT8 program, uses. A QMX transmission therefore starts where the convention puts it on the board's clock, a few tenths of a second after that in UTC on a board that runs that late.
- **DT reads near zero.** The DT the web app shows is raw `time_s`, not WSJT-X's DT, which has the half second subtracted. It still reads near zero for a typical station, because auto-sync centres the median there.

To measure it, look at the DT spread on Operate during a busy slot. If the DTs cluster near +0.5, auto-sync is not running.

**In the code**

| What | Where |
| --- | --- |
| The step a slot asks for: the median, the threshold and the cap | `decode_sync_step_ms()`, `components/decode_pipeline/decode_sync.c` |
| Asking for it after each decoded slot | `components/decode_pipeline/decode_pipeline.cpp` |
| Applying the step and rewriting the ESP RTC | `rtc_apply_decode_sync()`, `components/rtc_core/rtc_core.cpp` |

## Why not

Sources of time that were turned down for the headless station, and why.

- **NTP on the sidekick.** It needs internet, and operating must not ([system.md](system.md), constraint 2). The phone supplies the same time with no network at all.
- **BLE CTS on the headless station.** The P4 has no BLE, and the phone reaches the station through the browser, which on iOS has no Web Bluetooth ([system.md](system.md), **Why not**). Browser sync does the same job with no pairing and no USB interruption.
