# Main board

The main board is the station: it drives the radio, decodes, transmits, runs autoseq and keeps the log. There is one main board, the M5Stack Unit PoE-P4 ("the P4", for its ESP32-P4 chip), and it runs with no screen or keys. This document covers its hardware, its tasks, its flash layout and settings file, firmware updates, Ethernet, USB, and what the board is like in the field and on the bench. How it fits with the sidekick and the phone is in [system.md](system.md), and radio control is in [radio.md](radio.md).

Three ideas organise this area:

1. **The main loop owns the station.** One loop on one core owns autoseq, the armed transmission and the radio. Every other task hands its work to that loop, so none of that state is locked.
2. **The operator's settings and log outlive everything.** Both live in one flash partition, which an update leaves alone and which is never formatted while it holds a file system.
3. **A restart is the costly operation.** A P4 restart can leave a QMX unreachable until someone switches the radio off and on. So there is one firmware image, the board switches the radio off before a restart it starts, and transmit is held off for a whole update.

**Terms.** The terms every doc shares (main board, sidekick, Port A, QMX, HL2, FT8 and FT4, slot, QSO, CQ, autoseq, dial, channel, PSRAM) are defined in [system.md](system.md), **Terms**. This document also uses:

- **Grove** is the four-wire cable that carries Port A, and 5 V to the sidekick.
- **CAT** is a radio's serial command set. A QMX carries it over USB as a **CDC** serial port, beside its **UAC** audio.
- The **N2ADR board** is the HL2's filter board, with a low-pass for each band ([hl2.md](hl2.md)).
- **Tune**, the **SWR sweep** and the **amplifier prime** are the three things besides a transmission that key the radio ([radio.md](radio.md)).
- **Host** and **PROG** are the board's two USB-C ports (**Two USB-C ports**).
- An **app slot** is one of the two flash partitions that hold a firmware image, and `storage` is the partition that holds the file system.
- An image **on trial** is a newly installed image, which the bootloader rolls back unless the board keeps it.
- A **wedged** QMX is one whose USB stops answering until the QMX itself restarts.

The flow, end to end. At a start the board checks its partition table, mounts its file system, loads the QSO log and the settings, starts the transport of the chosen radio and Port A, and then starts receiving.

Samples flow from the radio to an ingest task, which runs the receive front end and fills a sample ring. A capture task drains the ring into each channel's waterfall and queues each slot for a decode task. The decode task works with a helper that decodes one candidate ahead, and hands the slot's decodes to the main loop. The main loop runs autoseq on them, arms the next transmission, controls and keys the radio, logs QSOs, and sends decodes and status to the sidekick over Port A. In the other direction, commands, settings and firmware images arrive from the sidekick at a Port A reader task, which queues each frame for the main loop. Which core each task runs on is in **Tasks**.

```mermaid
flowchart LR
    radio["Radio<br/>a QMX over USB, or an HL2 over Ethernet"]
    sidekick["Sidekick<br/>and the web app behind it"]
    reader["Port A reader task"]
    subgraph core0["Core 0"]
        ingest["Ingest task<br/>reads the radio, runs the front end"]
        helper["Decode helper<br/>one candidate ahead"]
        loop["Main loop<br/>autoseq, the armed transmission,<br/>the radio, the log"]
    end
    subgraph core1["Core 1"]
        capture["Capture task<br/>each channel's waterfall"]
        decode["Decode task"]
    end
    radio -- "samples" --> ingest
    ingest -- "sample ring" --> capture
    capture -- "a slot to decode" --> decode
    decode -- "a candidate" --> helper
    decode -- "a slot's decodes" --> loop
    loop -- "control and keying" --> radio
    loop -- "decodes and status, over Port A" --> sidekick
    sidekick -- "commands, settings, firmware images" --> reader
    reader -- "frames" --> loop
```

**One main board.** A second main board, the Cardputer ADV, was dropped on 2026-10-02, and `git log --diff-filter=D -- main/main.cpp` finds its last tree. Decode, autoseq, transmit and Port A are shared components, not board code: logic that is not specific to this board's hardware goes in a component, where a host test can reach it. That rule is in [STYLE.md](../STYLE.md), **One main board**.

## P4 (M5Stack Unit PoE-P4, U213)

The P4 is the daily station. Headless is the only mode: the module has no display, touch or keyboard.

### The hardware

What the module has and lacks decides most of what follows in this document. Two of the build's settings in `poe_p4/sdkconfig.defaults` follow from it.

**The chip is an ESP32-P4, revision v1.3.** ESP-IDF treats P4 silicon before v3 as a separate hardware branch and defaults to v3 and later, whose bootloader refuses to boot on this board. The build therefore selects `CONFIG_ESP32P4_SELECTS_REV_LESS_V3`. The improvements of newer P4 silicon (400 MHz, better PIE) do not apply to it.

**Memory.** The module has 16 MB of flash and 32 MB of PSRAM. PSRAM is used only where code asks for it, so `malloc` stays in internal RAM. The waterfall (the spectrogram of each slot, which the decoder searches), the decode working sets and the capture path are static buffers in PSRAM. The capture path is the ingest ring and the FFT buffers. DMA buffers stay in internal RAM. Internal RAM holds the statics, the heap and some code, and its static part is budgeted at build time ([memory.md](memory.md)).

**No WiFi and no BLE.** The board pairs the P4 with an Ethernet PHY, the transceiver chip, and 802.3at PoE. Ethernet is used only when the radio is an HL2 (**Ethernet**), and PoE is not used. The phone reaches the station only through the sidekick ([system.md](system.md)).

**No RTC chip, battery gauge or GPS.** The clock is unset at every boot until the web app sets it from the phone's clock over Port A ([time.md](time.md)).

**Grove.** Port A to the sidekick is on the Grove connector's two signal pins, `G53` and `G54`.

**In the code**

| What | Where |
| --- | --- |
| The chip revision | `CONFIG_ESP32P4_SELECTS_REV_LESS_V3`, `poe_p4/sdkconfig.defaults` |
| PSRAM, used only where asked for | `CONFIG_SPIRAM` and `CONFIG_SPIRAM_USE_CAPS_ALLOC`, `poe_p4/sdkconfig.defaults` |
| A static buffer in PSRAM | the `EXT_RAM_BSS_ATTR` attribute |

### Tasks

The firmware is a handful of tasks on the P4's two cores. The main loop, in `app_main()`, owns everything that decides what the station does. The other tasks capture, decode and move bytes, and hand their results to it. This section says what each task does, why it runs where it does, and what the tasks share.

