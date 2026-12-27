# Logging: the ADIF record, and the four-place field chain

micro-FT8 logs every completed contact on the main board, and the operator downloads the log from the web app as files that pota.app and the SOTA database accept unedited. This document follows a contact from completion to download: how the record is written, stored, carried between the boards, and rebuilt as a file in the browser. What is still planned for activations is in the activator-mode epic ([I18](../roadmap/activator-mode.md)).

Three ideas organise this area:

1. **One writer, one store.** One function turns a completed contact into a record, and one append-only journal, kept whole in memory, holds every record under an ID.
2. **Export is rebuilt, not copied.** The browser writes each line of a download from fields that were parsed on the main board, so a field must exist in four places to reach a file.
3. **The record holds every reference, and the export splits them.** A record lists every park or summit of an activation, and the browser makes the one file per park that POTA wants.

**Terms.** The terms every doc shares are defined in full in [system.md](system.md), **Terms**.

- A **QSO** is one completed two-way contact.
- **ADIF** is the text format that loggers and award sites exchange: a record is a run of `<tag:length>value` fields ending in `<eor>`.
- The **main board** (an ESP32-P4, "the P4") decodes, transmits and keeps the log.
- The **sidekick** (an ESP32-S3) serves the web app and relays between the browser and the main board ([sidekick.md](sidekick.md)).
- **Port A** is the serial link between the two boards, carrying framed messages ([sidekick.md](sidekick.md), **Port A: the link to the main board**).
- **Autoseq** is the sequencer that runs each QSO's exchange of messages ([autoseq.md](autoseq.md)).
- A **slot** is one transmit or receive period, 15 s in FT8.
- A **channel** is a dial and a mode, FT8 or FT4 ([autoseq.md](autoseq.md), **The queue**).
- The **dial** is the radio frequency that a signal's audio offset counts from, such as 14.074 MHz.
- The **QMX** and the **HL2** are the two radios the station can drive ([radio.md](radio.md), [hl2.md](hl2.md)).
- **POTA** (Parks on the Air) and **SOTA** (Summits on the Air) are award programmes in which an operator *activates* a park or a summit.
- A **reference** names the park or summit of an activation, such as `US-1234` or `W7O/CC-001`.
- An **n-fer** is one activation of several references at once; a 2-fer is two parks.
- A **hunter** works activators, finding them through **spots**, online notices of who is on the air and where.
- **Park-to-park** (P2P) and **summit-to-summit** (S2S) are contacts between two activators.
- **QRZ** and **LoTW** are online logbooks that operators upload QSOs to.
- The station's **own** QSOs are the ones it logged. An **imported** record came from the operator's QRZ logbook.
- A **dupe** is a station already worked today on the same band. During an activation only a QSO logged at one of the station's references counts, because each park or summit is a separate log.
- **Operate** and **QSOs** are tabs of the web app: the operating screen, and the log ([webapp.md](webapp.md)).

The flow, end to end: autoseq reports a completed QSO to the writer, which builds an ADIF record and appends it to the store's journal. When a browser asks for a page of the log, the reader parses each stored record into fields, and the main board sends each QSO as one wire row over Port A. The sidekick turns the rows into JSON, and the web app's builder writes that JSON as ADIF lines into the files the operator downloads. Two writes go the other way: the web app's QRZ sync imports records from the operator's QRZ logbook, and sets fields on records the station holds.

```mermaid
flowchart LR
    subgraph main["Main board"]
        autoseq["Autoseq<br/>a QSO completes"] --> writer["The writer<br/>builds the ADIF record"]
        writer --> store[("QSO store<br/>qso.jrn, held in memory")]
        store --> reader["The reader<br/>record to fields"]
        reader --> row["Wire row<br/>one QSO per frame"]
    end
    subgraph sk["Sidekick"]
        json["/api/log/entries<br/>rows as JSON"]
    end
    subgraph browser["Browser"]
        builder["The builder<br/>fields to ADIF lines"] --> files["Downloads<br/>a day, one file per reference,<br/>the full log"]
        qrz["QRZ sync"]
    end
    row -- "LOG_PAGE over Port A" --> json
    json --> builder
    qrz -- "LOG_IMPORT, LOG_SET" --> store
```

