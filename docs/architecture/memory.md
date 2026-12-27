# Memory on the P4

The main board, an ESP32-P4, has two kinds of RAM, and the station goes silent when the scarce kind runs out: with no room for a buffer, nothing decodes. This document says where the P4's RAM goes, who owns each large piece, and how a change adds to it safely. The board's own facts are in [main_board.md](main_board.md), **P4**, and the decoder that owns most of the memory is in [decode.md](decode.md). The sidekick's RAM is in [sidekick.md](sidekick.md).

**Terms.** The main board, the sidekick, Port A, PSRAM, FT8 and FT4, slot, channel, QSO, the QMX and the HL2 are defined in [system.md](system.md), **Terms**. This document also relies on:

- **Internal RAM** is the P4's on-chip RAM, which static data, the heap and some code share. PSRAM is the larger, slightly slower RAM beside it.
- The **budget** is the build-time ceiling on static data in internal RAM.
- **Capture** turns a channel's incoming audio into a waterfall, and **decode** searches that waterfall for messages once a slot ([decode.md](decode.md)).
- A **waterfall** is a slot's table of signal strength over time and frequency. The decoder library's **monitor** builds it.
- A **front end** turns a radio's I/Q samples into one channel's audio ([decode.md](decode.md), **I/Q front end**).
- `BDRY` and `SLOT` are the console lines the main board prints at each slot boundary and for each decoded slot, with their timings ([decode.md](decode.md), **The time budget**).

Memory is settled in four steps. At build time the linker places every static buffer, in internal RAM or, when the buffer is marked for it, in PSRAM, and a script fails the build when the internal statics pass the budget. A large, long-lived buffer is therefore a static with one owner, so that a shortage shows at build time and not on the air. At boot, the internal RAM that statics and code leave becomes the heap, and ESP-IDF's drivers, the task stacks and the network stack allocate from it. What only the CPU works on, such as decode's data and the QSO log, is in PSRAM to leave them that room. When a channel starts, the pipeline checks that the channel's configuration fits its static buffers and refuses the channel if it does not: nothing falls back to the heap. While the station runs, the console prints the heap's free space and largest block as the pipeline starts and after each QMX disconnect.

## Adding a buffer

Read this before adding any buffer over about 1 KB to the P4 image. Seven rules decide whether the buffer is static or heap, and whether it lives in internal RAM or PSRAM. One macro, `DECODE_PSRAM_BSS`, marks a static for PSRAM.