| Task | Core | Priority | What it does |
| --- | --- | --- | --- |
| The main loop, `app_main` | 0 | 1 | Owns the station's state; one pass every 10 ms |
| `porta_rx` | not pinned | 6 | Reads Port A and queues frames for the main loop |
| `audio_ingest` | 0 | 5 | Reads the radio and fills the sample ring |
| `decode_audio` | 1 | 4 | Capture: builds each channel's waterfall |
| `ft8_decode` | 1 | 3 | Decodes each slot |
| `decode_helper` | 0 | 1 | Decodes one candidate ahead of `ft8_decode` |
| `listen` | 1 | 4 | Streams audio during Listen |

#### The main loop

The main loop owns:

- autoseq, the slot cycle and the armed transmission;
- the radio;
- the decode ids that a Port A reply names;
- the dial history;
- the recently-worked table and the heard-grid table.

None of these is locked, so no other task may call into them.

#### Capture and decode

The capture task runs the audio pipeline, `ft8_audio_pipeline_run()`. It drains the ingest ring into each channel's waterfall and, at the decode trigger, queues the slot for decode.

The decode task runs below capture's priority on the same core. The first run of the pipeline creates it, and it is kept from then on ([decode.md](decode.md), **Channels**). It decodes each slot and steps the clock, then hands the slot's decodes to the main loop. The hand-off holds one slot and is guarded by a mutex, as Port A's frames are.

The main loop takes the hand-off on its next pass, in `decode_pipeline_apply()`. That call does everything else a slot needs: it updates the two tables, sorts the decodes, calls autoseq, arms the next transmission, assigns the decode ids and sends the `DECODE` events.

The transmit trigger waits until the main loop has applied the previous slot, not only until that slot is decoded ([autoseq.md](autoseq.md), **The slot cycle**).

#### The decode helper

The decode helper is a pthread on the main loop's core and at the main loop's priority. It therefore takes only the time that the main loop, USB, ingest and Port A leave. It decodes the candidate after the one the decode task is decoding, and touches nothing else ([decode.md](decode.md), **Channels**).

#### Ingest

The audio pipeline creates the ingest task. It calls the radio's read, which includes the receive front end ([decode.md](decode.md), **I/Q front end**), and fills the sample ring that the capture task drains.

Ingest is kept off decode's core because a USB read must never wait out a decode, and the front end must not add its time to one. Its priority is above capture's and level with the two USB host tasks, `usb_lib` and `uac_lib`, which share its core.

Ingest is pinned, not merely left unpinned, because ESP-IDF pins a task to the core it first uses the FPU on. The FPU's registers are saved lazily and cannot move between cores (IDF FreeRTOS, *Floating Point Usage*). The ingest task runs float code from its first read, so left unpinned it would end up on whichever core that read ran on.

The ring is a single-producer, single-consumer queue with acquire and release atomics, so the two cores share it without a lock.

#### Listen

Listen is the web app's tool that takes the receiver to stream audio to the phone. Its task is created at the first Listen and kept ([listen.md](listen.md), **The stream**). While it has the radio nothing is captured or decoded, so it has its core to itself. Between streams it waits.

#### The Port A reader

The reader task blocks in the UART read and decodes the byte stream there. Link-test bulk frames are checked in that task. Every other frame is queued for the main loop, which owns autoseq and the radio.

Port A has a task because a read from the main loop is too slow. Reading 128 bytes a pass, the loop carries about 12.8 kB/s, which is clean at 115200 baud and gives CRC errors and sequence drops at 230400 (measured on the P4, 2026-10-01).

#### What the tasks share

- **The station call** belongs to the main loop, as `g_call`. The decode task tests decodes against a copy, never against `g_call`. The main loop sets the copy under a mutex whenever the call changes.
- **The soft clock** is one atomic value, safe from any task ([time.md](time.md)). The decode task steps it, and the main loop sets it from the phone.
- **The `decode_tx_state` flags are shared and unlocked.** They are the designed handshake between the decode task and the main loop: each field has one writer, and none is wider than one 32-bit write.
- **The callsign hash table is shared and unlocked.** Decode fills it and transmit encoding reads it. The two are kept apart only because the transmit trigger waits for the decode.

#### When the main loop stalls

Two console lines mean the main loop stalled. Both also go to the sidekick's log.

- `DECODE slot <n> applied <ms> ms late`: a slot was applied 250 ms or more after its decode.
- `DECODE slot <n> dropped, never applied`: a slot was never applied, because the next slot's decode came first.

#### Why not a lock around autoseq

A lock would let other tasks call into autoseq, and it was turned down for three reasons. The flash write that logs a QSO would run under it. Autoseq's callbacks call back into the board. The armed transmission would need the same lock.

**In the code**

| What | Where |
| --- | --- |
| The main loop, and the capture task it creates | `app_main()` and `decode_audio_task()`, `poe_p4/main/main.cpp` |
| The audio pipeline; creating the decode and ingest tasks | `ft8_audio_pipeline_run()`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| Applying a slot on the main loop | `decode_pipeline_apply()`, `components/decode_pipeline/decode_pipeline.cpp` |
| Autoseq's entry for a slot's decodes | `autoseq_on_decodes()`, `components/autoseq/autoseq.cpp` |
| Starting the decode helper | `decode_helper_start()`, `components/decode_pipeline/decode_workers.c` |
| The FPU pinning in ESP-IDF | `vPortTaskPinToCore()`, in its `portable/riscv/port.c` |
| The sample ring | `components/ft8_audio_pipeline/ft8_sample_ring.c` |
| The Listen task | `poe_p4/main/listen_task.cpp` |
| The Port A reader | `porta_rx_task()`, `components/porta/porta.cpp` |
| The decode task's copy of the call | `decode_pipeline_set_my_call()`, `decode_pipeline.cpp` |
| The handshake flags | `components/decode_tx_state/` |
| The late-apply threshold | `kLateApplyMs`, `decode_pipeline.cpp` |

### Flash layout

One partition table, `poe_p4/partitions.csv`, lays out the flash. It matters because one of its partitions holds everything the operator would miss, and because the firmware itself can rewrite the table in one case.

- `nvs`, `otadata` and `phy_init` are the small data partitions.
- `ota_0`, at `0x20000`, and `ota_1` are two app slots of 4 MB each.
- `storage` is a LittleFS partition that takes the rest of the flash, 7.875 MB (`0x7E0000` bytes). It holds the station's settings and the QSO log. The settings are `station.json` (**The settings file**). The log is the journal `qso.jrn` ([logging.md](logging.md), **The store on the main board**).

There is no factory slot. A flash over USB writes `ota_0` and resets `otadata` to boot it, and an update over Port A writes whichever slot is not running (**Firmware updates**). The table itself is written over USB, and over the air in the one case described under **Growing `storage`**.

#### When the file system does not mount

**A `storage` that will not mount is never formatted while it holds a file system.** The check is in `storage_service_init()`.