## The writer

One function, `adif_log_entry()`, logs every completed QSO, as a record in the station's QSO store (**The store on the main board**, below). Nothing else writes a QSO, so every rule about what a record contains is here. Autoseq reports a completed QSO through a callback on the main board, which builds a snapshot of the station from its settings and hands it to the writer.

### What goes into a record

**Mode and frequency.** The mode is the mode of the QSO's autoseq entry, FT8 or FT4 ([autoseq.md](autoseq.md), **The queue**). `FREQ` is the dial of the QSO's channel, the dial of its mode on that band, which is how WSJT-X logs it. An FT4 QSO made beside FT8 therefore logs FT4's dial, 14.080 MHz on 20 m, which is FT8's dial plus the band's FT4 offset. The frequency is written in MHz with at least three decimals, and more only where the dial has them, so 40 m FT4's 7.0475 is not rounded.

**Band.** The band is taken from the dial of the QSO's channel, not from the band the radio is set to. Because an HL2 can listen to two bands at once, the two may differ. The band name is upper-cased for the ADIF `BAND` tag, `20m` to `20M`, because POTA requires `BAND` with its unit (**What POTA and SOTA require**).

**Comment.** The writer replaces two macros in the station's comment, `/Radio` and `/Grid`, with the radio's name and the station's grid. The name is the first word of the model a QMX reports with its band version: `QMX 60-15m` gives QMX, and `QMX+ 160-6m` gives QMX+. It is QMX before a QMX has been read, and HL2 when the station's radio is an HL2, which reports no model.

**Activation references.** The station's `act_refs` setting holds the references being activated, for example `POTA:US-1234,SOTA:W7O/CC-001`. The station's settings code validates and upper-cases it, not the writer. The writer splits it by programme into two comma lists, `MY_POTA_REF` and `MY_SOTA_REF`, with the `POTA:` or `SOTA:` prefix removed. With no activation neither tag is written, the same convention as an empty grid or comment.

**The 10-minute repeat.** The writer skips a QSO that was already logged in the last 10 minutes with the same call, band and mode. All three are in the key because POTA counts a contact by each: a station worked on FT8 and then on FT4, or on 20 m and then on 40 m, is logged both times. The same window, asked in a decode's band and mode, is autoseq's recently-worked check and what greys a decode in the list ([autoseq.md](autoseq.md), **Where entries come from**).

### The record's layout

A pure formatter writes the record's fields in a fixed order, and omits an optional field that has no value instead of writing it empty:

`call, gridsquare, mode, qso_date, time_on, freq, band, station_callsign, my_gridsquare, rst_sent, rst_rcvd, comment, my_pota_ref, my_sota_ref`

**FT4 is written `MODE` MFSK, `SUBMODE` FT4**, with `submode` straight after `mode`. That is how ADIF defines FT4 and how LoTW takes it. FT8 is written `MODE` FT8. Only the stored record splits the mode in two: the reader folds a `SUBMODE` back into the mode, so the QSOs tab and the wire row say FT4, and the web app's builder writes MFSK and FT4 again at export.

The web app's builder mirrors this order field for field, so that a download merges cleanly with existing archives (**The four-place field chain**). One field differs, so an exported record is not byte-identical to the stored one: the stored `TIME_ON` has six digits and the export's has four, because the wire row carries the time as `HH:MM`.

### What is not logged yet

Three things an activator's log could carry are missing: a grid finer than four characters, the operator's state, and the park or summit of the station worked.