1. **Long-lived and large: static, with one owner.** A buffer that lives as long as its feature runs goes in BSS. The linker places it or the build fails, it shows in `nm`, and heap fragmentation cannot take it away. Mark decode data for PSRAM with `DECODE_PSRAM_BSS`: it lands in `.ext_ram.bss` and does **not** count in the internal-RAM budget.
2. **Small or short-lived: heap.** Allocate it where it is used and free it there. Because the build uses `CONFIG_SPIRAM_USE_CAPS_ALLOC`, plain `malloc` stays internal. Prefer `MALLOC_CAP_INTERNAL` when the buffer must stay out of PSRAM.
3. **DMA buffers: internal RAM.** USB and other DMA targets stay in internal RAM ([main_board.md](main_board.md)), even though this P4's PSRAM is DMA-capable in silicon.
4. **No size-conditional fallback.** Never "use the static buffer if it fits, else `malloc`". When the configuration outgrows the static buffer, nothing fails: the buffer goes quiet and stays in the image. Refuse the configuration and log both sizes instead, as `monitor_init_buffers()` does (**A channel's buffers**, Use is checked at start).
5. **No library that brings hidden statics.** A header can pull in far more than its call, so check the budget's figure before and after. C++ streams (`<sstream>`, `<iostream>`) are out: any one of them links the C++ locale machinery. Format with `snprintf` and append to a `std::string`.
6. **Static growth in internal RAM spends heap.** Internal statics and the heap share internal RAM, so the build fails when the statics pass the budget (**How it is checked**, At build time). Raising the budget is a decision recorded in this document, not a side effect of a change. PSRAM statics do not spend it.
7. **Name the owner in the comment.** Say who owns the buffer and why it is static or heap, internal or PSRAM, and keep the comment true. A stale comment naming a user that no longer links the file is how an unused buffer looks needed.

`DECODE_PSRAM_BSS` is ESP-IDF's `EXT_RAM_BSS_ATTR` in the P4 build and empty elsewhere, so the same source builds for host tools. Code outside the decoder uses `EXT_RAM_BSS_ATTR` directly.

**In the code**

| What | Where |
| --- | --- |
| The PSRAM mark for decode data | `DECODE_PSRAM_BSS`, `components/ft8_lib/common/decode_psram.h` |
| Plain `malloc` staying internal | `CONFIG_SPIRAM_USE_CAPS_ALLOC`, `poe_p4/sdkconfig.defaults` |
| Formatting with `snprintf` into a `std::string` | `station_serialize()`, `components/station/station.cpp` |

## Who owns the large pieces

Every large piece of the P4's RAM has one owner, listed here with its placement and the reason for it.

**Exact sizes are not written here, because they live in the code and the build.** A size in this document is a rounded magnitude, enough to say where the RAM goes, and each section names the constant that sets it. For the exact figure, read the build: the budget check prints the internal total, and `riscv32-esp-elf-nm -S --size-sort -C poe_p4/build/poe_p4.elf` prints every symbol with its size. A figure given to the byte below is a measurement, and carries its date.

| Piece | Placement | About |
| --- | --- | --- |
| A channel's capture buffers | Static, PSRAM (`DECODE_PSRAM_BSS`) | 0.45 MB a channel |
| A channel's decode state | Static, PSRAM (`DECODE_PSRAM_BSS`) | 15 KB a channel |
| A slot's decode results | Static, PSRAM (`DECODE_PSRAM_BSS`) | 5 KB each |
| The QSO log's journal and index | Static, PSRAM (`EXT_RAM_BSS_ATTR`) | 10 MB, most of it the journal |
| The heard ring | Static, PSRAM (`DECODE_PSRAM_BSS`) | 4.5 MB, most of it the records |
| The HL2's packet buffers and half-second ring | Static, PSRAM (`EXT_RAM_BSS_ATTR`) | 0.6 MB, most of it the ring |
| Front ends and read buffers | Static, PSRAM, except the QMX's first front end | 8 KB a front end |
| Port A's outbound queue | Static, internal | Sized for a busy slot's frames |
| The Ethernet driver's buffers | Heap, internal (DMA), when the HL2's interface starts | 48 KB of receive buffers |
| The heard-grid table | Heap, on first use | |
| Task stacks | Heap, at task creation | |
| Code in internal RAM | Internal, placed by ESP-IDF | Shown by `idf.py size` |

### A channel's capture buffers

Each channel has one set of capture buffers (**A channel's buffers**, below). A set holds:

- two waterfalls (`kWaterfalls`), because capture fills one while decode reads the other ([decode.md](decode.md), **Channels**). The waterfalls are most of the set, each `kChannelWaterfallBytes`;
- the FFT plan, the window, the frame and the FFT scratch, for the largest FFT a channel runs (`kChannelNfftMax` points);
- the ingest ring (`kIngestRingSamples` samples), which holds audio while the capture task waits for its core ([decode.md](decode.md), **The time budget**);
- the block being filled, and for each waterfall the gain applied to each of its blocks.

A block is one symbol period of audio, the unit capture works in. Ingest is the task that reads samples from the radio. Its ring can be in PSRAM because the CPU copies into it, so no DMA reaches it. Capture touches these buffers on every block, and PSRAM costs it little (Measured, below; `mon` is the time capture took in a slot).

### A channel's decode state and results

Each channel has one decode state. It holds the slot's decode in progress and the list of messages that decode builds. The decode in progress is the candidates, the retry, the SNR slot, the payload table and the search's subtraction log. Only the CPU uses the state, and only during decode.

A slot's decode results are handed from the decode task to the main loop. There is one hand-off copy for each channel, and one more copy that the main loop works on. The CPU copies one once a slot.

The bench image, `test_apps/decode_bench`, has a decode in progress and monitor buffers of its own, the same size and placement as the firmware's. Beside them in PSRAM it keeps the decodes it can run ahead.

### The QSO log's journal and index

The QSO store keeps three buffers ([logging.md](logging.md), **The store on the main board**):

- the whole journal (`kImageBytes`, the size of the `storage` partition);
- its index, one entry for each QSO it can hold (`kEntries`);
- the call table (`kCallSlots` slots).

The journal's buffer is sized to the `storage` flash partition, so the flash fills before the buffer does. On a board whose partition table gives `storage` 3 MB, the journal's limit is the partition's size, which is read at the start.

The main loop reads these buffers for each log read and each QSO. Decode never touches them, and they are loaded at boot before decoding starts.

### The heard ring

The heard ring keeps every decode since boot ([decode.md](decode.md), **The heard ring**) in three buffers:

- the records (`kHeardRecords` of them), about 9 h of a busy FT8 band;
- a table of sender calls (`kHeardCalls`);
- scratch in which a summary sorts SNRs, one entry for each record.

Only the main loop writes and reads the ring, adding each decode as it goes to the sidekick. The ring is in RAM only, so a restart starts it empty.

### The HL2's buffers and the Ethernet driver's

The HL2's transport keeps its packet buffers and a ring of samples. The ring holds half a second of three receivers. It is filled as packets arrive and read by the ingest task, and the chunk the reader works in is beside it.

The Ethernet driver's DMA buffers are a different matter: they are heap, in internal RAM, and ESP-IDF's driver allocates them only when the HL2's interface first starts ([main_board.md](main_board.md), **Ethernet**). There are 30 receive buffers and 10 transmit buffers, of 1,600 bytes each; the transmit count is ESP-IDF's default.

The receive buffers are sized for a settings save. A save to flash stalls every task, and the packets that arrive meanwhile wait in the driver. Because one HL2 packet fits one buffer of this size, they hold the 30 packets that arrive during a save. ESP-IDF's default of 20 buffers of 512 bytes held six packets, and two receivers lost packets at every save.

### Front ends and read buffers

The QMX's first front end is in internal RAM. Its others, one fewer than `RX_MAX_CHANNELS`, are static in PSRAM: they serve the channels beside the first, such as FT4 beside FT8 ([decode.md](decode.md), **FT4**). All of the HL2's front ends, `RX_MAX_CHANNELS` of them, are static in PSRAM.

Two read buffers are static in PSRAM with them: the ingest task's, one block (`kIngestBlock` samples) for each channel, and the capture task's, one block.

### The smaller pieces

The heard-grid table holds the grid of each station heard, which the sequencer reads when a QSO is logged. It is allocated on first use. When there is no RAM for it the table is null, and then nothing is noted.

Code in internal RAM is placed by ESP-IDF's `*_IN_IRAM` options and is not ours to size. It comes from the same memory as the data.

### Measured

Capture in PSRAM against capture in internal RAM, from `BDRY`'s `mon` on 20 m, with the same build run both ways (2026-10-31):

| Capture buffers in | `mon`, a slot |
| --- | --- |
| Internal RAM | 323.0 ms |
| PSRAM | 324.8 ms |

PSRAM therefore costs capture about 0.6%.

**In the code**

| What | Where |
| --- | --- |
| A channel's capture buffers | `s_channel_buffers`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| A channel's decode state | `s_channels`, `components/decode_pipeline/decode_pipeline.cpp` |
| The decode in progress | `decode_core_t`, `components/decode_pipeline/include/decode_core.h` |
| A slot's decode results | `s_result`, and `result` in `decode_pipeline_apply()`, `decode_pipeline.cpp` |
| The bench's decodes run ahead | `s_ahead`, `test_apps/decode_bench/main/bench_core.c` |
| The QSO log's journal, index and call table | `s_image`, `s_entries`, `s_call_slots`, `components/qso_log/qso_log_store.cpp` |
| Their sizes | `kImageBytes`, `kEntries`, `kCallSlots`, `qso_log_store.cpp` |
| The heard ring's records, calls and scratch | `s_heard_records`, `s_heard_calls`, `s_heard_scratch`, `decode_pipeline.cpp`; `components/heard_ring/include/heard_ring.h` |
| Their sizes | `kHeardRecords`, `kHeardCalls`, `decode_pipeline.cpp` |
| The HL2's packet buffers and ring | `s_rx`, `s_tx`, `s_iq`, `s_ring_storage`, `poe_p4/main/hl2_transport.cpp` |
| The ring's size | `kRingBytes`, `hl2_transport.cpp` |
| The HL2 reader's chunk | `s_read_frames`, `s_one_frames`, `hl2_transport.cpp` |
| The Ethernet driver's receive buffers | `CONFIG_ETH_DMA_RX_BUFFER_NUM`, `CONFIG_ETH_DMA_BUFFER_SIZE`, `poe_p4/sdkconfig.defaults` |
| The QMX's front ends past the first | `s_iq_frontend_more`, `poe_p4/main/qmx_transport.cpp` |
| The HL2's front ends | `s_frontends`, `hl2_transport.cpp` |
| The ingest task's and the capture task's read buffers | `s_ingest_tmp`, `s_drain_tmp`, `kIngestBlock`, `ft8_audio_pipeline.cpp` |
| Port A's outbound queue | `s_out`, `components/porta/porta.cpp`; `components/porta/include/porta_out_queue.h` |
| The heard-grid table | `table()`, `components/decode_pipeline/heard_grid.cpp` |
| Task stacks | the `xTaskCreate*` calls in `poe_p4/main` and `components` |

## A channel's buffers

Each channel's buffers are fixed at build time, and what a channel uses of them is worked out when it starts ([decode.md](decode.md), **Channels**). One struct, `ChannelBuffers`, is a channel's set of capture buffers.

### A channel takes no internal RAM

A channel's capture buffers, its decode state and its slot's results are all static in PSRAM, and a run of the pipeline allocates nothing for a channel. So a channel's buffers take no internal RAM, static or heap. Decode runs there within about 0.2% of its time in internal RAM, and capture within the figure given above under **Who owns the large pieces** ([decode.md](decode.md), **Measured (2026-09-23/24)**).

The number of channels is therefore a question of PSRAM and CPU. Internal RAM stays for what must be there: DMA buffers, task stacks and the network stack.

What a channel does take from internal RAM is two things: its state on the capture task's stack, about 1 KB, and, for a QMX's FT8 channel, the first front end.

The decode queue's storage grows with the number of channels, and it is in PSRAM with them, which it can be because no interrupt touches the queue. Doubling the channel count from 2 therefore cost no static internal RAM (Measured, below).

Keep it so: a new per-channel buffer goes in `ChannelBuffers`, or beside the channels' decode state.

### Capacity is a build constant

`RX_MAX_CHANNELS` sets how many sets of buffers the image has. Each set is sized for the largest configuration a channel runs: FT8 at t2/f2 for the waterfall and the FFT, and FT4 for the count of blocks in a slot (`kChannelBlocksMax`). Here t2/f2 is a waterfall subdivided by 2 in time and by 2 in frequency ([decode.md](decode.md), **Settings**).

Another channel, or a larger search, is a change to those constants, and the build places it or fails. The roadmap's t4 decode search, which subdivides time by 4, is one such change (row [n2e7](../ROADMAP.md#n2e7)).

### Use is checked at start

When a channel starts, the monitor's set-up works out what the channel needs from its mode and its subdivisions. It refuses a channel that its set cannot hold, and logs both sizes. The channel's start does the same for the block and its gains.

The pipeline then does not start, and the radio bar, the web app's line for the radio's state, says so from the `decode_failed` flag. Nothing falls back to the heap (**Adding a buffer**, rule 4).

A smaller mode in a larger set uses part of it: FT4 runs in a set sized for FT8.

### Nothing is shared between channels' capture

Each channel has an FFT plan and a window of its own, as well as its waterfalls. There are two reasons. kiss_fft's plan carries scratch that it writes during a transform, so two channels on two tasks could not share one. And two modes have different FFT sizes.

Host tools take another path: they call `monitor_init()`, which allocates each buffer to size with `malloc`, so they can run any configuration.

### Measured

With the channel count doubled from 2 to 4 and HL2 transmit built in, the internal statics were 84,924 bytes, just inside the budget of 85,000 (2026-12-15; **How it is checked**, At build time).

**In the code**

| What | Where |
| --- | --- |
| The number of channels | `RX_MAX_CHANNELS`, `components/protocol/include/channel_limits.h` |
| One channel's set of capture buffers | `ChannelBuffers`, `components/ft8_audio_pipeline/ft8_audio_pipeline.cpp` |
| The sizes a set is built for | `kChannelWaterfallBytes`, `kWaterfalls`, `kChannelNfftMax`, `kChannelBlocksMax`, `kIngestRingSamples`, `ft8_audio_pipeline.cpp` |
| The decode queue's storage | `queue_storage`, `ft8_audio_pipeline.cpp` |
| Checking a channel against its set | `monitor_init_buffers()`, `components/ft8_lib/common/monitor.c` |
| What a configuration needs | `monitor_sizes()`, `monitor.c` |
| Checking the block and its gains | `channel_start()`, `ft8_audio_pipeline.cpp` |
| Host tools' buffers | `monitor_init()`, `monitor.c` |

## How it is checked

Memory is checked once at build time and read in two places on the running device. The build-time check is one script, `tools/check_ram_budget.py`.

### At build time

The script runs after every `poe_p4` build, local and CI. It prints the total of the internal statics and the 15 largest, and fails the build when the total is above `BUDGET_BYTES`. The script is the only place that number is set.

The budget is a decision, and this is where it is recorded: 85,000 bytes, set on 2026-10-31. That was about 24 KB above the roughly 61,000 bytes the build used once the capture path had moved to PSRAM, and that margin is for small internal statics. A change that raises `BUDGET_BYTES` changes this paragraph with it, and says why.

The script counts static **internal** DRAM only, the `.dram0` and `.dram1` sections. PSRAM's `.ext_ram.bss` is outside that figure, and so is the code in internal RAM.

A buffer nobody uses passes the budget, so read the list when a change adds to it.

### On the device

The console's `HEAP:` lines give the heap's state as the pipeline starts. Each line gives the free, minimum-free and largest-block figures for internal RAM (`int`), and the free and largest-block figures for PSRAM (`psram`). They are printed at three points: `AUDIO_PIPE_BEFORE_MONITOR_INIT`, `AUDIO_PIPE_AFTER_MONITOR_INIT` and `AUDIO_PIPE_AFTER_SAMPLE_BUFFERS`.

The two kinds of RAM are read apart because, with `CONFIG_SPIRAM_USE_CAPS_ALLOC`, `MALLOC_CAP_8BIT` spans both.

Measured on 2026-10-30, on build `continuous-8-g47a542d` with a QMX attached. These readings are from before the line reported the two kinds apart, so each is one `MALLOC_CAP_8BIT` figure:

| When | `free` | Largest block |
| --- | --- | --- |
| At `AUDIO_PIPE_BEFORE_MONITOR_INIT` | 172,264 | 90,112 |
| At `AUDIO_PIPE_AFTER_SAMPLE_BUFFERS` | 165,848 | 86,016 |
| At the pipeline's restart after a QMX power cycle | 154,960 | 65,536 |

In that run `monitor_init()` took 132 bytes of heap. The third row shows that the heap fragments across reconnects, which a static waterfall does not need to survive.

### Across QMX reconnects

Two seconds after the USB host drops the QMX, the main board logs `USBC gone n<count> int <free>/<largest> ps <free>/<largest>` on the Port A log and on the console. The host core frees a device only once every client has closed it, so the reading follows both the CDC close and the UAC close.

Compare reconnect cycles by this line, not by the pipeline's `HEAP:` lines. Those also hold what the session before allocated on first use (the heard-grid table), so the first reconnect looks like a loss that does not repeat.

### Free heap and the largest block are different numbers

Internal RAM is several regions, which the boot log's `heap_init` lines list. The largest block is therefore about half the free heap or less, and a heap allocation over about 64 KB can fail with plenty free.

**In the code**

| What | Where |
| --- | --- |
| The budget check and its ceiling | `tools/check_ram_budget.py`; `BUDGET_BYTES` |
| The `HEAP:` lines | `log_heap()`, `components/debug_log/debug_log.cpp` |
| The `USBC gone` line | `log_heap_after_usb_gone()`, `poe_p4/main/qmx_transport.cpp` |

## Why not

Approaches tried or turned down, and why.

### The waterfall on the heap, allocated when audio starts

The waterfall needed one contiguous block, and statics shrank the heap it came from. A few KB of new statics therefore stopped every decode at runtime, with nothing to show it at build time (2026-10-24).

Freeing the block at each stop was no better. Small allocations made while the radio was away split the space, and decoding did not restart after a power cycle. Kept for the program's life, the block was hidden from every build-time tool all the same.

### A static buffer for the small configuration, `malloc` for the large

The firmware's configuration outgrew the static buffer, and the `malloc` always ran. So 80,538 bytes of BSS sat unused in the image, while docs described them as the decoder's arena.

### C++ streams for parsing and formatting

One `istringstream` in the decoder and one `ostringstream` in `station_serialize()` linked the C++ locale machinery. Removing both took 4,624 bytes of statics and about 172 KB of flash out of the image (2026-10-30).

### FreeRTOS's functions in flash

The option `CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH` moves code out of internal RAM, and the heap gets the space. It is left off, because it spends CPU to buy RAM, and what the P4 is short of is CPU before a slot's boundary, not internal RAM ([decode.md](decode.md), **The work budget**).

The functions it moves are the queue and semaphore calls that ingest, USB and Ethernet make on every read and every packet, and nothing has timed them from flash.

ESP-IDF 6.0 does this with no option, so a move to 6.x brings it. Turn the option on when internal RAM is what is short, with `SLOT` and `BDRY` timed both ways.

Measured with `idf.py size`, with the option added to `sdkconfig.defaults` (2026-11-23):

| What | Bytes |
| --- | --- |
| Internal `.text` without the option | 94,432 |
| Internal `.text` with it | 77,868 |
| Code taken out of internal RAM | 16,564 |
| Added to flash | 15,826 |

### Freeing a large buffer to lend its space to another mode

This fails by the same fragmentation: a small allocation lands in the freed hole before the next large one. Two modes that never run together share one static buffer instead, with one owner at a time.