A mount can fail on a file system that is whole. On 2026-12-23 one did, on the first start after an update over the air. The mount was allowed to format on failure, and the settings and a log of 2,042 QSOs were gone from the station. The same partition, read off the flash and written back, mounted at the next start. Why the first mount failed is not known.

So the mount itself never formats. A partition is formatted only when neither of its first two blocks is a LittleFS superblock, which means a new board's erased flash or what another firmware left. A partition that holds a file system and does not mount is left exactly as it is. The station then starts on default settings with no log, says so on its console, and tries again at each start.

#### Reading and clearing `storage` by hand

The files can be read off the flash, even after a format, because a format rewrites the first two blocks alone. Copy the partition with `esptool read_flash 0x820000 0x7E0000`, and a LittleFS reader on a workstation opens it.

A file system that is truly beyond mounting is cleared with `esptool erase_region 0x820000 0x7E0000`. The next start then formats it.

#### Growing `storage`

**The firmware carries its partition table and grows `storage` on a board flashed with a smaller one.** The build embeds the table it wrote for the flasher. First thing at a start, before storage mounts or another task runs, the firmware reads the table on flash and compares it with the one it carries:

- **The same.** Nothing happens.
- **The same but for a smaller `storage`.** The carried table is written. This holds only when `storage` is the last partition, sits at the same offset, and ends within the chip in the carried table.
- **Anything else.** The table is left and the difference is logged, so a build never shrinks or moves a partition.

**An image on trial does not write the table** (**Firmware updates**). It waits until the sidekick has been told the image is kept, then restarts once more, switching the radio off as it does before every restart the board starts. The start after that writes the table and restarts into it. An update that grows `storage` therefore restarts the board three times, and one that rolls back has changed nothing.

The write is one 4 KB sector at `0x8000`. It is erased, written with 3,072 bytes, then read back and compared, and the whole write is tried three times. The console says how long it took.

ESP-IDF guards the start of the flash for the whole chip or not at all, through `esp_flash_set_dangerous_write_protection()`, the call its own table update makes. The bootloader and the running app are therefore writable too during the erase and the write, and during those two calls alone.

**A power cut between the erase and the end of the write leaves no table and a board that does not start.** The bootloader then prints `Failed to verify partition table` and restarts without end. `storage` is not in the write, so there are two ways back:

- Writing the table alone over USB brings the board back with its settings and log: `idf.py partition-table-flash`, or `esptool.py write_flash 0x8000 build/partition_table/partition-table.bin`.
- The downloads page's flasher brings it back wiped ([sidekick.md](sidekick.md), **First install**).

The file system takes the new room at the next mount, through the mount's `grow_on_mount` option. An older build mounts the grown file system as it is, because the mount reads the file system's size from the file system.

#### What the table leaves out

The table has no spare partition, no crash-dump partition, no factory image and no slots for a second app. Another mode is a mode in the one image, because changing apps is a restart, and a restart strands a QMX (declined row [qdcm](../roadmap/declined.md#qdcm)).

#### Measured

On the bench, 2026-12-10:

- The table's erase and write took 33 ms.
- Erasing the table's sector by hand produced the bootloader's endless restart described under **Growing `storage`**.

**In the code**

| What | Where |
| --- | --- |
| The partition table | `poe_p4/partitions.csv` |
| The mount, the format rule and `grow_on_mount` | `storage_service_init()`, `components/storage_service/storage_service.cpp` |
| Whether a partition holds a file system | `storage_holds_littlefs()`, `components/storage_service/include/storage_format_guard.h`; host-tested by `host_test_storage_format_guard` |
| Reading, comparing and writing the table at a start | `poe_p4/main/flash_table_update.cpp` |
| The decision | `flash_table_decide()`, `components/flash_table/flash_table.cpp`; host-tested by `host_test_flash_table` |
| ESP-IDF's own table update, which lifts the same guard | its `esp_ota_ops.c` |

### The settings file

The station's settings are one file on `storage`, `station.json`. The file keeps a section for each radio the station has met, so changing radios does not lose a radio's bands or amplifier settings. The code that reads and writes it is `components/station/station_file.cpp`, which has no ESP-IDF in it and is host-tested.

#### What it holds

| Member | What it is |
| --- | --- |
| `app`, `format`, `written_by` | The app's name, the format number (1), and the build that last wrote the file |
| `station` | The settings every radio shares |
| `radios` | A section for each radio |
| `last_radio` | For each kind of radio, the section last in use, which a start reads |

The shared settings are the call, grid, comment and activation, the CQ and QSO settings, the transmit offset, the QRZ logbook, and the web app's settings.

A radio's section holds:

- `channels`, the channels it listens to, as the same string the `channels` CONFIG key carries: `"FT8@14074 FT4@14080 FT8@28074"`. The band of the first channel is the radio's band ([decode.md](decode.md), **Channels**).
- its active bands;
- `rx_only_bands`, the bands it never keys on ([autoseq.md](autoseq.md), **A receive-only band**);
- its amplifier settings;
- for an HL2, `tx_power_mw`, its transmit power in milliwatts ([hl2.md](hl2.md), **Transmit**).

Where the firmware holds a number, the file holds a word:

| Setting | Words |
| --- | --- |
| The radio | `qmx`, `hl2` |
| The offset source | `random`, `fixed`, `rx` |
| How the amplifier is keyed | `none`, `ground`, `5v` |

#### A section for each radio

A radio's section is named for the radio: its kind, a colon, and what the radio says it is, as in `qmx:<identity>` or `hl2:<its MAC>` ([radio.md](radio.md), **The radio's identity**). The identity is cut down to letters, digits and `-_.+`. Until a radio of a kind has said what it is, the section is named for the kind alone, `qmx` or `hl2`.

#### Changing sections

The section in use changes on two events: a radio says who it is, or Settings chooses the other kind of radio. One function, `station_file_use_section()`, handles both. It first puts the settings in force into the section being left. What the new section starts with depends on the radio:

- **A radio that has a section** gets that section.
- **The first radio of a kind to say who it is** takes over the kind's unnamed section, moved whole.
- **Another radio of that kind, never seen,** starts as a copy of the section being left. The exception is an HL2's power, which starts at the bench level, the lowest and the default ([hl2.md](hl2.md), **Transmit**).
- **A radio of the other kind, never seen,** starts from the defaults, because one radio's bands and amplifier settings are not another kind's.

The shared settings never change with the section. The config reply carries the section in use as `radio_id`.

#### The flat settings

The firmware does not work from the file. It works from the flat settings, `StationSettings`: the shared settings with the section of the radio in use laid over them. Port A's CONFIG messages carry the flat settings as `key=value` lines, and do not change with the file.

A member of the file is read through the line of its key. The file and a CONFIG write are therefore held to one set of checks. A value those checks would not take leaves that setting at its default and costs no other setting.

#### A write of the channel list

**`channels` is written whole or refused whole.** A CONFIG write of it, in `porta_host_config_set()`, passes two sets of checks, and each refusal names the entry and the reason ([webapp_operate.md](webapp_operate.md), **Band and frequency**).

1. **Its shape:** whether the value is a well-formed list of channels.
2. **What the station can carry:**
   - Every band is one the radio has. This is one rule for a QMX and an HL2 alike, and its refusal reads "6m is not a band this radio has". The bands are the ones the config reply gives as `radio_bands`.
   - The list has no more channels than the station decodes at once.
   - The radio's receive source places every channel, which means the radio can receive all of them at once.

#### A list the radio cannot carry

A list can reach a radio without passing those checks: it is read from the file, or carried to another radio by a `radio` write. Such a list is cut twice, so that receive never stops on a list a write would have refused.

1. **It is cut to the bands the radio has.** The channels on those bands are kept in their order, and the first band kept becomes the radio's band. With none kept, the list becomes the FT8 channel of the radio's first band alone.
2. **It is then cut to the channels the radio places.** The list keeps its first channels, up to the one the radio's placement refuses. Those are all the main board decodes of it.

The console says what was cut, and the file takes the cut list at the next write.

The second cut exists because, without it, an HL2's three bands carried to a QMX stayed the station's list, and the page drew four slot bars with one channel heard (bench, 2026-12-20).

A QMX's bands are known only after its link-up read. At boot the first cut therefore leaves a QMX's list whole. The second cut still runs.

#### Converting a dial

**A dial is one value in Hz wherever the station reads it.** A channel keeps its dial in kHz, and one function alone, `station_dial_hz()`, converts it. It rounds to the 100 Hz a channel can name, as the page's `Math.round(khz * 1000)` does. So `FT8@21074.3` is 21074300 in the receive plan, Tune, Call CQ, the TX HUD and `tune_channel`.

#### What the config reply adds

**The config reply carries what the page needs to build a list, and nothing the page would have to work out.** Besides the settings, it carries:

| Key | What it carries |
| --- | --- |
| `channels` | The list, in the station's order |
| `band_room` | For each band the radio has, how many of the band's two standard channels not already listened to the station would take now, beside the list in force, by the checks a `channels` write runs: `80:2 40:2 20:0` |
| `band_alone` | In the same format, how many of them it would take were that band the only one listened to, by the same checks with the rest of the settings as they are. This is what a band change carries across |
| `tune_channel` | The channel Tune is on, as `channels` writes one (`FT8@14074`); empty while Tune is off |
| `radio_bands` | The radio's bands. An HL2's are the bands its N2ADR board has a low-pass for ([hl2.md](hl2.md), **Receive**). A QMX's come from the radio ([radio.md](radio.md), **The QMX's settings, read at link-up**) |