**Not yet built** (epic [I18](../roadmap/activator-mode.md), **Later** and row [w5nj](../ROADMAP.md#w5nj)): `MY_GRIDSQUARE` still logs at 4 characters (`grid_ft8_4()`, `poe_p4/main/porta_host.cpp`), not the 6 or 8 ADIF allows. `MY_STATE` and the other station's reference (`POTA_REF`/`SOTA_REF`, for park-to-park and summit-to-summit) are not logged: neither has a data source yet.

**In the code**

| What | Where |
| --- | --- |
| The writer | `adif_log_entry()`, `components/qso_log/adif_logger.cpp` |
| The callback and its snapshot of the station (`s_station`) | `log_adif_entry()`, `poe_p4/main/porta_host.cpp`; `AdifStationSnapshot` |
| The frequency in MHz, three decimals or more | `adif_freq_mhz()`, `components/adif/adif.cpp` |
| The band of a dial | `adif_band_for_hz()`, `adif.cpp` |
| The `BAND` tag, upper-cased | `format_adif_band_tag()`, `adif_logger.cpp` |
| The `/Radio` and `/Grid` macros | `expand_comment_macros()`, `adif_logger.cpp` |
| The radio's name | `adif_radio_name()`, `adif_logger.cpp`, from `radio_config_t::model` |
| Validating and upper-casing `act_refs` | `normalize_act_refs()`, `components/station/station.cpp` |
| Splitting `act_refs` into the two lists | `split_act_refs()`, `adif_logger.cpp` |
| The duplicate key: call, band and mode | `adif_logger_dedupe_key()`, `adif.cpp` |
| The record's layout | `adif_format_log_record()`, `adif.cpp` |

## The store on the main board

Every QSO the station logs is a record with an ID in the QSO store. The store is one append-only journal, the file `qso.jrn` on the `storage` flash partition. The whole journal is held in PSRAM with an index beside it, so every read is answered from memory.

The store is a separate component, and the station holds exactly one copy of it, in `qso_log_store.cpp`. That copy is called only at boot and from the main loop, the loop that logs QSOs and answers Port A.

### The journal

- A record is its ADIF fields under a 32-bit ID.
- A change to a record is a small entry that names only the fields that changed. A delete is one entry.
- Nothing is rewritten in place and nothing compacts the journal, so it only grows until the log is cleared.
- Each entry carries a CRC, so a write cut short or a damaged entry is dropped at load and logging carries on.

The journal's format is frozen from 1.0: it is the one an update must keep (row [n75z](../roadmap/release-1-0.md#n75z)). The index is rebuilt at every start and may change freely.

### Record IDs

The store's record ID is a QSO's identity. A service's ID, such as QRZ's `APP_QRZLOG_LOGID`, is one reference among several, because LoTW, POTA and SOTA issue none.

A record counts as sent to QRZ when it carries QRZ's ID or `QRZCOM_QSO_UPLOAD_STATUS` Y. The second test is needed because QRZ refuses a QSO it already holds without naming its ID.

An ID is never given out twice in normal running. Damage that destroys the newest record does give its ID out again, because the next ID follows the highest one the load kept. That matters because a browser holds IDs: the QRZ sync's write-back names a record by one.

### At boot

The journal is read into its buffer and loaded before decoding starts. Damage is handled in three ways:

- A write cut short leaves bytes after the last whole entry. The file is cut back to that entry.
- Damaged entries inside the journal are passed over and counted.
- A journal this build cannot read leaves the station not logging. The file is left untouched, not written over.

The boot log says what happened: `qso.jrn loaded: <n> QSOs, <bytes> bytes, in <ms> ms`.

### Converting the daily files

With no journal, the daily files are converted once. The daily files are the layout the journal replaced, one `YYYYMMDD.adi` file for each day. The station writes only the journal. The conversion is an exception to the repo's rule against carrying old formats before 1.0 (maintainer, 2026-11-19). That rule is **Before 1.0: do not carry the past** in [AGENTS.md](../../AGENTS.md). When the conversion comes out is open ([release-1-0.md](../roadmap/release-1-0.md), **Open**).

1. Every daily file is read, oldest first, so IDs follow the order the QSOs were logged. Each record is added to a journal built in RAM.
2. The journal is written once, to a temporary file that is then renamed.
3. Only then are the daily files deleted, and only when every record in them was taken. One refused record (no call, or too long) keeps all the files, and the console log names it.

Whether every record was taken is kept in the journal, under the key `converted`. A cut between the journal's write and the files' deletion is therefore finished at the next start. With no daily files either, the journal starts empty.

### Logging a QSO

Logging a QSO appends one entry to the journal.

**None is logged while the clock is unset.** It would be dated in 1970 and sort below every other QSO. The transmit trigger already refuses an unset clock ([time.md](time.md), **Unset is a real state**), and the check in the writer makes the rule hold whatever else comes to log.

An append is all or nothing: because the store's offsets must match the file's, one that fails partway is cut back to the file's length before. A QSO that could not be logged is a warning on the console.

### Reading a page

A browser reads the log by record, a page at a time, with the `LOG_PAGE` message. A page is the store's records newest first by `QSO_DATE`, `TIME_ON` and ID, older than a cursor made of those three. The request can narrow the page to the records QRZ lacks, to one date, or to one call.

The store answers in one pass over the index, keeping the newest rows of the page as it goes. With a call, the pass covers that call's records alone, found through the call table. The same pass works out a summary of all the records that match, which follows the rows in a `SUMMARY` frame:

- how many records match;
- the oldest and the newest `QSO_DATE`, and how many distinct dates there are;
- each band and mode with its count, most first, at most 12 of them, and how many there were in all.

Every row carries its record's ID and date. This is the only read of the log: the QSOs list, its downloads, the map's QSO layer, the QRZ sync, and Operate's read of today's QSOs during an activation all page through it ([webapp.md](webapp.md), **QSOs**).

**A page is at most 32 rows, whatever is asked.** The reply goes out through the Port A queue, which holds 48 frames and drops its oldest when full. Those would be the page's newest rows, gone with no sign. A page cut at 32 rows ends at its oldest row, so the next page, asked from that row, loses nothing.

A page is answered whole in one pass of the main loop, and the console logs how long it took: `LOG_PAGE flags=… entries=<n> of <total> … in <us> us`.

### Importing from QRZ

The `LOG_IMPORT` message carries a record from the operator's QRZ logbook, or a slice of one, named by its QRZ ID:

- **No record carries that QRZ ID.** A record is added and marked imported. It needs the call, and a later slice sets its fields on that record.
- **The ID belongs to one of the station's own QSOs.** The record takes only QRZ's ID and confirmation, the region fields (`dxcc`, `cont`, `state`, `cnty`, `cqz`, `ituz`), and a grid if it lacks one. What the station logged stays as it logged it.
- **The same slice is sent again.** Nothing changes.

Each row of a page says whether its record was imported. The QSOs list, its summary and the callsign card read imported records together with the station's own. The downloads and the QRZ sync ask for the station's own alone, with `own=1`.

### What the log knows of a station heard

For each decode, as it goes to the sidekick, the main board asks the log about the station that sent it. The answer is three bits:

1. worked on any band;
2. worked on the band the decode was heard on;
3. a dupe: worked on that band today, and during an activation at the station's references.

Each bit is one lookup through the call table, about 11 µs each. The lookups cover the whole log, imported QSOs included, and count FT8 and FT4 as one mode. While the clock is unset there is no "today", so the third bit is never set. The bits ride the `DECODE` message ([webapp_decodes.md](webapp_decodes.md), **Worked and activation cues on decodes**).

### Setting fields on a record

The `LOG_SET` message sets any field on a record, from any paired browser. The store takes the fields as a patch and writes one journal entry, and an empty field removes that field. A set is refused only for a record the store does not hold, or for fields it will not take: a removed call, or a value too long. The QRZ sync writes QRZ's ID and the upload mark back this way.

### Deletes

Deleting a day removes the station's own QSOs of that day, with one journal entry each. It is refused for today's QSOs while the station is transmitting, decoding or streaming.

Clearing the log, from **Clear all ADI files** on the QSOs tab or a factory reset, writes a new, empty journal with a new identity in place of the old one. It also deletes any daily file a partial conversion left.

### Sizes

The store's buffers are static in PSRAM ([memory.md](memory.md)). The journal's buffer is sized to the `storage` partition, 7.875 MB ([main_board.md](main_board.md), **Flash layout**). The flash therefore fills before the buffer does, and the free-space line on the QSOs tab is the limit's warning.

On a board whose partition table has not grown, the partition is smaller than the buffer, and the journal's limit is the partition's size. A journal larger than the limit is not loaded and is left as it is.

A record is 209 to 235 bytes as the station writes it, so the journal holds about 34,000 QSOs. By the load rate below, a journal that size loads in about 2 s; this is not yet measured.

### Measured

**On the bench** (`test_apps/qso_store_bench`, 2026-11-25, on the P4):

| What | Result |
| --- | --- |
| Loading the journal | about 0.27 µs per byte; 56 ms for 1,000 of the station's QSOs |
| One call's QSOs, for a call worked five times | 11 µs |
| One pass over the index, 1,000 QSOs | 54 µs |
| One pass over the index, 19,000 QSOs | 7 ms, because the index does not fit the L2 cache |
| A record as QRZ sends it | 904 bytes; 340 cut to the fields the import takes |

**Against the daily files, on the station** (2026-11-26), with the maintainer's 294 QSOs over 15 days and a QMX decoding a busy 40 m. Commit `2e635d7` is the daily files and `f3fc825` the store.

| What | Daily files | The store |
| --- | --- | --- |
| A page of 10 rows (`FILE_READ`), median | 9.4 ms | 2.7 ms |
| The same, at most | 31 ms | 9.1 ms |
| The list of days (`FILE_LIST`) | 50 ms | under 1 ms |
| `storage` used | 104 KB | 80 KB |

A page was slower with the daily files because a day's file was parsed from its top for every page. The store, in the same run:

| What | Result |
| --- | --- |
| The first boot's conversion | 819 ms |
| A later boot's load | 69 ms |
| Logging a QSO | 37 to 38 ms, nearly all of it the flash sync of its 241-byte entry |
| A QSO logged 2 s before PROG (the main board's programming port) was pulled | there at the next boot, loaded in 51 ms |

Decode's slot times showed no change that either build could be tied to, and there was no `waited` line in either.

**In the code**

| What | Where |
| --- | --- |
| The store, and the journal's format | `components/qso_store/`; `components/qso_store/include/qso_store.h` |
| The station's one copy of the store | `components/qso_log/qso_log_store.cpp` |
| The next ID | `index_entry()`, `components/qso_store/qso_store.cpp` |
| Loading at boot | `qso_log_store_start()`, `qso_log_store.cpp`, called from `poe_p4/main/main.cpp` |
| Converting the daily files | `convert_or_create()`, `qso_log_store.cpp`; each record through `qso_store_add()` |
| Appending a QSO | `qso_log_store_add()`, `qso_log_store.cpp` |
| No logging with the clock unset | `adif_log_qso()`, `components/qso_log/adif_logger.cpp` |
| The all-or-nothing append | `storage_file_append()`, `components/storage_service/storage_service.cpp` |
| A page of the log | `qso_log_store_page()`, `qso_log_store.cpp`; `qso_store_page()`, `components/qso_store/qso_store_query.cpp` |
| The summary | `QsoStoreSummary`, `qso_store.h` |
| The 32-row limit | `kLogPageRows`, `poe_p4/main/porta_host.cpp` |
| Importing from QRZ | `qso_log_store_import()`, `qso_log_store.cpp`; `qso_store_import_kept()`, `qso_store.cpp` |
| The imported mark | `kQsoStoreForeign`, `qso_store.h` |
| What an import sets on an own QSO | `kQsoLogImportOwnTakes`, `components/qso_log/include/qso_log_store.h` |
| The station's own records alone | `PORTA_LOG_PAGE_OWN`, `components/porta_proto/include/porta_proto.h` |
| What the log knows of a station heard | `qso_log_store_worked()`, `qso_log_store.cpp`; three calls of `qso_store_worked()` |
| Asking it for each decode | `decode_pipeline_set_worked()`, `components/decode_pipeline/decode_pipeline.cpp` |
| Setting fields on a record | `qso_log_store_set()`, `qso_log_store.cpp`; `qso_store_patch()`, `qso_store.cpp` |
| The journal's size limit | `image_limit()`, `qso_log_store.cpp` |

## The four-place field chain

A page of the log never carries raw ADIF across Port A. The main board parses each stored record into fields, the fields cross in a wire row, `porta_qso_entry_row_t`, and the browser rebuilds each ADIF line from them. The protocol header records the reason for parsed rows.

A field the operator needs in an exported file therefore has to exist in four places, in order:

1. **The writer** puts the field in the stored record (**The writer**, above).
2. **The reader** parses each stored record back into fields, tag by tag and honouring the byte length each tag declares, for both the QSOs tab's display and the export.
3. **The Port A wire row** carries one QSO's fields in one frame of a `LOG_PAGE` reply. Besides the ADIF fields, the row carries the record's ID and date.
4. **The JS builder** rebuilds the ADIF line from the row's fields, in the same order as the writer's formatter.

**Skipping any one of the four is a quiet failure, not a crash.** The field reaches the station's log correctly, and the export silently drops it.

### Adding a field to the wire row

The wire row is a list of length-prefixed fields with no tags: a field is known by its position in the byte stream. Adding a field is therefore a breaking wire change, which by the header's rule bumps `PORTA_PROTO_VERSION`.

The station's activation references are the worked example: `my_pota_ref`, `my_sota_ref` and `band` are in all four places.

The row must also fit one frame, whose payload is at most 255 bytes (`PORTA_PROTO_MAX_PAYLOAD`). Its worst case is 230 bytes. The other station's references, `pota_ref` and `sota_ref`, are therefore deliberately left out of the wire row for now: with the station's two reference fields they would push the worst case past the limit, and nothing reads them yet.

### Where this is going

The plan is to stop fitting a record to one frame: a record too large for a frame is sent as a stream, and each stage handles the fields it uses and passes the others on untouched.

**Nothing is to be sized to a Port A frame, and a record is to be named fields from end to end** (decided; **not yet built: row [syb2](../roadmap/ideas.md#syb2)**): where a record does not fit a frame the answer is a stream, not a narrower record, and code names the fields it needs and passes the rest through.

**In the code**

| What | Where |
| --- | --- |
| The wire row, and the reason rows are parsed | `porta_qso_entry_row_t` and the comment above it, `components/porta_proto/include/porta_proto.h` |
| The reader | `parse_record_line()`, `components/qso_log/qso_browse.cpp`, into a `QsoLogEntry` |
| Encoding and parsing the row | `porta_proto_encode_file_entry_row()` and `porta_proto_parse_file_entry_row()`, `components/porta_proto/porta_proto.c` |
| The JS builder | `buildAdifRecord()`, `webapp/app/log_ui.js` |
| The version, its bump rule, and the payload limit | `PORTA_PROTO_VERSION`, `PORTA_PROTO_MAX_PAYLOAD`, `porta_proto.h` |

## The sidekick's `/api/log/entries` JSON

The sidekick is a fifth place in practice, though not part of the wire-format cost above. One function, `file_entries_json_add()`, copies every field of every wire row, JSON-escaped, into the reply that `/api/log/entries` serves the browser.

Every field in that function gets a `static` scratch buffer, not a stack local. The function runs on the sidekick's Port A receive task, `porta_rx`, whose stack is 4 KB, and past a certain number of fields its stack frame alone was enough to overflow it. The overflow was found in the field on 2026-09-15, and the function's comment records it (`sidekick/main/host_link.c`).

## Export: the per-day archive and the n-fer split

The web app's QSOs tab puts a header on each UTC day of QSOs, and each header has a download link. A second link downloads the whole log. All of the export is in one file, `webapp/app/log_ui.js`.

### A day's download

**Download ADI**, on a day's header, gives one of two things, never both:

- **On a day with no activation reference: one file.** It holds the day exactly as the station wrote it, every QSO, unedited.
- **On a day with any reference: the n-fer split**, described next, and no single file. The link's text then shows the count, for example "Download ADI (2 POTA, 1 SOTA)".

### The n-fer split

N-fer expansion happens at export, not on the device. The station's record, with every reference in a comma list, is the right shape for an archive but not an upload format, because POTA does not read `MY_POTA_REF` (**Why not**). So the split makes one file for each reference:

1. The day's distinct POTA and SOTA references are counted.
2. Every row goes into a bucket for each reference it carries. A QSO logged during two simultaneous activations, a 2-fer, lands in both buckets.
3. Each bucket becomes one file. In it, the raw comma lists are replaced by the one field form that the programme's importer reads (**What POTA and SOTA require**): `MY_SIG` = `POTA` and `MY_SIG_INFO` = the park for a POTA bucket, `MY_SOTA_REF` = the summit for a SOTA bucket.
4. The files download one after another, about 150 ms apart.

A file's name follows Ham2K PoLo's `CALL@PARK-YYYYMMDD.adi`. A SOTA reference's `/` is swapped for `-` in the name, because a `/` cannot sit in a filename.

The downloads are staggered because a `Blob` and `<a download>` click that fires several at once is not guaranteed to land them all. The spacing was tested on desktop browsers and iOS Safari before the split shipped.

### The full download

**Download full ADI** is every day, concatenated. It is the archive, not a submission export, so the split does not touch it. It is the one download in which `MY_POTA_REF` and `MY_SOTA_REF` appear as the raw comma lists the station wrote.

### What every download has in common

**Every download's header says what wrote it.** It carries `ADIF_VER` 3.1.4, `PROGRAMID` micro-FT8, and the page's build as `PROGRAMVERSION`, which loggers and TQSL, LoTW's signing tool, read to say where a file came from (maintainer, 2026-11-27). The records' fields follow ADIF 3.1, with `SUBMODE` FT4 from 3.1.1.

ADIF has no field that says this on a single QSO, and neither has QRZ. What an upload to QRZ carries of micro-FT8 is the comment the station logs, "micro-ft8 / QMX".

**Both downloads hold the station's own QSOs only.** A QSO imported from QRZ (**The store on the main board**) is QRZ's already, and LoTW has it from wherever it was logged.

**Both read the log by record, 10 rows a page**, as the QSOs tab does. Each page is asked from the last row of the one before, a day's with `date=`, and the newest-first pages are put back in the order logged.

The sidekick's reply holds about 18 rows. A page the reply could not hold whole says `"cut":true`, and the next request carries on from its last row, so nothing is lost. Read by day with a skip, both downloads once stopped at about 18 QSOs a day (2026-11-26). `webapp/tests/test_log_download.js` reads a 59-QSO day whole through pages cut short.

### What the split does not do yet

A park-to-park contact needs the other activator's park in the record, and one line for each of their parks in an n-fer file.

**Not yet built:** a QSO's record carrying the *other* station's reference, and a line per partner park in the n-fer split (row [w5nj](../ROADMAP.md#w5nj)).

**In the code**

| What | Where |
| --- | --- |
| A day's download: one file, or the split | `downloadDayAdif()` |
| Counting a day's distinct references | `dayActivationRefs()` |
| One bucket for each reference | `groupRowsByReference()` |
| A bucket's fields in a record | the `sig` argument of `buildAdifRecord(q, dateStr, bucket)` |
| The split's file names | `exportFileBaseName()` |
| The staggered downloads | `downloadDayNfer()` |
| The header | `adifHeader()` |
| The full download | `downloadAllAdif()` |
| Keeping the station's own QSOs | `ownRows()`, `own=1` |
| Reading the log by record | `readLogPages()`, `fetchAllEntries()`, `LOG_ENTRY_FETCH` |

## The CQ's modifier follows the activation

The CQ's modifier is the word between `CQ` and the call, as in `CQ POTA <call> <grid>`. It is the `cq_mod` setting ([autoseq.md](autoseq.md), **The queue**), and when an activation starts the station picks it for the operator.

An activation starts at exactly one transition: `act_refs` going from empty to non-empty, when the first reference is added. The modifier then becomes SOTA if any SOTA reference is present, so a mixed activation defaults to SOTA, and POTA otherwise.

The main board detects the transition while it applies the settings write, and sets the modifier in the same write, before the station's settings go to autoseq. The path that already hands a changed setting to autoseq picks it up, with no extra plumbing.

A later add or remove never works the modifier out again, so it cannot overwrite a switch the operator made with the Type control in Settings › Station ([webapp_settings.md](webapp_settings.md), **Settings › Station**).

A transmission already armed for the current slot picks up a switch. Before the trigger, autoseq's head check refreshes an armed transmission's text in place when the queue head's identity has not changed ([autoseq.md](autoseq.md)).

**In the code**

| What | Where |
| --- | --- |
| Detecting the transition and setting `cq_mod` | `porta_host_config_set()`, `poe_p4/main/porta_host.cpp` |
| Handing the station's settings to autoseq | `sync_autoseq_station()`, `porta_host.cpp` |
| SOTA or POTA: a one-line predicate | `act_refs_prefer_sota()`, `components/station/station.cpp` |

## What POTA and SOTA require

These are the external rules the writer and the export are built to. They were checked on 2026-09-26. They change without notice, so a change that depends on one re-checks it, and a real upload is the proof.

### POTA

Sources: [ADIF for POTA](https://docs.pota.app/docs/activator_reference/ADIF_for_POTA_reference.html), [Park to Park](https://docs.pota.app/docs/activator_reference/park_2_park.html), [Digital Modes](https://docs.pota.app/docs/digital_modes.html), [Hunter Guide](https://docs.pota.app/docs/hunter_guide-english.html).

- **Required:** `STATION_CALLSIGN` or `OPERATOR`, `CALL`, `QSO_DATE`, `TIME_ON` (the QSO's start), **`BAND`** with its unit (`20M`), and `MODE`.
- **Read:** `MY_SIG` = `POTA` and `MY_SIG_INFO` = the park; `SIG` and `SIG_INFO` for park to park; `MY_STATE`. With no `MY_SIG_INFO`, the uploader takes the park from a file named `CALL@PARK.adi`.
- **N-fers are one file per park,** with a QSO line for every combination: "If you are two-fer and working a three-fer activator, you generate two ADIF log files, each having three lines". Without a distinct `SIG_INFO` on each line they are "rejected as duplicates".
- ADIF 3.1.4's `MY_POTA_REF` and `POTA_REF` accept comma lists, but POTA does not read them yet (Ham2K PoLo's `src/extensions/activities/pota/POTA Notes.md`). PoLo writes both, and so does our record.
- **An activation is 10 QSOs in a UTC day.** A contact is unique by call, band, mode and park. `/P` and `/M` count as different calls.
- **P2P matching** needs both logs within 15 minutes and exactly matching callsigns, so `STATION_CALLSIGN` stays exactly what was transmitted.

### SOTA

Sources: K0NR, [Combined logging for SOTA and POTA](https://www.k0nr.com/wordpress/2022/03/logging-for-sota-and-pota/); the SOTA reflector.

- The database imports ADIF, with `MY_SOTA_REF` on every record of the activation and `SOTA_REF` on summit-to-summit contacts.
- An activation is 4 QSOs, from different stations.
- Points count only from inside the activation zone, typically within 25 m vertical of the summit.

### ADIF 3.1.6

From the [spec](https://adif.org/316/ADIF_316.htm): `POTARef` is `xxxx-nnnnn[@yyyyyy]`, and `MY_GRIDSQUARE` takes 2, 4, 6 or 8 characters.

### FT8 practice

Sources: POTA's guides; the SOTA reflector, [summit identifying on FT8](https://reflector.sota.org.uk/t/sota-summit-identifying-on-ft8/25464) and [long callsigns](https://reflector.sota.org.uk/t/newbie-activate-summit-on-ft8-with-long-callsign/38524).

- Activators send `CQ POTA <call> <grid>`. The reference does not fit the message, so hunters take it from spots. POTA's hunter guide says to work a `CQ POTA` station even with the park unknown.
- SOTA advice is a non-standard frequency, spotted with the exact frequency, offset and parity.
- Compound calls (`EA4/G7WKX/P`) lose the grid, and two compound calls cannot complete a QSO.

## Why not

Approaches turned down, and why.

- **The reference in `COMMENT`,** the WSJT-X workaround POTA's digital guide describes: no importer reads it.
- **N-fers as one upload with comma lists:** POTA does not read `MY_POTA_REF`, so the per-park files it asks for are built at export.
- **Sending the reference over the air** as free text, after 73 or in place of the sign-off: hunters take the park from spots, and a free-text slot costs a 15 s cycle per QSO. Reopen if P2P and S2S capture from spots and queue entries (row [w5nj](../ROADMAP.md#w5nj)) proves not to be enough.
- **SQLite for the store:** its amalgamation compiled for the P4 at the build's `-Og` adds 546 KB to an 870 KB image. Its durability here would also rest on a LittleFS shim that only a pulled plug on hardware could prove (PR #109, 2026-11-19).
- **Raw ADIF over Port A for export:** it reverses the recorded reason for parsed rows, for a problem the row's free space covers (`porta_proto.h`). Reopen if the row runs out of room.