#### Unknown members

**A member this build does not know is kept.** The file is held as it was read and changed in place. A build rolled back to ([Firmware updates](#firmware-updates)) therefore does not drop what a newer build saved, and a newer build's `format` stays as that build wrote it.

The file is read and written with cJSON. cJSON is vendored in `components/cjson`, so the host tests build the same source the firmware links.

#### Saving and loading

**A save cannot lose the settings.** A save has two steps:

1. The file that is there is renamed to `station.bak`, the last-good copy.
2. The new file is written to a temporary file, synced, and renamed into place.

A file that does not parse is never renamed over a copy that does. A start reads `station.json`, falls back to `station.bak` when that is missing or does not parse, and logs which it read. The host test cuts the power after each step, and either the old settings or the new are read.

#### Converting `Station.txt`

`Station.txt` is the settings file's earlier layout, and it is converted once. With no `station.json` and no last-good copy, a start reads it over the defaults, writes `station.json` and deletes it. The conversion is an exception to the repo's rule against carrying old formats before 1.0 (maintainer, 2026-11-03). It comes out once both of the maintainer's main boards have converted.

#### Reading the file whole

The web app reads the whole file over Port A with the `STATION_FILE` message ([sidekick.md](sidekick.md), **Port A: the link to the main board**). It uses it for the settings download and for the help email ([webapp_settings.md](webapp_settings.md), **Settings › Help & about**).

The reply is the settings in force, on one line. It includes a default that has never been saved. The QRZ key is masked as it is in an open read.

#### Factory reset

A factory reset deletes the file, its last-good copy, and a `Station.txt` not yet converted. The next start then has nothing to read.

**In the code**

| What | Where |
| --- | --- |
| The file's format, sections, load and save | `components/station/station_file.cpp`; host-tested by `host_test_station_file` |
| The files' names | `kStationFileName`, `kStationFileLastGood`, `kStationFileOld`, `components/station/include/station_file.h` |
| Tying the file to the storage service | `poe_p4/main/station_storage.cpp` |
| A section's name | `station_radio_section_of()`, `station_file.cpp` |
| The section a start uses | `station_file_section_in_use()`, `station_file.cpp` |
| Changing sections | `station_file_use_section()`; called from `station_storage_identify()` when a radio says who it is, and from `station_storage_switch_radio()` when Settings chooses the other kind, `station_storage.cpp` |
| The flat settings | `StationSettings`, `components/station/include/station.h` |
| Reading a member through its key's line | `station_file_get()`, `station_file.cpp` |
| A `channels` write | `porta_host_config_set()`, `poe_p4/main/porta_host.cpp` |
| The shape of a `channels` value | `station_channels_refusal()`, `components/station/station.cpp` |
| What the station can carry | `channels_refusal()`, `porta_host.cpp`; the limit is `RX_MAX_CHANNELS` |
| The band rule | `station_radio_bands_refusal()`, `station.cpp`, host-tested; the bands from `radio_band_mask()`, `porta_host.cpp` |
| Cutting a list to the radio's bands | `keep_radio_bands()`, `porta_host.cpp`; `station_keep_radio_bands()`, `station.cpp`, host-tested |
| Cutting a list to the channels placed | `station_keep_first_channels()`, `station.cpp`, host-tested |
| What the main board decodes of a list | `porta_p4_rx_plan()`, `porta_host.cpp` |
| A channel, and its dial in Hz | `StationChannel`, `station.h`; `station_dial_hz()`, `station.cpp`, host-tested |
| `band_room` and `band_alone` | `station_band_room_text()` and `station_band_alone_text()`, `station.cpp` |
| `tune_channel` | `s_tune_channel`, `porta_host.cpp`; `station_channel_token()`, `station.cpp` |
| Changing the file in place | `station_file_put()`, `station_file.cpp` |
| Saving | `station_store_save()`, `station_file.cpp`; `storage_file_write_atomic()`, `components/storage_service/storage_service.cpp` |
| Loading, and converting `Station.txt` | `station_store_load()`, `station_file.cpp` |
| The whole file over Port A | `porta_host_station_file()`, `porta_host.cpp`; `station_file_text_masked()`, `station_file.cpp` |
| A factory reset's delete | `station_store_clear()`, `station_file.cpp` |

### Firmware updates

After its first flash over USB, the main board takes each new image from the sidekick over Port A. The code is in `components/porta`, so any main board shares it. This section is the main board's side of an update. The sidekick's side, and what starts an update, are in [sidekick.md](sidekick.md), **Firmware updates**.

Seen from the main board, an update runs in this order: transmit is held off, the image arrives in the app slot that is not running, the image is checked and made the boot image, the board switches the radio off and restarts, and the new image runs on trial until the sidekick is heard.

#### HELLO

The main board sends a `HELLO` message every 5 s, as the sidekick does. It carries `PORTA_PROTO_VERSION` and the version of the build, `PROJECT_VER` ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **An image carries its version**). The web app shows the main board's version from it, and an update is confirmed by it.

#### The hold on transmit

The hold is the state in which the main board refuses to key the radio. An update sets it from the operator's tap to the update's end: one Update, and nothing transmits during any step of it (maintainer, 2026-11-12).

The sidekick says when an update starts and when it ends, with the `PORTA_ACT_UPDATE_MODE` action, on and off ([sidekick.md](sidekick.md), **Firmware updates**). On "on" the board does three things:

1. It stops the transmission on the air.
2. It ends the CQ and the queued QSOs, as a band change does.
3. It sets the hold. From then on `radio_control` refuses a transmission, Tune, and the keying of an SWR sweep or an amplifier prime, for every radio. Whatever un-keys the radio is let through.

While the hold is set, Call CQ, a reply, Tune and a sweep are refused with "an update is running". Because anything queued would key the moment the hold ended, nothing is queued.

Two things end the hold:

- **"Off" from the sidekick.** The update failed or was cancelled.
- **90 s with no word of the update.** The sidekick lost power. While an update runs the sidekick says "on" again every 20 s, and the messages of a transfer count as word of it.

Either way the queue is ended again, so the operator starts afresh.

A transfer sets the hold whether or not the sidekick said "on" first, which covers a sidekick whose firmware does not send the action. Once an image is installed nothing ends the hold, because the restart is coming.

Receiving goes on through the download. During the transfer itself the board decodes nothing, because writing the image to flash starves the audio. The flash write is the cause and the hold is not: the stall was there before the hold existed, unnoticed. Decoding is back in the first full slot after the transfer.

#### The receiver

The receiver takes the image a chunk at a time and writes it to the app slot that is not running. Its rules are in `porta_fw_rx.c`, and the flash calls behind them are in `porta.cpp`.

- `FW_BEGIN` is refused with `NO_SLOT` on a board that has no second app slot. It is also refused for an image larger than the slot.
- A `FW_BEGIN` that repeats the transfer in progress is answered with the number of bytes already written.
- Chunks are written to the slot in order as they arrive, and each flash sector is erased when the write reaches it.
- Each answer carries the next offset wanted. That is also the answer to a chunk that came twice or out of order.

**An update leaves `storage` alone.** It writes the app slot that is not running and the `otadata` partition, so the station's settings and logs are untouched. One case writes more: on a board whose partition table gives `storage` less room than this build's, the table's sector is written once (**Flash layout**).

**The UART interrupt is in IRAM** (`CONFIG_UART_ISR_IN_IRAM`). Because the board writes flash for the whole transfer, frames that arrive during a write lose bytes without it ([sidekick.md](sidekick.md), **A main board's image**).

#### What `FW_END` checks

`FW_END` installs only an image that passes every one of these checks:

1. Every byte arrived.
2. The SHA-256 of the slot, read back from flash, is the one `FW_BEGIN` gave.
3. ESP-IDF accepts it as an app image for this chip (`esp_ota_end()`).
4. Its project name is this board's.
5. The version built into it is the one `FW_BEGIN` gave.

Then the image is made the boot image, the answer goes out, the hold on transmit becomes final, and the board restarts 1.5 s later. Any failure leaves the running image as it was.

#### Before the board restarts itself

One function, `porta_host_stop_for_restart()`, runs before every restart the board starts itself. There are three: into a new image, back from an image on trial that never heard the sidekick, and the further restart that lets a kept image grow the partition table (**Flash layout**). The function sets the hold on transmit and switches the radio off.

**The hold is set again here** because a cancel alone holds transmission off only to the end of its slot, and autoseq re-arms at once. Without the hold, a slot of ours that starts in the 1.5 s before the restart keys the radio, and the board resets with the radio keyed (console log, 2026-11-11).

**The radio is switched off** because a P4 reset with a QMX attached and streaming leaves the QMX's USB not answering until the QMX itself restarts. That is a fault in the QMX's firmware, the wedge described under **Host** in **Two USB-C ports**. So the board sends the CAT command `PS0;` to a radio that has the `can_ps0` capability, and logs `radio switched off for the restart`. The web app's review and result then ask the operator only to switch the radio back on.

`PS0;` gets no reply, and the QMX's USB is gone within 1 s. Nothing over USB brings the QMX back: CAT cannot, because its ports are gone, and unplugging and replugging the cable does not. The operator's hand on the power button, at the station, is the one step left (bench, 2026-11-27, a QMX on a PC's USB, twice).

Two cases fall outside this:

- A radio that is already wedged, or is not connected, gets no command. It may need switching off and on all the same, and the app's result says so.
- An update of the sidekick alone does not restart the main board, and leaves the radio on.

#### A new image runs on trial

With rollback enabled in the bootloader (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`), an image installed over Port A is kept only once it has proved it can take the next update. The proof is the sidekick's `HELLO` arriving, because that is what the next update needs of the image.

- **The sidekick's `HELLO` arrives:** the image is kept.
- **No `HELLO` in 120 s:** the board restarts itself, and the bootloader goes back to the image before.
- **The image crashes at boot:** the bootloader rolls it back at once.

The sidekick asks whether the image has been kept by sending an `FW_END` abort when there is nothing to abort. Until the image is kept, the board answers `TRIAL` instead of OK. That answer is how the sidekick knows an update held, and not only that the new version is talking.

Whether the image is on trial is read from the bootloader's record before the first such answer, and not at the first tick after it. The sidekick's question can arrive first, and an answer given before the record was read said OK of an image on trial (bench, 2026-12-10).

#### Earlier rules for an update, and why not

Three earlier rules were left, each for the reason given.

- **Stopping the whole station for the update, and holding it stopped until the operator resumed.** The hold stops only transmitting, and ends by itself.
- **Refusing an update while a USB device is on the Host port.** The check missed a QMX that was already wedged, which is not on the USB device list. It could not tell the pages of a freshly restarted sidekick what was attached, and it did not cover an HL2. Closing those holes was more code than a power cycle is worth (maintainer, 2026-11-10). So nothing checks for a radio. What the board does instead is hold transmit off for the whole update, so a radio that was left on is never keyed during one or left keyed by a restart.
- **Stopping nothing** (2026-11-10), the rule that followed the first. The hold on transmit replaces it.

#### Measured

All of these were seen on the station or the bench, on the dates given.

| What | Result |
| --- | --- |
| Three update restarts logged with the QMX connected (2026-11-10, QMX 1_04_010) | Each left the QMX's USB not answering. After a fourth, the radio did not come back |
| A QMX that was off for an update and switched on afterwards (`1e55290` to `e0c973b`, 2026-11-10) | Connected and decoded with nothing else touched |
| Settings and logs across that update (operator, 2026-11-10) | As they were |
| Decoding during a transfer (2026-11-12) | An audio stall logged in every slot of the transfer, and no decodes in them |
| The gap before a restart stretched to 35 s on a bench build, with a CQ running (2026-11-12) | The slot inside the gap was skipped, not counted, and the radio never reported transmit |
| The hold from the start of an update (the same evening; [TEST_PLAN.md](../TEST_PLAN.md) has the builds) | A CQ ended in the second an update began and nothing transmitted through it. A request during the transfer was refused. After a cancel, Call CQ went out in its next slot |
| The trial (2026-11-10) | Kept 1 s after the sidekick's `HELLO`; rolled back after the timeout with none; rolled back at once after a crash at boot |

**In the code**

| What | Where |
| --- | --- |
| The receiver's rules, host-tested by `host_test_porta_fw_rx` | `components/porta/porta_fw_rx.c` |
| The flash calls behind the receiver: the write, and the image check | `esp_ota_write()` and `esp_ota_end()`, called from `components/porta/porta.cpp` |
| The update action, and the `NO_SLOT` and `TRIAL` answers | `PORTA_ACT_UPDATE_MODE`, `PORTA_FW_NO_SLOT`, `PORTA_FW_TRIAL`, `components/porta_proto/include/porta_proto.h` |
| Stopping the transmission, ending the queue and setting the hold | `porta_host_update_hold()`, `poe_p4/main/porta_host.cpp` |
| Refusing to key while the hold is set, host-tested by `host_test_radio_control` | `radio_control_hold_tx()`, `components/radio_control/radio_control.cpp` |
| When the hold starts, ends and becomes final | `porta_fw_hold_note()`, `porta_fw_hold_tick()` and `porta_fw_hold_for_good()`, `porta_fw_rx.c` |
| The hold and the radio off before a restart | `porta_host_stop_for_restart()`, `porta_host.cpp` |
| Switching the radio off | `radio_control_power_off()`, `radio_control.cpp`; `can_ps0`, `components/radio_control/include/radio_control.h` |
| Keeping the image or rolling back | `porta_fw_confirm_decide()`, `porta_fw_rx.c` |
| Reading whether the image is on trial | `fw_trial_read()`, `porta.cpp` |
| Rollback, and the UART interrupt in IRAM | `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` and `CONFIG_UART_ISR_IN_IRAM`, `poe_p4/sdkconfig.defaults` |

### Ethernet

The P4's Ethernet port is used only when the station's radio is the HL2, which receives and transmits over it ([hl2.md](hl2.md)). This section covers the board's side of that link: the PHY, the address, the task that runs the stream, what the app is told, and what it costs in memory. The transport is one file, `poe_p4/main/hl2_transport.cpp`.

The radio is the station's `radio` setting, `radio=HL2`, stored as 6. Settings › Radio switches between the QMX and the HL2 live ([radio.md](radio.md), **How it works**).

#### When Ethernet starts

Ethernet comes up the first time the HL2 is chosen, and then stays up. The USB host does the same the first time the QMX is chosen.

Ethernet is started on the HL2's task and not on the main loop. Installing the driver and resetting the PHY take seconds, and the main loop answers the sidekick: started on the main loop, a choice of the HL2 held the loop for 1.9 s and the choice timed out (2026-11-20).

While the HL2 is chosen, the QMX's audio does not feed decode and nothing is under CAT control.

#### The PHY

The PHY is an IP101 at address 1, with its reset on GPIO 51. The other pins are ESP-IDF's defaults for the ESP32-P4:

| Signal | GPIO |
| --- | --- |
| MDC | 31 |
| MDIO | 52 |
| RMII 50 MHz clock, in | 50 |
| TX_EN | 49 |
| TXD0 | 34 |
| TXD1 | 35 |
| CRS_DV | 28 |
| RXD0 | 29 |
| RXD1 | 30 |

#### The address

The P4's address is static link-local, derived from its MAC as the HL2 derives the HL2's. There is no DHCP client, no server and no conflict probe ([hl2.md](hl2.md), **The link**, which says why). If the P4's address equals the HL2's, the P4 does not stream and says why.

#### The transport task

The transport is a task on core 0, active only while the HL2 is chosen. It works in three stages:

1. **Discovery.** It broadcasts a discovery request to 169.254.255.255 until a stopped HL2 answers. An HL2 that is already streaming to another client is left alone.
2. **The stream.** It starts the receivers the station's channels need, at 48 kHz: one unless another band is listened to, and three at most. The first receiver sits on the station's dial, or between FT8's dial and FT4's where one receiver hears both and needs that ([hl2.md](hl2.md), **Receive**).
3. **Pacing.** It sends one downstream control packet for each upstream packet, so the HL2's watchdog is fed exactly while the P4 receives.

One second with no packet, or the link dropping, makes the task send stop and go back to discovery. Choosing another radio makes it send stop and wait.

After a cable pull the HL2 answers discovery as running until its watchdog clears it, about 43 s after the P4's last packet. The P4 waits for that and does not take the stream.

Two encoders can build a packet, and one of them cannot key the radio ([hl2.md](hl2.md), **The codec**). `hl2_encode_control_packet()` cannot set MOX, the bit that keys the HL2, or write a transmit register. In an image built with `CONFIG_HL2_TRANSMIT` off, it builds every packet. Only firmware built to transmit on an HL2, which is the default, uses the other encoder, and there the transmit session decides each packet ([hl2.md](hl2.md), **Transmit**).

#### The radio's front end

The transport sets the filters of the N2ADR board and the gain of the HL2's LNA, its input amplifier ([hl2.md](hl2.md), **Receive**).

- **The low-pass** is the one for the dial's band, chosen again on every band change, when the board's relays click. The low-passes are in the receive path as well as the transmit path: on 40 m at night the low-pass was what stopped the ADC clipping, and with no filter chosen the ADC clipped all the time there.
- **The receive high-pass,** at about 2.5 MHz, is put in line on every band but 160 m, where it would cost 17 dB.
- **The LNA** starts at +20 dB and steps down 3 dB a second while the ADC clips, as far as −12 dB. It never steps back up within a stream.

#### What it tells the app

The live status that the main board sends the sidekick carries the HL2's state as `hl2=`:

| `hl2=` | Meaning |
| --- | --- |
| `off` | The HL2 is not the chosen radio |
| `nolink` | No Ethernet link |
| `silent` | The link is up and nothing answers |
| `busy` | The HL2 answers discovery as streaming to another client, or answers ARP but not discovery |
| `found` | The HL2 answered, and the stream is starting |
| `streaming` | The stream is arriving |
| `lost` | It streamed and stopped. The state is kept until the HL2 is found again or known busy |
| `listening` | Listen has the receiver ([listen.md](listen.md)) |

The ARP test for `busy` relies on a fresh entry. Before each probe of the address the HL2 was found at, the P4 clears its ARP cache, so an entry found afterwards was made by that probe.

The status carries these fields beside the state:

| Field | Meaning |
| --- | --- |
| `hl2_overload=1` | The ADC clipped with the LNA at its floor in the last 15 s |
| `hl2_temp_c` | The HL2's temperature in whole degrees, while its stream reports one |
| `hl2_temp_max_c` | The temperature over which the station will not transmit; sent only by firmware built to transmit on an HL2 |
| `hl2_tx_low_mw` | What the last transmission on this band at this level read, in milliwatts, when it read under its setting, and 0 when it did not; sent only by firmware built to transmit on an HL2 ([hl2.md](hl2.md), **Transmit**) |

A temperature reading of 100 C or more is not passed on, because the HL2's temperature word reads 250 C for a moment after keying.

#### What it logs

- **Every 15 s, on the console:** packets, sequence gaps, packets lost, late packets, packets the ring had no room for, ADC clips and the HL2's temperature.
- **To the sidekick's log:** that line, only when it reports gaps, clips or dropped packets; and a line on finding the HL2, losing it and failing to start.
- **At link up:** the link's speed and duplex are logged. A half-duplex link goes to the sidekick's log too.

#### Into decode

Each packet's I/Q samples go into a ring in PSRAM that holds half a second of stream. The decode pipeline's ingest task reads the ring through the HL2's I/Q front end ([decode.md](decode.md), **I/Q front end**).

- A sequence gap is written as that many packets of zeros, so a slot's timeline holds.
- A packet the ring has no room for is dropped, and counted as `ring_drops` in the console line.
- A band change retunes the receiver's NCO, its tuning oscillator, and notes the dial, so each decode carries its dial.

#### Memory

The packet buffers, the 576 KB ring and the front end are in PSRAM ([memory.md](memory.md)). The Ethernet driver's DMA buffers are allocated only when the HL2 path starts: 30 receive buffers and 10 transmit buffers of 1,600 bytes each. The UDP mailbox is raised to 64 packets. The receive count, the buffer size and the mailbox are set in `poe_p4/sdkconfig.defaults`, and 10 transmit buffers is ESP-IDF's default.

Measured on 2026-11-03: Ethernet, lwIP and the transport add 2,688 bytes of static DRAM, 63,740 against 61,052, and the decode path adds 72 more.

#### Transmit on the HL2

Transmit on the HL2, and the HL2's `radio_control` backend, are built into every image unless `CONFIG_HL2_TRANSMIT` is switched off. They are described in [hl2.md](hl2.md), **Transmit**, and what is left of the row that built them is its bench checks (**bench checks owed: row [abkw](../roadmap/hl2-support.md#abkw)**).

**In the code**

| What | Where |
| --- | --- |
| The transport: Ethernet, discovery, the stream, the ring | `poe_p4/main/hl2_transport.cpp` |
| The PHY's address and reset pin | `kPhyAddress`, `kPhyResetGpio`, `hl2_transport.cpp` |
| The encoder that cannot key | `hl2_encode_control_packet()`, `components/hl2_proto/hl2_proto.cpp` |
| The N2ADR filters for a dial | `hl2_n2adr_receive_filters()`, `components/hl2_proto/include/hl2_proto.h` |
| The state's name | `hl2_transport_state_name()`, `hl2_transport.cpp` |
| The temperature the status carries | `hl2_transport_temperature_c()`, `hl2_transport.cpp` |
| The live status and its `hl2` fields | `poe_p4/main/porta_host.cpp` |

### Two USB-C ports

The board has two USB-C ports with separate jobs. **Host** carries the radio, and **PROG** carries flashing, the console and power. The QMX's side of the Host port is one file, `poe_p4/main/qmx_transport.cpp`.

#### Host

The Host port is for the QMX. CAT, over USB CDC, and audio, over USB audio class (UAC), run as two USB host clients. The QMX takes about 11 s to enumerate after it is plugged in, which is a fact about the QMX (measured 2026-09-20).

**A P4 reset or flash while the QMX streams can wedge the QMX's USB.** A wedged QMX acknowledges `GET_DESCRIPTOR` and sends no bytes. The P4's boot logs `ENUM: Unexpected (8) device response length (expected 16)` and `CHECK_SHORT_DEV_DESC FAILED` once, and then the CDC open fails until the QMX restarts.

**Only the QMX can clear it.** Switching the QMX off and on clears it. On this unit so does unplugging the QMX's USB cable, which restarts the QMX. The P4 cannot clear it, for two reasons:

- **The P4 cannot cut the port's power.** The Host port's 5 V runs through an AW32901 switch whose enable pin is tied to ground (schematic `SCH_StickPoE_SCH_Main_V0.2`, `U8`), so no GPIO switches it.
- **Cycling the root port does not help.** A cycle with `usb_host_lib_set_root_port_power()` re-enumerated the QMX into the same empty descriptor (2026-10-31).

Another project, qmx-panadapter, reports the same wedge on QMX 1_03_002 and 1_04_004. Its report adds that the wedge is proof against an 8 s VBUS cut and against an orderly close before the reset ([its report](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/qmx-usb-wedge-report-for-hans.md)).

A firmware update's restart is one the firmware starts itself, so it switches the QMX off first (**Firmware updates**).

What has been seen on this station:

| When | What happened |
| --- | --- |
| 2026-09-28 | A reboot recovered without help |
| 2026-10-31, QMX 1_04_003 | Three resets out of three wedged it |
| 2026-12-07, QMX 1_04_010 | A cable replug with the P4 running wedged it once: 76 s of empty descriptors, until the QMX was switched off and on |

**Do not run the UAC open and start on the task that pumps USB host events.** That crashed the P4 on 2026-09-18, and the comment at the top of `qmx_transport.cpp` records it.

#### PROG

PROG is the port next to the RJ45. It carries flashing, the serial console and 5 V power in, all at once. The QMX streams on Host while the console runs on PROG, which is confirmed in daily use (operator, 2026-09-25).

**PROG is the only console.** UART0's pins go nowhere on this board, and a UART write waits at 115200 baud whether or not anything listens. PROG's USB console drops what no program reads, and costs the logging task nothing (`poe_p4/sdkconfig.defaults`).

**A bootloader built for the UART0 console prints the app's early lines twice on PROG.** Every character from `cpu_start` to `app_main` is doubled (`aapppp__iinniitt`), until the console driver takes over. The cause is a mismatch: the bootloader and the app must be built with the same console setting, and a firmware update writes only the app, never the bootloader.

- **Which boards show it:** a board first flashed before UART0 stopped being the console (`c3791c4`) and updated since. The merged image, the single file a first install writes, holds both the bootloader and the app, so a first install never shows it.
- **What clears it:** `idf.py bootloader-flash` from a current build.
- **What it costs:** nothing. Nothing the project reads sits in those lines: the P4's build is `host_fw_version` in the sidekick's `/api/config`.

Espressif reproduced the doubling only with that mismatch, and the bootloader reflash cleared it here (2026-11-28; espressif/esp-idf#19477).

**First install and recovery** are the merged image over PROG. It is written by the Web Serial flasher on the downloads page, or by `esptool.py`. The flasher needs desktop Chrome or Edge, because no phone browser has Web Serial.

### USB host stack

The QMX's CAT and audio run on Espressif's USB host stack and two of its class drivers. This section records the versions, how the stack is vendored in `components/usb`, and what is known of its behaviour when the QMX disconnects.

#### Versions

| Component | Version | Role |
| --- | --- | --- |
| `espressif/usb` | 1.6.1 | The USB host stack under both drivers |
| `usb_host_cdc_acm` | 2.4.1 | CAT |
| `usb_host_uac` | 1.5.1 | Audio |

The two class drivers come from the component registry, pinned exact in `poe_p4/main/idf_component.yml`. With `espressif/usb` 1.6.0 under them, twenty QMX power cycles reconnected CAT and decoding every time (2026-11-01).

#### The audio ring buffer stays in internal RAM

`usb_host_uac` 1.5.1 can put its ring buffer in PSRAM, through `buffer_heap_caps`. The project leaves that setting 0, so the buffer's 4,000 bytes (`kUacBufferSize`) come from internal RAM, which the USB callback fills faster.

Moving it is worth doing only if the heap figures logged after a QMX disconnect show the largest internal block shrinking ([memory.md](memory.md)).

#### `espressif/usb` is vendored

The stack is vendored in `components/usb` (Apache-2.0), with the release's files unmodified. ESP-IDF 5.5 bundles an older USB host stack, and a component named `usb` takes that stack's place, which the CDC and UAC drivers require on IDF 5.x.

The component is listed in `EXTRA_COMPONENT_DIRS` and not in the manifest, so only its manifest's hash reaches `dependencies.lock`. An `override_path` entry in the manifest was turned down: it writes the vendoring machine's absolute path into the lock, which broke the CI build (2026-11-02).

#### A channel error with no buffer executing is dropped

Since 1.6.1 the stack's interrupt handler, `_intr_hdlr_chan()`, drops a channel error that arrives when no buffer is executing. Without that guard, such an error completes a buffer that is not running and asserts in `_buffer_parse()` (`buffer_to_parse->urb != NULL`). On usb 1.1.0 that assertion rebooted the P4 on 1 QMX power-off in 7.

The guard was written in this project, carried as a patch on 1.6.0, and offered upstream ([espressif/esp-usb#635](https://github.com/espressif/esp-usb/pull/635)). It has never been seen to act. As the project's patch it logged a warning, which did not appear in 20 power-offs on 1.6.0. The release logs it at debug level (`Channel error with no buffer executing, ignored`), which the project's build does not print.

#### Upgrading `espressif/usb`

1. Replace `components/usb` with the new release's files, keeping the directory name.
2. Build. The build rewrites the manifest hash in `poe_p4/dependencies.lock`.

`tools/dep_watch.py` reads the version from the `idf_component.yml` of the vendored copy.

#### Every disconnect logs USB errors

The UAC driver's close suspends the streaming interface with a `SET_INTERFACE` request to a device that is already gone. So `Submit CTRL URB error: ESP_ERR_INVALID_STATE` and `Suspend Interface 3-0 Failed` appear on each QMX power-off. They are expected, and the close completes all the same.

**In the code**

| What | Where |
| --- | --- |
| The class drivers' pins | `poe_p4/main/idf_component.yml` |
| The vendored stack | `components/usb`, listed in `EXTRA_COMPONENT_DIRS`, `poe_p4/CMakeLists.txt` |
| The audio ring buffer's size | `kUacBufferSize`, `poe_p4/main/qmx_transport.cpp` |
| The guard on a channel error | `_intr_hdlr_chan()`, `components/usb/src/hcd_dwc.c` |
| The vendored version, for the dependency watch | `tools/dep_watch.py`, from `components/usb/idf_component.yml` |

### Field power

One laptop power bank runs the whole station (confirmed by the operator, 2026-09-25):

- The QMX takes 12 V from the bank through a USB-C PD trigger cable.
- The P4 takes USB-C straight from the bank into PROG.
- The sidekick takes 5 V from the P4 over Grove, as it does in every setup.

The P4 also runs from the USB-C port of an iPhone 17 Pro.

### On the bench

This is what a session with a P4 and a QMX runs into, observed on 2026-10-24 with QMX firmware 1_04_003. These are facts about the hardware, so nothing here is a procedure to follow.

- **The QMX has to be power-cycled after the P4 resets or flashes.** This is the wedge described under **Host**: the USB host reads a short device descriptor (`ENUM: CHECK_SHORT_DEV_DESC FAILED`) and never retries, so `QMX CDC open attempt N failed` repeats until the radio is powered off and on. A fix on the P4's side was declined (row [qdcm](../roadmap/declined.md#qdcm)). Plan for one power cycle after every flash.
- **A cable replug while the QMX stays powered fails the same way.** A QMX power cycle enumerates in about 10 to 15 s.
- **The PROG console link can drop when the QMX keys.** Once, on Tune, the serial console went silent and the P4 stopped answering the flasher (`Failed to connect to ESP32-P4: No serial data received`), while the station kept working. Unplugging and replugging the PROG cable brought it back. The cause is unconfirmed, and RF on the cable is the suspect. A log capture that stops mid-transmission is this, not a P4 hang.
- **When the console is silent, the sidekick has the P4's `debug_log_line` lines.** They are in `/api/events` as `d:0` rows, for example `DECODE pipeline could not start`.
- **Only one program can hold the serial port at a time,** so a monitor has to be stopped before flashing.
- **`VN;` answers with the release and the model run together,** as `VN1_04_003QMX;`.
- **`SR;` needs QMX firmware 1_04_004 or later,** so the SWR-protection recovery does nothing on 1_04_003 ([radio.md](radio.md)).
