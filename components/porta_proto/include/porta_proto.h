#pragma once

// ============================================================================
// porta_proto.h — framing for the sidekick/main link (I28a, docs/architecture/sidekick.md (Port A)).
//
// Pure codec: no UART, no I2C, no globals, no ESP-IDF. Host-tested
// (host_test_porta_proto). It lives in components/ rather than main/ because
// two idf.py projects compile it -- the P4 and the sidekick -- which is
// prong 1 of docs/STYLE.md's module-placement rule.
//
// WIRE FORMAT
//
//     0xC6 | type | len | payload[len] | crc8
//
// `0xC6` is the existing companion sync byte and stays for a reason that is
// not aesthetic: main/porta.cpp decides whether a GPS or a sidekick is on
// Port A purely by listening, and 0xC6 was chosen because it cannot begin an
// NMEA sentence. Changing it would break role arbitration.
//
// The CRC covers type, len and payload -- NOT the sync byte. Sync is a
// constant, so it contributes no detection power, and excluding it means the
// checksummed bytes are exactly the ones that vary. That matters for B47: on a
// transport where framing is inherent (an I2C transaction has its own start
// and length) the sync byte is redundant and can be dropped without touching
// the CRC.
//
// WHY IT LOOKS LIKE THIS
//
// One message per frame, length-prefixed, max 255 bytes of payload. Frames
// stay small deliberately: docs/architecture/sidekick.md (Port A) requires framing that does not assume a
// stream, because B47 leaves UART-versus-I2C open, and small self-describing
// frames map onto a single I2C transaction as readily as onto a byte stream.
// A busy FT8 slot produces more decodes than fit in one frame; the polled
// design (also docs/architecture/sidekick.md (Port A)) handles that by the poller asking again, rather
// than by growing the frame.
//
// RESYNC, AND WHAT IT COSTS
//
// The decoder only looks for sync while idle. Once it has type and len it
// consumes exactly that many bytes, so a 0xC6 *inside* a payload is data and
// not a frame start -- which matters, because payload bytes are binary and
// 0xC6 will occur.
//
// A corrupt frame is dropped and the decoder returns to idle. It does not
// rescan the bytes it consumed. That is a deliberate simplification with a
// stated cost: if line noise happens to contain 0xC6 and is immediately
// followed by a real frame, that real frame is lost too. Recovery is the next
// frame -- at worst one poll interval, or one second for the beacon. Rescanning
// would recover it at the price of a buffer and a replay path, which is not
// worth it on a two-wire link between boards in the same enclosure.
// ============================================================================

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PORTA_PROTO_SYNC 0xC6u

// Bumped only when a change breaks an older peer. This is NOT the git build version the beacon
// carries -- they answer different questions, and conflating them is how a
// cosmetic rebuild reads as a protocol change.
// v2 (2026-09-28): DECODE carries its slot and the radio's dial frequency.
// v3 (2026-09-29): the QSO row carries my_pota_ref/my_sota_ref
// (architecture/logging.md); band now rides the row's own field too,
// unchanged in shape (still PORTA_BAND_MAX), so only the two new fields
// are a break.
// v4 (2026-09-30): SWR sweep (docs/architecture/radio.md, The SWR sweep): the SWEEP_START action and the SWEEP event. A v3 peer
// would answer the new action "unknown action" and ignore the event, so this is a break only in
// that the page's sweep cannot work against it; both ends are flashed together as for v3.
// v5 (2026-10-01): link stress test (docs/architecture/sidekick.md, Port A). A v4 peer logs LINK_TEST / LINK_DATA and
// does not run the test. Both ends are flashed together.
// v6 (2026-10-01): the link-test start frame carries the byte quota. A v5 peer
// ignores that start and does not run the test. Both ends are flashed together.
// v7 (2026-10-06): the FACTORY_RESET action (the sidekick's factory reset also resets the main
// board). A v6 host would NAK it as "unknown action", so a v7 sidekick refuses the reset rather
// than half doing it; both ends are flashed together as before.
// v8 (2026-10-14): the CQ is a queue entry with tries (docs/architecture/autoseq.md, Tries).
// BEACON goes; CQ_CALL, QUEUE_TRIES and QUEUE_PARITY come; QUEUE_ENTRY counts tries and carries
// the entry's parity and whether its count is its own; SLOT_STATE loses the beacon mode. Both
// ends are flashed together.
// v9 (2026-10-24): the RADIO_READ action (ask the radio for its state, IF;) and the TX HUD's
// not-keyed flag. An older host NAKs the action as unknown and ignores the flag. Both ends are
// flashed together.
// v10 (2026-10-24): the RADIO_STATE event, pushed when the radio reports a change (AI2;). An
// older sidekick ignores the event, so the chip only follows the radio when its panel is opened.
// Both ends are flashed together.
// v11 (2026-10-27): the ACTIVITY event, band activity per block during a receive slot. An older
// sidekick ignores it. Both ends are flashed together.
// v12 (2026-10-27): ACTIVITY carries a frequency mask per block and the span it covers, for the
// slot bar's strip. A v11 peer refuses the longer frame. Both ends are flashed together.
// v13 (2026-11-09): the RADIO_SET_PTT action (set the QMX's PTT outputs for an amplifier). An older
// host NAKs it as unknown. Both ends are flashed together.
// v14 (2026-11-09): RADIO_STATE carries the wanted dial. A v13 peer refuses the longer frame. Both ends
// are flashed together.
// v15 (2026-11-10): firmware updates for the main board (docs/architecture/sidekick.md, Firmware
// updates): the host sends HELLO too, the UPDATE_MODE action, and the FW_BEGIN, FW_CHUNK and FW_END
// messages. An older host sends no HELLO and NAKs the action, so it cannot be updated over Port A.
// **Those five, with the frame itself and ACK/NAK, are frozen:** their layouts never change, whatever
// this number becomes, so any two builds from v15 on can carry an update between them. A change to
// one of them is a new message type or verb.
// v16 (2026-11-10): a firmware update needs the radio off, in place of stopping a running station
// (docs/architecture/main_board.md, Firmware updates). UPDATE_MODE keeps its bytes and becomes a
// question: may a board be updated now? The host ACKs when no USB device is on its Host port and
// NAKs with the reason otherwise, and holds nothing afterwards. FW status 1 is the same refusal.
// v17 (2026-11-10): nothing checks for a radio before an update. The operator is told to switch it
// off; one left on may need switching off and on afterwards, which is all the check prevented.
// UPDATE_MODE is ACKed whatever is attached, and only because a v15 or v16 sidekick still asks
// before its own update. FW status 1 is no longer sent.
// v18 (2026-11-12): an update holds transmit off from the operator's tap to its end
// (docs/architecture/main_board.md, Firmware updates). UPDATE_MODE keeps its bytes and means it
// again: on, an update is running (the host stops transmitting, ends its queue and keys nothing);
// off, it is over. The sidekick says "on" again while one runs, and the host ends a hold it has
// not heard of for PORTA_FW_HOLD_TIMEOUT_MS. A v17 host ACKs and holds nothing; a v17 sidekick
// never asks, and the host then holds from FW_BEGIN.
// v19 (2026-11-15): the RADIO_SET_SETTING action (set one of the radio's own settings, such as the
// QMX's Tune %). An older host NAKs it as unknown. Both ends are flashed together.
// v20 (2026-11-17): QUEUE_ENTRY carries the entry's mode, dial and TX offset. A v19 peer's shorter
// frame is refused. Both ends are flashed together.
// v21 (2026-11-19): the UNDECODED event, a slot of the station's channel the main board did not decode
// and why. The per-slot log lines (SLOT, BDRY, SKIP, BUSY, PAUSED) go to the main board's console
// instead of Port A, so they take no places in the sidekick's event ring. A v20 sidekick drops the
// new event unparsed. Both ends are flashed together.
// v22 (2026-11-20): CQ_CALL names the channel to call on, its mode and dial
// (docs/architecture/autoseq.md, The queue), SLOT_STATE carries the armed TX's mode, and ACTIVITY its
// channel's mode, every channel now sending it. A v21 peer's verb-only CQ_CALL and shorter SLOT_STATE
// and ACTIVITY are refused. Both ends are flashed together.
// v23 (2026-11-26): the QSO log by record (docs/architecture/logging.md, The store on the main board):
// LOG_PAGE asks a page of records newest first by date, time and ID, older than a cursor, and is
// answered by FILE_DATA rows and a TOTAL; every QSO row carries its record's ID and date; the LOG_SET
// action sets fields on a record. A v22 peer's shorter row is refused. Both ends are flashed together.
// v24 (2026-11-27): the QSOs list and its downloads read by record (LOG_PAGE), so FILE_LIST and FILE_READ,
// the day list and a day's page, go, and FILE_DATA's NAME row with them. A v23 peer asking for either is
// answered nothing it parses. Both ends are flashed together.
// v25 (2026-11-27): LOG_PAGE takes a call to read that call's records alone, and ends with a SUMMARY of
// what its filter matches (how many, the oldest and newest date, how many days, each band and mode with its
// count) in place of the bare TOTAL. A v24 peer's request and TOTAL are refused. Both ends are flashed
// together.
// v26 (2026-11-27): the import of the operator's QRZ logbook. The LOG_IMPORT action carries a record's
// fields, or a slice of them, under QRZ's ID; each QSO row says whether its record was imported (a flags
// byte after its date); LOG_PAGE can ask for this station's own records alone. A v25 peer's shorter row is
// refused. Both ends are flashed together.
// v27 (2026-11-27): DECODE says what the log knows of its sender, in its flags byte's spare bits
// (PORTA_WORKED_*): a dupe, worked on this band, worked at all. A v26 peer reads the bits as unset, so it
// shows no marks. Both ends are flashed together.
// v28 (2026-11-27): HEARD_PAGE reads the main board's heard ring, every decode since it started
// (docs/architecture/decode.md, The heard ring):
// a page newest first, of one sender's or of every decode, older than a cursor, answered by FILE_DATA's
// HEARD rows, a HEARD_GROUP per band and mode, a HEARD_SUMMARY and the ACK. A v27 host NAKs it as unknown.
// Both ends are flashed together.
// v29 (2026-11-28): each HEARD row carries what the log knows of its sender now (PORTA_WORKED_*, as
// DECODE's), so Operate's slots filled from the ring are marked as its live ones are. A v28 peer's shorter
// row is refused. Both ends are flashed together.
// v30 (2026-11-28): the heard ring holds the station's own transmissions too, each a HEARD row with
// PORTA_HEARD_TX and how it ended, so every page shows the same transcript of what was sent. A v29 page reads
// one as a decode. Both ends are flashed together.
// v31 (2026-12-07): STATION_FILE reads the station's settings file whole, station.json with its secrets
// masked, as FILE_DATA TEXT rows, for the app's download and the help email. A v30 main board answers
// it with no reply. Both ends are flashed together.
// v32 (2026-12-08): the BOOT event, a number the main board picks as it starts and sends beside each
// HELLO, so the sidekick can tell a restarted main board from one still running: HELLO is frozen and
// says the same before and after. A v31 sidekick ignores it, and a v31 main board sends none, so the
// sidekick never sees a restart. Both ends are flashed together.
// v33 (2026-12-16): ACTIVITY names its channel by its place in the station's channels, beside its mode, so two
// channels of one mode on two bands are told apart. A v32 peer's shorter frame is refused. Both ends are
// flashed together.
// v34 (2026-12-17): TX_HUD names the channel on the air, its mode and its dial, Tune's as a transmission's, so every
// page shows the same channel rather than working it out from the queue. A v33 peer misreads the longer frame. Both
// ends are flashed together.
// v35 (2026-12-22): Listen (docs/architecture/listen.md): the LISTEN action, which puts the radio's receiver on a
// stretch of band and one sideband of a carrier in it, and the LISTEN message, the waterfall rows and audio that
// come back. A v34 main board NAKs the action as unknown, and a v34 sidekick drops the message. Both ends are
// flashed together.
// v36 (2026-12-23): LISTEN's last byte, which named a sideband, names a side: the upper, the lower, or AM, whose
// audio is wider and at 12 kHz. A v35 main board refuses AM as malformed. Both ends are flashed together.
#define PORTA_PROTO_VERSION 36u

#define PORTA_PROTO_MAX_PAYLOAD 255u
#define PORTA_PROTO_MAX_FRAME (1u + 1u + 1u + PORTA_PROTO_MAX_PAYLOAD + 1u)  // 259

// Resting baud for both ends of Port A. The UART opens here; the link-test
// diagnostic may leave it and come back (porta_link_baud_now). 2500000 is the
// highest rate both main boards held for 14 MB (2026-10-01). 4000000 did not.
// Both ends flash together: a mixed pair never links.
#define PORTA_BAUD 2500000u

// v1 message types, derived by walking the host's existing UI surface rather
// than sketched: ~16 of its affordances are config values, ~13 are actions, and
// the rest are live views or paged bulk data. Three of these are *namespaces*
// addressed by an inner byte -- CONFIG by key, ACTION by verb, EVENT by subtype
// -- so new settings, verbs and telemetry are added inside a namespace and this
// list stops growing. That is why it is short and why it should stay short.
typedef enum {
    PORTA_MSG_HELLO        = 0x01,  // either end: protocol version + build version
    PORTA_MSG_POLL         = 0x02,  // sidekick -> host: anything pending?
    PORTA_MSG_NOTHING      = 0x03,  // host -> sidekick: nothing pending
    PORTA_MSG_DESCRIBE     = 0x04,  // sidekick -> host: describe yourself
    PORTA_MSG_MANIFEST     = 0x05,  // host -> sidekick: config metadata, actions, events
    PORTA_MSG_CONFIG_GET   = 0x06,
    PORTA_MSG_CONFIG_SET   = 0x07,
    PORTA_MSG_CONFIG_VALUE = 0x08,
    PORTA_MSG_ACTION       = 0x09,  // namespace: verb in the payload
    PORTA_MSG_EVENT        = 0x0A,  // namespace: subtype in the payload
    // 0x0B and 0x0C were FILE_LIST and FILE_READ, the day list and a day's page, until v24. Do not reuse
    // without a flag day.
    PORTA_MSG_FILE_DATA    = 0x0D,  // one row of a LOG_PAGE reply
    PORTA_MSG_ACK          = 0x0E,
    PORTA_MSG_NAK          = 0x0F,  // payload carries the reason
    // Firmware push toward the host (sidekick -> host), each answered by a
    // frame of the same type (the Firmware update section below). Separate
    // from the FILE_* messages on purpose: the failure semantics are different,
    // and a transfer that dies partway must resume rather than restart.
    PORTA_MSG_FW_BEGIN     = 0x10,
    PORTA_MSG_FW_CHUNK     = 0x11,
    PORTA_MSG_FW_END       = 0x12,
    // Link stress test (docs/architecture/sidekick.md, Port A). Bulk, and both directions, so these
    // are their own types: ACTION is sidekick -> host only.
    PORTA_MSG_LINK_TEST    = 0x13,  // start / set-rate / stop / result
    PORTA_MSG_LINK_DATA    = 0x14,  // one max-length stress payload
    // A page of the QSO log by record (sidekick -> host): FILE_DATA rows, one row each (so a short buffer can
    // never leave a row half-written), then one SUMMARY, then ACK/NAK with this type as verb, the "burst then
    // ACK" shape CONFIG_GET-all uses. See the LOG_PAGE payloads section.
    PORTA_MSG_LOG_PAGE     = 0x15,
    // A page of the heard ring (sidekick -> host): FILE_DATA's HEARD rows, a HEARD_GROUP each, one
    // HEARD_SUMMARY, then ACK/NAK with this type as verb, as LOG_PAGE. See the HEARD_PAGE payloads section.
    PORTA_MSG_HEARD_PAGE   = 0x16,
    // The station's settings file (sidekick -> host): FILE_DATA's TEXT rows, the file's text in order, then
    // ACK/NAK with this type as verb. See the STATION_FILE payloads section.
    PORTA_MSG_STATION_FILE = 0x17,
    // Listen's stream (host -> sidekick), unasked once the LISTEN action started it: its status, a waterfall
    // row's bytes, audio. Not an EVENT: there are a hundred a second, and the sidekick's event ring holds the
    // station's last 128. See the Listen section.
    PORTA_MSG_LISTEN       = 0x18,
} porta_msg_type_t;

typedef struct {
    uint8_t type;
    uint8_t len;
    uint8_t payload[PORTA_PROTO_MAX_PAYLOAD];
} porta_frame_t;

// Bytes that put a decoder back to hunting for sync, whatever it was in the middle of: more of
// them than the longest frame, and none of them the sync byte. A sender whose frame went
// unanswered sends these before trying again, because a decoder that lost bytes may be partway
// through a frame that is not there, and would take the start of the retry as the rest of it.
#define PORTA_PROTO_RESYNC_LEN PORTA_PROTO_MAX_FRAME
#define PORTA_PROTO_RESYNC_BYTE 0x00u

// CRC-8, polynomial 0x07 (x^8 + x^2 + x + 1), init 0x00, no reflection.
// Bitwise rather than table-driven: 259 bytes at 1 Hz does not justify 256
// bytes of table on either part.
uint8_t porta_proto_crc8(const uint8_t *data, size_t len);

// Encodes one frame into `out`. Returns bytes written, or 0 if `out_cap` is
// too small -- never a partial frame, so a short buffer cannot put half a
// message on the wire.
size_t porta_proto_encode(uint8_t type, const uint8_t *payload, uint8_t len,
                          uint8_t *out, size_t out_cap);

// Byte-at-a-time decoder. Allocation-free, and identical for a UART stream and
// an I2C transaction replayed through it, which is what keeps the transport
// swappable (B47).
typedef struct {
    uint8_t  state;
    uint8_t  type;
    uint8_t  len;
    uint16_t got;      // payload bytes received so far
    uint8_t  payload[PORTA_PROTO_MAX_PAYLOAD];
    uint32_t frames_ok;
    uint32_t crc_errors;
} porta_decoder_t;

// Zeroes everything, counters included. Call this to start a new link.
void porta_decoder_init(porta_decoder_t *d);

// Back to hunting for sync, counters kept. A baud change leaves bytes in the
// UART that were clocked at the old rate; those must not finish a frame.
void porta_decoder_resync(porta_decoder_t *d);

// Feeds one byte. Returns true exactly when `out` has been filled with a
// complete, CRC-valid frame.
bool porta_decoder_push(porta_decoder_t *d, uint8_t byte, porta_frame_t *out);

// --- HELLO payload -------------------------------------------------------
// protocol_version (1 byte) + build_version (32 bytes, NUL-padded, NOT
// necessarily NUL-terminated -- a 32-character version fills the field).

#define PORTA_HELLO_VERSION_LEN 32u
#define PORTA_HELLO_PAYLOAD_LEN (1u + PORTA_HELLO_VERSION_LEN)

size_t porta_proto_encode_hello(uint8_t protocol_version, const char *build_version,
                                uint8_t *out, size_t out_cap);

// `build_version_out` must hold PORTA_HELLO_VERSION_LEN + 1 bytes; it is always
// NUL-terminated on success even when the wire field is not. False if the frame
// is not a well-formed HELLO.
bool porta_proto_parse_hello(const porta_frame_t *f, uint8_t *protocol_version_out,
                             char *build_version_out);

// --- EVENT payloads ------------------------------------------------------
// EVENT is a namespace, not a single message: the first payload byte is the
// subtype and the rest is subtype-specific. New telemetry is a new subtype, not
// a new frame type, so the type byte stops growing (docs/architecture/sidekick.md (Port A)).
//
// Every event carries a timestamp in the envelope rather than in each subtype's
// body, so a new subtype inherits one without thinking about it. It is the
// moment the event *happened*, stamped by the host at emit -- not the moment it
// arrived. Those differ: the outbound queue can hold events through a burst,
// and a viewer that stamped on arrival would compress a whole slot's decodes
// onto whatever second they finished draining.
//
// The sidekick has no clock of its own -- no RTC, no SNTP -- so the host is the
// only possible source. Zero means "the host does not know the time either",
// which is a real state on a cold unit with no GPS or DS3231, and must render
// as blank rather than as 1970.
//
// Text fields run to the end of the frame rather than being padded to a fixed
// width -- the frame already carries a length, so padding would only cost wire
// bytes to say something already known.

typedef enum {
    PORTA_EVT_LOG         = 0x01,  // one line of the host's on-screen log
    PORTA_EVT_DECODE      = 0x02,  // one decoded FT8/FT4 message
    PORTA_EVT_QUEUE_ENTRY = 0x03,  // one autoseq queue row: added, changed, or removed
    PORTA_EVT_SLOT_STATE  = 0x04,  // small scalars: slot parity, resolved TX offset
    PORTA_EVT_TX_HUD      = 0x05,  // TX HUD banner mirror: message, power/SWR, battery
    PORTA_EVT_USB_STATUS  = 0x06,  // host's own USB-C host port: a device attached or detached
    PORTA_EVT_SWEEP       = 0x07,  // SWR sweep progress: a point, a skipped band, done, aborted
    PORTA_EVT_RADIO_STATE = 0x08,  // the radio's own report of its state changed (IF; pushed by AI2;)
    PORTA_EVT_ACTIVITY    = 0x09,  // band activity, one level per block, about a second's worth
    PORTA_EVT_UNDECODED   = 0x0A,  // a slot of the station's channel that was not decoded, and why
    PORTA_EVT_BOOT        = 0x0B,  // which start of the main board this is: the sidekick's, not a page's
} porta_event_subtype_t;

#define PORTA_EVENT_TEXT_MAX 64  // matches RX_TEXT_MAX on the host

// `epoch_secs` is UTC seconds, or 0 when the host's clock is not set.
size_t porta_proto_encode_log(uint32_t epoch_secs, const char *text,
                              uint8_t *out, size_t out_cap);

// `text_out` must hold PORTA_EVENT_TEXT_MAX + 1 bytes. Always NUL-terminated
// on success. `epoch_secs_out` may be NULL. False if the frame is not a
// well-formed log event.
bool porta_proto_parse_log(const porta_frame_t *f, uint32_t *epoch_secs_out,
                           char *text_out);

typedef struct {
    uint32_t epoch_secs;   // UTC seconds, 0 when the host's clock is not set
    uint32_t decode_id;    // monotonic, assigned by the host at emit -- names this
                            // decode for a later QUEUE_REPLY action instead of making
                            // the browser re-parse rendered text back into a message
    char     text[PORTA_EVENT_TEXT_MAX + 1];
    int8_t   snr;          // FT8 reports span roughly -24..+50, so int8 is ample
    uint16_t offset_hz;    // 200..3000 in practice
    int16_t  dt_centis;    // time offset in hundredths of a second, signed
    bool     is_cq;
    bool     is_to_me;
    bool     is_recent_qso;
    uint32_t slot_idx;     // the UTC slot the audio was recorded in: it starts at
                           // slot_idx * slot_len_ds * 100 ms since the epoch; 0 when
                           // the host's clock is not set
    uint8_t  slot_len_ds;  // slot length in tenths of a second: 150 FT8, 75 FT4
    uint32_t dial_hz;      // the radio's dial frequency at the middle of this
                           // decode's signal; 0 when no tune is on record
    uint8_t  worked;       // PORTA_WORKED_*: what the log knows of the sender
} porta_decode_event_t;

// What the station's log knows of a decode's sender (qso_log_store_worked(), the same bits).
#define PORTA_WORKED_DUPE 0x01u  // worked today on this band (at the station's references, at an activation)
#define PORTA_WORKED_BAND 0x02u  // worked on this band, any day
#define PORTA_WORKED_EVER 0x04u  // worked on any band

size_t porta_proto_encode_decode(const porta_decode_event_t *d, uint8_t *out, size_t out_cap);
bool porta_proto_parse_decode(const porta_frame_t *f, porta_decode_event_t *out);

// --- QUEUE_ENTRY / SLOT_STATE payloads ------------------------------------
// Both are EVENT subtypes and share the subtype+epoch envelope, same as LOG
// and DECODE above.
//
// QUEUE_ENTRY reports one autoseq context. `state` is the wire form of
// AutoseqState (main/autoseq.h): 0=CALLING, 1=REPLYING, 2=REPORT,
// 3=ROGER_REPORT, 4=ROGERS, 5=SIGNOFF, 6=IDLE -- and IDLE *is* the removal
// signal, since that is already what the state means on the host (evicted by
// sort_and_clean). No separate "removed" flag is needed.
//
// `entry_id` is a stable identity assigned when the context is created, not
// a queue position: the queue re-sorts by priority (autoseq.cpp
// compare_ctx), so a browser snapshot's row index can point at a different
// context by the time a cancel arrives. QUEUE_CANCEL below addresses by this
// id for the same reason.
//
// AUTOSEQ_MAX_QUEUE is 30 (active + inactive), not a number that needs
// paging on its own -- the whole queue fits comfortably in individual
// per-change frames.
//
// `tries_sent` of `try_limit` are transmissions (docs/architecture/autoseq.md,
// Tries): a QSO's count is per step, the CQ's (dxcall "CQ") is the whole CQ.
//
// `mode` is the mode the entry transmits in, a number (PORTA_QUEUE_MODE_*, RxMode's values) and not a
// flag, so a later mode needs no new bit. `dial_hz` is the dial it transmits from: on one QMX its
// mode's dial on the band, worked out when the event is sent. `offset_hz` is the QSO's held audio
// offset (docs/architecture/autoseq.md, TX offset), held from when its first transmission is armed: 0
// until then.
// IDLE sends all three as 0.

#define PORTA_CALLSIGN_MAX 16u

#define PORTA_QUEUE_STATE_IDLE 6u  // AutoseqState::IDLE's wire value: the entry is gone

#define PORTA_QUEUE_ODD    0x01u  // the entry transmits on odd slots
#define PORTA_QUEUE_CUSTOM 0x02u  // its count is its own, not the station default

#define PORTA_QUEUE_MODE_FT8 0u
#define PORTA_QUEUE_MODE_FT4 1u

typedef struct {
    uint32_t epoch_secs;
    uint16_t entry_id;
    uint8_t  state;         // AutoseqState wire value
    uint8_t  tries_sent;
    uint8_t  try_limit;
    uint8_t  flags;         // PORTA_QUEUE_*
    uint8_t  mode;          // PORTA_QUEUE_MODE_*
    uint32_t dial_hz;       // the dial it transmits from
    uint16_t offset_hz;     // the QSO's held offset, 0 until its first transmission is armed
    char     dxcall[PORTA_CALLSIGN_MAX + 1];
} porta_queue_entry_event_t;

size_t porta_proto_encode_queue_entry(const porta_queue_entry_event_t *q,
                                      uint8_t *out, size_t out_cap);
bool porta_proto_parse_queue_entry(const porta_frame_t *f, porta_queue_entry_event_t *out);

// SLOT_STATE is global scalars, not any one queue entry's: `slot_parity` is
// the armed TX's slot parity (0=even, 1=odd), `resolved_offset_hz` is the
// offset that armed TX resolved to, 0 when nothing is armed, and `mode` is the
// mode it goes out in (PORTA_QUEUE_MODE_*), whose slots the slot bar counts;
// FT8 when nothing is armed.
typedef struct {
    uint32_t epoch_secs;
    uint8_t  slot_parity;
    uint16_t resolved_offset_hz;
    uint8_t  mode;
} porta_slot_state_event_t;

size_t porta_proto_encode_slot_state(const porta_slot_state_event_t *s,
                                     uint8_t *out, size_t out_cap);
bool porta_proto_parse_slot_state(const porta_frame_t *f, porta_slot_state_event_t *out);

// USB_STATUS: the host's own USB-C host port (radio normally, briefly the
// sidekick during its own USB-C flash workflow) attached or detached a
// device. Pushed the instant usb_c_presence_host.cpp's event fires -- not
// polled, not inferred from cat_ready/audio_rx going stale -- so the browser
// can react immediately and say specifically what happened, rather than a
// fragile string match on the on-screen toast's text (that text is for a
// human reading /log; this is the typed signal the UI decides on).
// `kind` is UsbCKind's own wire value (0=QmxQdx, 1=EspressifRom, 2=Other) --
// the same classification usb_c_presence.h already computes for the
// on-device toast, just carried onto the wire instead of staying local.
// vid/pid are always included, even for a recognized kind, so a future
// unrecognized device is never silently unidentifiable.
typedef struct {
    uint32_t epoch_secs;
    bool     present;  // true = attach, false = detach
    uint8_t  kind;      // UsbCKind wire value
    uint16_t vid;
    uint16_t pid;
} porta_usb_status_event_t;

size_t porta_proto_encode_usb_status(const porta_usb_status_event_t *u,
                                     uint8_t *out, size_t out_cap);
bool porta_proto_parse_usb_status(const porta_frame_t *f, porta_usb_status_event_t *out);

// RADIO_STATE: what the radio last said of itself, sent when it changes (a knob turn, a mode or
// split change, TX starting or ending). The fields are IF;'s: `tx` 1 = transmitting, `mode` is
// the MD digit, `split` 1 = on. `want_hz` is the dial the main board means the radio to be on at the
// same instant: the station's, or a retuned transmission's. The page compares the radio's report only
// with the wanted dial sent with it (docs/architecture/webapp.md, The radio bar).
typedef struct {
    uint32_t epoch_secs;
    uint32_t freq_hz;
    uint8_t  tx;
    uint8_t  mode;
    uint8_t  split;
    uint32_t want_hz;
} porta_radio_state_event_t;

size_t porta_proto_encode_radio_state(const porta_radio_state_event_t *r,
                                      uint8_t *out, size_t out_cap);
bool porta_proto_parse_radio_state(const porta_frame_t *f, porta_radio_state_event_t *out);

// ACTIVITY (docs/architecture/decode.md, Band activity): `n` blocks of `block_ms`, the first at
// block `first` of slot `slot_idx` (UTC slot index, as DECODE's). Per block, `level` is about how
// many signals it held (ft8_block_activity()), and `mask` which of PORTA_ACTIVITY_CELLS equal
// cells spanning lo_hz..hi_hz held one, cell 0 in bit 0 of byte 0. Not sent while we transmit.
#define PORTA_ACTIVITY_LEVELS_MAX 12u  // ft8_block_activity.h's FT8_ACTIVITY_BATCH_MAX; main.cpp asserts it
#define PORTA_ACTIVITY_CELLS 96u       // FT8_ACTIVITY_CELLS, asserted with it
#define PORTA_ACTIVITY_MASK_BYTES (PORTA_ACTIVITY_CELLS / 8u)

// `channel` names the channel, by its place in the channels the main board listens to (decode.md, Channels).
// `mode` is that channel's (PORTA_QUEUE_MODE_*), whose slots slot_idx counts: FT4's are 7.5 s periods.
typedef struct {
    uint32_t epoch_secs;
    uint8_t  channel;
    uint8_t  mode;
    uint32_t slot_idx;
    uint8_t  block_ms;
    uint8_t  first;
    uint8_t  n;
    uint16_t lo_hz;
    uint16_t hi_hz;
    uint8_t  level[PORTA_ACTIVITY_LEVELS_MAX];
    uint8_t  mask[PORTA_ACTIVITY_LEVELS_MAX][PORTA_ACTIVITY_MASK_BYTES];
} porta_activity_event_t;

size_t porta_proto_encode_activity(const porta_activity_event_t *a, uint8_t *out, size_t out_cap);
// False if malformed, empty, or more than PORTA_ACTIVITY_LEVELS_MAX levels.
bool porta_proto_parse_activity(const porta_frame_t *f, porta_activity_event_t *out);

// UNDECODED (docs/architecture/decode.md, Deaf by overlap): slot `slot_idx` of the station's channel,
// `slot_len_ds` long (150 FT8, 75 FT4), was not decoded, for `why`. Sent at the slot's trigger, in place
// of a decode; the page's clock cue reads it (docs/architecture/webapp.md, The clock cue), since a slot
// that heard signals and was not decoded is no sign of a clock off.
typedef enum {
    PORTA_UNDECODED_TX     = 1,  // our transmission overlapped it (SKIP)
    PORTA_UNDECODED_BUSY   = 2,  // the decode before it still held the other waterfall (BUSY)
    PORTA_UNDECODED_PAUSED = 3,  // decoding is off (PAUSED)
} porta_undecoded_why_t;

typedef struct {
    uint32_t epoch_secs;
    uint32_t slot_idx;
    uint8_t  slot_len_ds;
    uint8_t  why;  // porta_undecoded_why_t
} porta_undecoded_event_t;

size_t porta_proto_encode_undecoded(const porta_undecoded_event_t *u, uint8_t *out, size_t out_cap);
bool porta_proto_parse_undecoded(const porta_frame_t *f, porta_undecoded_event_t *out);

// BOOT (docs/architecture/sidekick.md, Port A): `boot_id` is a number the main board picks at random
// as it starts, never 0, and sends beside each HELLO for as long as it runs. A different one is a main
// board that restarted, and what the sidekick holds of the one before it is no longer the station. It
// carries no time, since a main board that has just started may have none, and it is not served to a page.
size_t porta_proto_encode_boot(uint32_t boot_id, uint8_t *out, size_t out_cap);
bool porta_proto_parse_boot(const porta_frame_t *f, uint32_t *boot_id_out);

// SWEEP (docs/architecture/radio.md, The SWR sweep). One event per measured point, plus one each for a band the radio does not
// have, the end of a sweep, and an abort. `kind` and `reason` are wire values, below.
typedef enum {
    PORTA_SWEEP_POINT = 0,         // freq_hz, swr_c
    PORTA_SWEEP_BAND_SKIPPED = 1,  // range_index: the radio refused both edges
    PORTA_SWEEP_DONE = 2,
    PORTA_SWEEP_ABORTED = 3,       // reason
} porta_sweep_kind_t;

typedef enum {
    PORTA_SWEEP_REASON_CANCELLED = 0,
    PORTA_SWEEP_REASON_CAT_LOST = 1,
    PORTA_SWEEP_REASON_STALLED = 2,
} porta_sweep_reason_t;

typedef struct {
    uint32_t epoch_secs;
    uint8_t  kind;         // porta_sweep_kind_t
    uint8_t  range_index;  // which requested range, in request order
    uint32_t freq_hz;      // POINT
    int16_t  swr_c;        // POINT: SWR x 100, -1 otherwise
    uint8_t  reason;       // ABORTED: porta_sweep_reason_t
} porta_sweep_event_t;

size_t porta_proto_encode_sweep_event(const porta_sweep_event_t *e, uint8_t *out, size_t out_cap);
bool porta_proto_parse_sweep_event(const porta_frame_t *f, porta_sweep_event_t *out);

// The SWEEP_START action: up to PORTA_SWEEP_MAX_RANGES (lo, hi, step) ranges in kHz. The host
// validates them (swr_sweep.h); this only frames them.
#define PORTA_SWEEP_MAX_RANGES 12u

typedef struct {
    uint16_t lo_khz;
    uint16_t hi_khz;
    uint16_t step_khz;
} porta_sweep_range_t;

size_t porta_proto_encode_sweep_start(const porta_sweep_range_t *ranges, size_t count,
                                      uint8_t *out, size_t out_cap);
// `ranges_out` holds PORTA_SWEEP_MAX_RANGES. False if malformed or empty.
bool porta_proto_parse_sweep_start(const porta_frame_t *f, porta_sweep_range_t *ranges_out,
                                   size_t *count_out);

// TX_HUD mirrors components/ui/include/tx_hud_banner.h's TxHudBannerInput --
// same raw fields the on-device banner already computes each ~500 ms while
// visible, not a re-derivation. power_w/swr travel as fixed-point (x10/x100)
// since the wire has no float; -1 means "not read yet" on every numeric
// field, the same sentinel TxHudBannerInput itself uses. `active` is the
// TX_HUD_LEN-carried banner-visible flag (tx_hud_visible(): TX running, or
// the post-abort linger window) -- the browser hides its panel the instant
// an event arrives with this false, rather than guessing from a timeout.
// offset_hz is not part of TxHudBannerInput (the on-screen banner has no
// reason to show it -- the operator can see the cursor on STATUS) but is the
// one genuinely new field here: g_pending_tx.offset_hz, the same value
// log_rxtx_line() already treats as "what's actually going on air" -- unlike
// SLOT_STATE's resolved_offset_hz, which is the armed TX's, before it goes
// on the air. 0 = unknown,
// same convention as SLOT_STATE's own offset field. `mode` and `dial_hz` are the channel of what is on the air (a
// transmission's queue entry's, or Tune's), as QUEUE_ENTRY names a channel; dial_hz 0 = none known (the panel's
// falling edge, an abort shown after its entry has gone).
#define PORTA_TX_HUD_TEXT_MAX PORTA_EVENT_TEXT_MAX
#define PORTA_TX_HUD_REASON_MAX 24u

typedef struct {
    uint32_t epoch_secs;
    bool     active;
    bool     aborted;
    bool     writes_blocked;
    bool     not_keyed;     // active with nothing on the air: the slot was skipped and not counted; `reason` says why
    int16_t  power_dw;      // deciwatts (power_w * 10), -1 = unknown
    int16_t  swr_c;         // SWR * 100, -1 = unknown
    int8_t   battery_pct;   // -1 = unknown
    uint16_t offset_hz;     // what's actually being transmitted at, 0 = unknown
    uint8_t  mode;          // the channel's mode, PORTA_QUEUE_MODE_*
    uint32_t dial_hz;       // the channel's dial in Hz, 0 = unknown
    char     reason[PORTA_TX_HUD_REASON_MAX + 1];  // why `aborted`, e.g. "low battery";
                                                    // empty when not aborted -- sourced from
                                                    // the actual abort site, not guessed
                                                    // client-side, so a future second abort
                                                    // reason shows up as itself
    char     text[PORTA_TX_HUD_TEXT_MAX + 1];
} porta_tx_hud_event_t;

size_t porta_proto_encode_tx_hud(const porta_tx_hud_event_t *h, uint8_t *out, size_t out_cap);
bool porta_proto_parse_tx_hud(const porta_frame_t *f, porta_tx_hud_event_t *out);

// --- ACTION payloads -----------------------------------------------------
// ACTION is the other namespace: payload[0] is the verb, the rest is
// verb-specific. Actions travel sidekick -> host and are answered with ACK or
// NAK carrying the same verb, so a reply can be matched to its request without
// a sequence number -- adequate while one action is outstanding at a time,
// which is all the polled design permits.

typedef enum {
    PORTA_ACT_SET_CLOCK = 0x01,  // epoch seconds + milliseconds
    // 0x02 was TX_FREE (one-shot free-text); removed I33 — do not reuse without
    // a flag day (old sidekicks still encode it).
    PORTA_ACT_TX_CANCEL = 0x03,  // abort in-flight / clear armed TX
    PORTA_ACT_CONNECT   = 0x04,  // start UAC + CAT sync (STATUS key 2)
    PORTA_ACT_TUNE      = 0x05,  // payload: u8 on [+ u32 dial_hz] (STATUS key 4)
    // 0x06 was BEACON (Off/Even/Odd); removed in v8 for CQ_CALL. Do not reuse
    // without a flag day.
    PORTA_ACT_QUEUE_CANCEL = 0x07,  // payload: u16 entry_id (not a list index)
    PORTA_ACT_QUEUE_REPLY  = 0x08,  // payload: u32 decode_id
    PORTA_ACT_FILE_DELETE  = 0x09,  // payload: filename (empty = clear all daily logs)
    PORTA_ACT_SWEEP_START  = 0x0A,  // payload: u8 count, then count x (lo, hi, step) kHz, each u16 LE
    PORTA_ACT_FACTORY_RESET = 0x0B, // payload: u8 flags (PORTA_FACTORY_RESET_LOGS)
    PORTA_ACT_CQ_CALL      = 0x0C,  // verb only: queue a CQ; the host picks its parity
    PORTA_ACT_QUEUE_TRIES  = 0x0D,  // payload: u16 entry_id, u8 tries (0 = station default)
    PORTA_ACT_QUEUE_PARITY = 0x0E,  // payload: u16 entry_id, u8 parity (the CQ only)
    PORTA_ACT_RADIO_READ   = 0x0F,  // verb only: ask the radio for its state (IF;); the answer is in the config snapshot
    PORTA_ACT_RADIO_SET_PTT = 0x10, // payload: u8 keying (1 TX PTT grounded, 2 TX PTT +5V); progress in the config snapshot
    PORTA_ACT_UPDATE_MODE  = 0x11,  // payload: u8 on: an update is running, or is over (the v18 note). Always ACKed. Frozen (the v15 note)
    PORTA_ACT_RADIO_SET_SETTING = 0x12, // payload: "<key>=<value>" text, such as radio_tune_pct=40; progress in the config snapshot
    PORTA_ACT_LOG_SET      = 0x13,  // payload: u32 record ID, then ADIF fields to set on it
    PORTA_ACT_LOG_IMPORT   = 0x14,  // payload: ADIF fields of a record from the operator's QRZ logbook, by its QRZ ID
    PORTA_ACT_LISTEN       = 0x15,  // payload: u8 on, then porta_listen_t's fields (the Listen section)
} porta_action_verb_t;

// FACTORY_RESET flags. Station settings are always reset; the QSO logs only when asked,
// because they cannot be recreated.
#define PORTA_FACTORY_RESET_LOGS 0x01u

// The browser is the clock source in a headless build: it is the only device
// present that reliably knows the time, and unlike NTP it knows it without
// internet -- which is the case that matters, since a cold radio on a summit
// will not decode until UTC is right.
size_t porta_proto_encode_set_clock(uint32_t epoch_secs, uint16_t millis,
                                    uint8_t *out, size_t out_cap);

// The earliest time a SET_CLOCK may carry: the host refuses one before it, since this is the one
// path that sets the clock with no human looking (docs/architecture/time.md, Browser sync).
#define PORTA_CLOCK_FLOOR_SECS 1700000000u

// A slot index for an event, or 0 when it names no real time: the host's clock is unset now
// (`epoch_secs` 0), or the slot was counted before it was set, so its start, slot_idx *
// slot_len_ds * 100 ms, falls before PORTA_CLOCK_FLOOR_SECS. A set while a slot's decodes are
// still going out would otherwise send that slot's uptime index, which reads as 1970.
uint32_t porta_proto_dated_slot_idx(uint32_t epoch_secs, int64_t slot_idx, uint8_t slot_len_ds);
bool porta_proto_parse_set_clock(const porta_frame_t *f, uint32_t *epoch_secs_out,
                                 uint16_t *millis_out);

// Cancel: verb only.
size_t porta_proto_encode_tx_cancel(uint8_t *out, size_t out_cap);
bool porta_proto_parse_tx_cancel(const porta_frame_t *f);

// ---- Listen (docs/architecture/listen.md) ------------------------------------------------------------------------
//
// The LISTEN action says the whole of what is wanted, every time: a retune, another view and a keep-alive are the
// same message. The main board stops listening when none has come for PORTA_LISTEN_HOLD_MS, so a page that went
// away, or a sidekick that restarted, cannot leave the station off FT8. Twenty seconds, since a sidekick on weak
// WiFi is out of reach for eight at a time (listen.md, Measured), and at ten that ended a Listen in progress.

#define PORTA_LISTEN_HOLD_MS 20000u

// The stream's rate, as the HL2 numbers its own (hl2_proto.h, Hl2RxRate).
typedef enum {
    PORTA_LISTEN_RATE_48K = 0,
    PORTA_LISTEN_RATE_96K = 1,
    PORTA_LISTEN_RATE_192K = 2,
    PORTA_LISTEN_RATE_384K = 3,
} porta_listen_rate_t;
uint32_t porta_listen_rate_hz(uint8_t rate);  // 0 for a number that is not a rate

// What of the carrier is heard, and so the audio's rate: a sideband's is 6 kHz and AM's 12 kHz (listen_dsp.h,
// whose listen_side_t these numbers are).
typedef enum {
    PORTA_LISTEN_SIDE_UPPER = 0,
    PORTA_LISTEN_SIDE_LOWER = 1,
    PORTA_LISTEN_SIDE_AM = 2,
} porta_listen_side_t;

typedef struct {
    uint8_t rate;         // porta_listen_rate_t
    uint32_t center_hz;   // where the receiver sits: the middle of what is heard
    uint32_t view_lo_hz;  // the waterfall's edges, anywhere: what the stream does not hold comes back empty
    uint32_t view_hi_hz;
    uint32_t carrier_hz;  // the carrier of the audio; 0 for a waterfall and no audio
    uint8_t side;         // porta_listen_side_t: what of the carrier is heard
} porta_listen_t;

// on false is stop, verb and a 0 alone. On: verb, 1, rate, then center, view_lo, view_hi and carrier as u32
// little-endian, then side.
size_t porta_proto_encode_listen(bool on, const porta_listen_t *want, uint8_t *out, size_t out_cap);
bool porta_proto_parse_listen(const porta_frame_t *f, bool *on_out, porta_listen_t *want_out);

// The LISTEN message's first byte.
typedef enum {
    PORTA_LISTEN_STATUS = 1,  // what the rows and the audio that follow are of: sent at each change and each second
    PORTA_LISTEN_ROW = 2,     // part of one waterfall row
    PORTA_LISTEN_AUDIO = 3,   // mu-law audio, at the rate of the side the STATUS before it names
} porta_listen_kind_t;

#define PORTA_LISTEN_FLAG_OVERLOAD 0x01u  // the ADC clipped in the last second
#define PORTA_LISTEN_FLAG_AUDIO    0x02u  // audio is being made (a carrier is set and the stream holds its sideband)
#define PORTA_LISTEN_FLAG_LOCKED   0x04u  // AM: the detector is locked to the station's carrier, and both sidebands are heard,
#define PORTA_LISTEN_FLAG_UPPER    0x08u  // unless this says the upper one alone is, the lower holding the next station's,
#define PORTA_LISTEN_FLAG_LOWER    0x10u  // or this the lower alone

typedef struct {
    uint8_t gen;          // changes with the view: a ROW belongs to the STATUS of its gen
    porta_listen_t now;   // as applied: the rate, the centre, the view and the carrier
    uint16_t bins;        // a row's length
    int16_t floor_db;     // a row byte's 0, in dBFS; each step above it is half a decibel
    int8_t level_db;      // the audio's level before its gain, dBFS, -128 for none
    int8_t lna_db;        // the receiver's gain
    uint8_t flags;        // PORTA_LISTEN_FLAG_*
    uint16_t lost;        // packets of the stream lost since it started, stopping at 65535
} porta_listen_status_t;
#define PORTA_LISTEN_STATUS_LEN 29u

size_t porta_proto_encode_listen_status(const porta_listen_status_t *st, uint8_t *out, size_t out_cap);
bool porta_proto_parse_listen_status(const porta_frame_t *f, porta_listen_status_t *out);

// ROW: kind, gen, the row's number u16, the offset of these bytes in it u16, then the bytes.
#define PORTA_LISTEN_ROW_HEADER 6u
#define PORTA_LISTEN_ROW_BYTES_MAX (PORTA_PROTO_MAX_PAYLOAD - PORTA_LISTEN_ROW_HEADER)
size_t porta_proto_encode_listen_row(uint8_t gen, uint16_t row, uint16_t offset, const uint8_t *bytes, size_t n,
                                     uint8_t *out, size_t out_cap);

// AUDIO: kind, the count of samples sent before these u32 (so a lost frame is a gap of known length), then
// the samples. One message is of one side: what is held of the last is sent before a STATUS names another.
#define PORTA_LISTEN_AUDIO_HEADER 5u
#define PORTA_LISTEN_AUDIO_BYTES_MAX (PORTA_PROTO_MAX_PAYLOAD - PORTA_LISTEN_AUDIO_HEADER)
size_t porta_proto_encode_listen_audio(uint32_t first_sample, const uint8_t *ulaw, size_t n, uint8_t *out,
                                       size_t out_cap);

// Connect: verb only — same as STATUS → 2 (start RX audio + CAT sync).
size_t porta_proto_encode_connect(uint8_t *out, size_t out_cap);
bool porta_proto_parse_connect(const porta_frame_t *f);

// Tune: verb + u8 on (1 = TX tone, 0 = RX) + an optional u32 dial in Hz, little-endian: the channel Tune is on,
// one the station listens to. Absent, or 0, is the first channel of the list. Encoded without it when 0.
size_t porta_proto_encode_tune(bool on, uint32_t dial_hz, uint8_t *out, size_t out_cap);
bool porta_proto_parse_tune(const porta_frame_t *f, bool *on_out, uint32_t *dial_hz_out);

// Call CQ on a channel: verb + u8 mode (PORTA_QUEUE_MODE_*) + u32 dial in Hz, the channel's as
// QUEUE_ENTRY names it. The host refuses a channel it does not listen to, and picks the parity (an
// active QSO's on that channel, or the slot it can still key) and the tries (the station default),
// because it holds the slot clock and the setting. A mode other than FT8 or FT4 does not parse.
size_t porta_proto_encode_cq_call(uint8_t mode, uint32_t dial_hz, uint8_t *out, size_t out_cap);
bool porta_proto_parse_cq_call(const porta_frame_t *f, uint8_t *mode_out, uint32_t *dial_hz_out);
// The body of the sidekick's POST /api/cq, "<mode> <dial_hz>": FT8 or FT4, a space, then the channel's
// dial in Hz, 1 to 4294967295. False for anything else, leaving the outputs alone.
bool porta_proto_parse_cq_body(const char *body, uint8_t *mode_out, uint32_t *dial_hz_out);
size_t porta_proto_encode_radio_read(uint8_t *out, size_t out_cap);
bool porta_proto_parse_radio_read(const porta_frame_t *f);
// Set the radio's PTT outputs: verb + u8 keying, 1 TX PTT grounded or 2 TX PTT +5V; anything else
// does not parse.
size_t porta_proto_encode_radio_set_ptt(uint8_t keying, uint8_t *out, size_t out_cap);
bool porta_proto_parse_radio_set_ptt(const porta_frame_t *f, uint8_t *keying_out);
// Set one of the radio's settings: verb + "<key>=<value>", 3 to PORTA_RADIO_SETTING_MAX bytes of
// printable text with one '='. Which keys and values the host takes is its own (radio_setting_t);
// the parse checks only the shape. `out` gets the text, terminated.
#define PORTA_RADIO_SETTING_MAX 48u
size_t porta_proto_encode_radio_set_setting(const char *key_value, uint8_t *out, size_t out_cap);
bool porta_proto_parse_radio_set_setting(const porta_frame_t *f, char *out, size_t out_cap);

// Queue tries: verb + u16 entry_id + u8 tries. 0 returns the entry to the
// station default; the host refuses a count out of range for that entry.
size_t porta_proto_encode_queue_tries(uint16_t entry_id, uint8_t tries,
                                      uint8_t *out, size_t out_cap);
bool porta_proto_parse_queue_tries(const porta_frame_t *f, uint16_t *entry_id_out,
                                   uint8_t *tries_out);

// Queue parity: verb + u16 entry_id + u8 parity (0 even, 1 odd). Only the CQ
// moves; a QSO's parity is set by the station it works.
size_t porta_proto_encode_queue_parity(uint16_t entry_id, uint8_t parity,
                                       uint8_t *out, size_t out_cap);
bool porta_proto_parse_queue_parity(const porta_frame_t *f, uint16_t *entry_id_out,
                                    uint8_t *parity_out);

// Queue cancel: verb + u16 entry_id. See porta_queue_entry_event_t above for
// why this is an id and not a queue position.
size_t porta_proto_encode_queue_cancel(uint16_t entry_id, uint8_t *out, size_t out_cap);
bool porta_proto_parse_queue_cancel(const porta_frame_t *f, uint16_t *entry_id_out);

// Queue reply: verb + u32 decode_id, naming a decode the browser was shown
// rather than re-sending its text.
size_t porta_proto_encode_queue_reply(uint32_t decode_id, uint8_t *out, size_t out_cap);
bool porta_proto_parse_queue_reply(const porta_frame_t *f, uint32_t *decode_id_out);

// Update mode: verb + u8 on. A v15 sidekick used it to stop the station for an update and a v16
// one to ask whether a radio was attached; both wait for an ACK before the sidekick's own update,
// so the host still ACKs it, on or off, and does nothing. A v17 sidekick does not send it.
size_t porta_proto_encode_update_mode(bool on, uint8_t *out, size_t out_cap);
bool porta_proto_parse_update_mode(const porta_frame_t *f, bool *on_out);

// Factory reset: verb + u8 flags (PORTA_FACTORY_RESET_*). The host resets its Station settings
// to their defaults without restarting (a P4 reset can leave the QMX unenumerated, row qdcm), and
// deletes the daily QSO logs too when the LOGS flag is set. ACK once done, NAK with a reason when
// it refused (transmitting) or failed.
size_t porta_proto_encode_factory_reset(uint8_t flags, uint8_t *out, size_t out_cap);
bool porta_proto_parse_factory_reset(const porta_frame_t *f, uint8_t *flags_out);

// File delete: verb + basename (0..PORTA_FILENAME_MAX), a day named as its daily file was
// (`20261125.adi`). Empty = every QSO (phone "Clear all ADI files"). Active-day
// LOCK is host policy. `filename_out` needs PORTA_FILENAME_MAX + 1 bytes.
size_t porta_proto_encode_file_delete(const char *filename, uint8_t *out, size_t out_cap);
bool porta_proto_parse_file_delete(const porta_frame_t *f, char *filename_out);

size_t porta_proto_encode_ack(uint8_t verb, uint8_t *out, size_t out_cap);

// `reason` is short free text for a human; it reaches the operator's log, so it
// should say what was wrong rather than name a code.
size_t porta_proto_encode_nak(uint8_t verb, const char *reason,
                              uint8_t *out, size_t out_cap);

bool porta_proto_parse_ack(const porta_frame_t *f, uint8_t *verb_out);

// `reason_out` must hold PORTA_EVENT_TEXT_MAX + 1 bytes.
bool porta_proto_parse_nak(const porta_frame_t *f, uint8_t *verb_out, char *reason_out);

// --- Firmware update -----------------------------------------------------
// The sidekick sends a main board its new image in three messages, each answered by a frame of the
// same type carrying a status and an offset. Stop-and-wait: one request, one reply. Frozen
// (PORTA_PROTO_VERSION's v15 note).
//
//   FW_BEGIN  size u32, sha256[32], version[32] NUL-padded as in HELLO.
//             Reply offset: where to send from. 0 for a new transfer; for a BEGIN that repeats the
//             one in progress (same size, hash and version), the bytes already written, so a
//             transfer that was interrupted goes on from there.
//   FW_CHUNK  offset u32, then 1..PORTA_FW_CHUNK_MAX bytes. Chunks arrive in order with no gaps.
//             Reply offset: the next byte wanted, on OK and on PORTA_FW_OFFSET alike, so a sender
//             whose reply was lost learns where to go on from by sending again.
//   FW_END    u8 abort. 0: all sent; the host checks the image and, on OK, stops transmitting
//             and restarts into it a moment after replying. 1: forget the transfer. With no transfer to forget the answer
//             is OK, or PORTA_FW_TRIAL while the image the host is running was installed this way
//             and has not been kept yet: how the sidekick learns an update held.
//
// All integers little-endian.

#define PORTA_FW_VERSION_LEN PORTA_HELLO_VERSION_LEN
#define PORTA_FW_SHA256_LEN 32u
#define PORTA_FW_CHUNK_MAX 240u
#define PORTA_FW_BEGIN_PAYLOAD_LEN (4u + PORTA_FW_SHA256_LEN + PORTA_FW_VERSION_LEN)
#define PORTA_FW_REPLY_PAYLOAD_LEN 5u

// A reply's status. Values are frozen with the messages; new ones are added at the end.
typedef enum {
    PORTA_FW_OK              = 0,
    PORTA_FW_RADIO_ATTACHED  = 1,   // sent by a v16 host only: a radio is attached. Not sent since v17; the number stays taken
    PORTA_FW_NO_SLOT         = 2,   // this board has no second app slot: it needs one flash over USB
    PORTA_FW_TOO_BIG         = 3,   // larger than the slot
    PORTA_FW_NO_TRANSFER     = 4,   // CHUNK or END with no BEGIN before it (the host restarted)
    PORTA_FW_OFFSET          = 5,   // not the offset wanted; the reply carries the one that is
    PORTA_FW_FLASH           = 6,   // a flash erase or write failed
    PORTA_FW_SHORT           = 7,   // END before every byte arrived
    PORTA_FW_HASH            = 8,   // what was written does not hash to BEGIN's SHA-256
    PORTA_FW_IMAGE           = 9,   // not an app image for this board
    PORTA_FW_VERSION         = 10,  // the image's own version is not BEGIN's
    PORTA_FW_TRIAL           = 11,  // answer to an abort with nothing to abort: the running image is still on trial
} porta_fw_status_t;

typedef struct {
    uint32_t size;
    uint8_t  sha256[PORTA_FW_SHA256_LEN];
    char     version[PORTA_FW_VERSION_LEN + 1];  // always NUL-terminated here
} porta_fw_begin_t;

typedef struct {
    uint8_t  status;  // porta_fw_status_t
    uint32_t offset;
} porta_fw_reply_t;

size_t porta_proto_encode_fw_begin(const porta_fw_begin_t *begin, uint8_t *out, size_t out_cap);
bool porta_proto_parse_fw_begin(const porta_frame_t *f, porta_fw_begin_t *out);

// 0 for no data or more than PORTA_FW_CHUNK_MAX.
size_t porta_proto_encode_fw_chunk(uint32_t offset, const uint8_t *data, size_t len,
                                   uint8_t *out, size_t out_cap);
// `data_out` points into `f`.
bool porta_proto_parse_fw_chunk(const porta_frame_t *f, uint32_t *offset_out,
                                const uint8_t **data_out, size_t *len_out);

size_t porta_proto_encode_fw_end(bool abort, uint8_t *out, size_t out_cap);
bool porta_proto_parse_fw_end(const porta_frame_t *f, bool *abort_out);

// The host's answer to any of the three; `type` is the request's own.
size_t porta_proto_encode_fw_reply(uint8_t type, uint8_t status, uint32_t offset,
                                   uint8_t *out, size_t out_cap);
bool porta_proto_parse_fw_reply(const porta_frame_t *f, uint8_t *type_out, porta_fw_reply_t *out);

// --- CONFIG payloads -----------------------------------------------------
// CONFIG_* share one shape: key_len (1) + key[key_len] + value_bytes…
// CONFIG_GET with key_len == 0 means "all keys" (the station's settings, components/station).
// CONFIG_SET / CONFIG_VALUE require a non-empty key. Values are the same
// text station_serialize() writes. ACK/NAK for SET (and end-of-GET-all) reuse
// PORTA_MSG_ACK/NAK with verb = the CONFIG message type (0x06 / 0x07).

#define PORTA_CONFIG_KEY_MAX 32u
#define PORTA_CONFIG_VALUE_MAX 200u

size_t porta_proto_encode_config_get(const char *key, uint8_t *out, size_t out_cap);
size_t porta_proto_encode_config_set(const char *key, const char *value,
                                     uint8_t *out, size_t out_cap);
size_t porta_proto_encode_config_value(const char *key, const char *value,
                                       uint8_t *out, size_t out_cap);

// `key_out` / `value_out` must hold KEY_MAX+1 / VALUE_MAX+1. Empty key on
// GET means get-all. SET/VALUE parsers require a non-empty key.
bool porta_proto_parse_config_get(const porta_frame_t *f, char *key_out);
bool porta_proto_parse_config_set(const porta_frame_t *f, char *key_out, char *value_out);
bool porta_proto_parse_config_value(const porta_frame_t *f, char *key_out, char *value_out);

// --- LOG_PAGE / FILE_DATA payloads ------------------------------------------
// LOG_PAGE's rows are *parsed* QSO rows (QsoLogEntry), never raw ADIF bytes -- ADIF is verbose text and
// the parser already exists and is host-tested (qso_browse_pager_feed); re-parsing it in JavaScript would
// cost wire budget and correctness for nothing. mode/station_callsign exist for the browser's
// "Download ADI": it rebuilds each record's ADIF line from these rows, and both are fields a record cannot
// omit.

typedef enum {
    // 0x01 was a day-file name, FILE_LIST's row, until v24.
    PORTA_FILE_DATA_ENTRY = 0x02,  // one LOG_PAGE row: one parsed QSO
    PORTA_FILE_DATA_SUMMARY = 0x03,  // after LOG_PAGE's rows: what its filter matches, whatever the cursor
    PORTA_FILE_DATA_HEARD = 0x04,          // one HEARD_PAGE row: one decode
    PORTA_FILE_DATA_HEARD_GROUP = 0x05,    // after them: one band and mode of what the call matches
    PORTA_FILE_DATA_HEARD_SUMMARY = 0x06,  // last: the totals, and where the page stands
    PORTA_FILE_DATA_TEXT = 0x07,           // one STATION_FILE row: the next bytes of the file's text
} porta_file_data_kind_t;

#define PORTA_FILENAME_MAX 32u
#define PORTA_BAND_MAX 8u
#define PORTA_GRID_MAX 8u
#define PORTA_FREQ_MAX 12u
#define PORTA_COMMENT_MAX 48u
#define PORTA_MODE_MAX 7u  // "FT8"/"FT4" today; room for a longer protocol name
// Comma lists, no program prefix (architecture/logging.md) -- room for a
// handful of references (e.g. "US-1234,US-5678,US-9012" is 23 characters);
// SOTA is realistically always one summit, but sized the same for
// simplicity.
#define PORTA_POTA_REF_MAX 40u
#define PORTA_SOTA_REF_MAX 40u

// time_on is "HH:MM" (qso_browse.cpp's own width -- "??:??" when unknown).
// rst_sent/rst_rcvd use -99 for "no report", the same sentinel
// QsoContext::snr_tx/snr_rx already use, rather than a separate has-flag.
typedef struct {
    uint32_t id;    // the record's ID in the QSO store
    uint32_t date;  // its QSO_DATE as a number (20261125), 0 when it has none
    uint8_t flags;  // PORTA_ROW_IMPORTED
    char    time_on[6];
    char    band[PORTA_BAND_MAX + 1];
    char    call[PORTA_CALLSIGN_MAX + 1];
    int8_t  rst_sent;
    int8_t  rst_rcvd;
    char    grid[PORTA_GRID_MAX + 1];        // their grid (<gridsquare>), empty if absent
    char    freq[PORTA_FREQ_MAX + 1];        // raw ADIF MHz string, empty if absent
    char    my_grid[PORTA_GRID_MAX + 1];     // own grid at the time (<my_gridsquare>), empty if absent
    char    comment[PORTA_COMMENT_MAX + 1];  // <comment>, empty if absent
    char    mode[PORTA_MODE_MAX + 1];              // <mode>, e.g. "FT8"
    char    station_callsign[PORTA_CALLSIGN_MAX + 1]; // <station_callsign>, own call at log time
    char    my_pota_ref[PORTA_POTA_REF_MAX + 1];   // <my_pota_ref>, empty if absent
    char    my_sota_ref[PORTA_SOTA_REF_MAX + 1];   // <my_sota_ref>, empty if absent
} porta_qso_entry_row_t;

#define PORTA_ROW_IMPORTED 0x01u  // from the operator's QRZ logbook, not logged by this station

size_t porta_proto_encode_file_entry_row(const porta_qso_entry_row_t *e,
                                         uint8_t *out, size_t out_cap);
bool porta_proto_parse_file_entry_row(const porta_frame_t *f, porta_qso_entry_row_t *out);

// LOG_PAGE: a page of the log's records, newest first by date, time (HHMM) and ID, older than the cursor
// (all zero for the newest). `take` 1..255. The host answers with up to `take` ENTRY rows, then SUMMARY.
#define PORTA_LOG_PAGE_UNSENT 0x01u  // only records QRZ holds no ID or upload mark for
#define PORTA_LOG_PAGE_DATE   0x02u  // only records of `date`
#define PORTA_LOG_PAGE_CALL   0x04u  // only records with `call`
#define PORTA_LOG_PAGE_OWN    0x08u  // only records this station made, not imported ones
typedef struct {
    uint8_t  flags;
    uint32_t date;
    uint32_t before_date;
    uint16_t before_time;
    uint32_t before_id;
    uint8_t  take;
    char     call[PORTA_CALLSIGN_MAX + 1];  // with PORTA_LOG_PAGE_CALL
} porta_log_page_req_t;

size_t porta_proto_encode_log_page_req(const porta_log_page_req_t *r, uint8_t *out, size_t out_cap);
bool porta_proto_parse_log_page_req(const porta_frame_t *f, porta_log_page_req_t *out);
// What a LOG_PAGE filter matches: the QSO store's QsoStoreSummary with the band and mode names, at most
// PORTA_LOG_SUMMARY_PAIRS pairs, most first; pairs_total says how many there were.
#define PORTA_LOG_SUMMARY_PAIRS 12u
typedef struct {
    uint32_t total;
    uint32_t first_date;  // 20261111, 0 when none has a date
    uint32_t last_date;
    uint16_t days;
    uint8_t  pairs_total;
    uint8_t  pair_count;
    struct {
        char     band[PORTA_BAND_MAX + 1];
        char     mode[PORTA_MODE_MAX + 1];
        uint16_t count;
    } pairs[PORTA_LOG_SUMMARY_PAIRS];
} porta_log_summary_t;

size_t porta_proto_encode_file_summary_row(const porta_log_summary_t *s, uint8_t *out, size_t out_cap);
bool porta_proto_parse_file_summary_row(const porta_frame_t *f, porta_log_summary_t *out);

// LOG_SET: ADIF fields (`<app_qrzlog_logid:10>1234567890...`) to set on a record, as the QSO store's
// patch takes them; a field of no length removes it. At most PORTA_LOG_SET_FIELDS_MAX bytes.
#define PORTA_LOG_SET_FIELDS_MAX (PORTA_PROTO_MAX_PAYLOAD - 5u)
// LOG_IMPORT: a record from the operator's QRZ logbook, or a slice of it, as ADIF fields naming its QRZ ID
// (`<app_qrzlog_logid:10>…`); the first slice carries the call. At most PORTA_LOG_IMPORT_FIELDS_MAX bytes.
#define PORTA_LOG_IMPORT_FIELDS_MAX (PORTA_PROTO_MAX_PAYLOAD - 1u)
size_t porta_proto_encode_log_import(const char *fields, size_t len, uint8_t *out, size_t out_cap);
// `fields_out` holds PORTA_LOG_IMPORT_FIELDS_MAX + 1 bytes; NUL-ended, its length `len_out`.
bool porta_proto_parse_log_import(const porta_frame_t *f, char *fields_out, size_t *len_out);

size_t porta_proto_encode_log_set(uint32_t id, const char *fields, size_t len, uint8_t *out, size_t out_cap);
// `fields_out` holds PORTA_LOG_SET_FIELDS_MAX + 1 bytes; it is NUL-ended and its length is `len_out`.
bool porta_proto_parse_log_set(const porta_frame_t *f, uint32_t *id_out, char *fields_out, size_t *len_out);

// --- STATION_FILE payloads --------------------------------------------------
// The request has no payload. The reply is station.json (docs/architecture/main_board.md, The settings
// file) as the main board holds it now, its secrets masked as an open read's are, cut into TEXT rows of up to
// PORTA_STATION_TEXT_MAX bytes: the receiver joins them in the order they arrive.
#define PORTA_STATION_TEXT_MAX (PORTA_PROTO_MAX_PAYLOAD - 1u)

size_t porta_proto_encode_station_file_req(uint8_t *out, size_t out_cap);
bool porta_proto_parse_station_file_req(const porta_frame_t *f);
size_t porta_proto_encode_station_text(const char *text, size_t len, uint8_t *out, size_t out_cap);
// `text_out` points into the frame, `len_out` bytes of it, not NUL-terminated.
bool porta_proto_parse_station_text(const porta_frame_t *f, const char **text_out, size_t *len_out);

// --- HEARD_PAGE payloads ----------------------------------------------------
// The main board's heard ring (components/heard_ring/include/heard_ring.h): every decode since it started,
// each numbered (`seq`) in the order it was heard. A page is newest first, older than `before` (0: from
// the newest), of `call`'s decodes as sender or, without PORTA_HEARD_PAGE_CALL, of every decode. `take`
// 1..255. The host answers with up to `take` HEARD rows, a HEARD_GROUP per band and mode the filter
// matches, one HEARD_SUMMARY, then the ACK.
#define PORTA_HEARD_PAGE_CALL 0x01u
typedef struct {
    uint8_t  flags;
    uint32_t before;
    uint8_t  take;
    char     call[PORTA_CALLSIGN_MAX + 1];  // with PORTA_HEARD_PAGE_CALL
} porta_heard_page_req_t;

size_t porta_proto_encode_heard_page_req(const porta_heard_page_req_t *r, uint8_t *out, size_t out_cap);
bool porta_proto_parse_heard_page_req(const porta_frame_t *f, porta_heard_page_req_t *out);

// One decode, with what DECODE carries of it (`slot_idx`, `slot_len_ds`, `dial_hz` as there).
#define PORTA_HEARD_TEXT_MAX 37u  // WSJT-X's longest message (heard_ring.h, kHeardTextChars)
#define PORTA_HEARD_CQ 0x01u
#define PORTA_HEARD_TX 0x02u             // the station's own transmission, not a decode
#define PORTA_HEARD_TX_STOPPED 0x04u     // with PORTA_HEARD_TX: keyed, and ended early
#define PORTA_HEARD_TX_NOT_KEYED 0x08u   // with PORTA_HEARD_TX: its slot came and the radio was not keyed
typedef struct {
    uint32_t seq;
    uint32_t slot_idx;
    uint32_t dial_hz;
    uint16_t offset_hz;
    int16_t  dt_centis;
    int8_t   snr;
    uint8_t  slot_len_ds;
    uint8_t  flags;   // PORTA_HEARD_CQ; PORTA_HEARD_TX and how it ended
    uint8_t  worked;  // PORTA_WORKED_*: what the log knows of the sender when the row is read, not when heard
    char     text[PORTA_HEARD_TEXT_MAX + 1];
} porta_heard_row_t;

size_t porta_proto_encode_heard_row(const porta_heard_row_t *r, uint8_t *out, size_t out_cap);
bool porta_proto_parse_heard_row(const porta_frame_t *f, porta_heard_row_t *out);

// One band and mode of what the filter matches (heard_ring.h, HeardGroupSummary), newest first.
#define PORTA_HEARD_HOURS 10u
#define PORTA_HEARD_GROUPS_MAX 8u  // groups a reply carries at most (heard_ring.h, kHeardSummaryGroups)
#define PORTA_HEARD_NO_SNR (-128)  // an hour with nothing heard
typedef struct {
    char     band[PORTA_BAND_MAX + 1];  // "20m"; empty when the dial is on no band
    uint8_t  slot_len_ds;
    uint32_t count;
    uint32_t first_secs;  // UTC seconds; 0 with no clock
    uint32_t last_secs;
    int8_t   snr_now;
    int8_t   snr_median;
    int8_t   snr_best;
    int8_t   hourly[PORTA_HEARD_HOURS];  // oldest first, the last the summary's hour_end
} porta_heard_group_t;

size_t porta_proto_encode_heard_group(const porta_heard_group_t *g, uint8_t *out, size_t out_cap);
bool porta_proto_parse_heard_group(const porta_frame_t *f, porta_heard_group_t *out);

#define PORTA_HEARD_WRAPPED     0x01u  // older decodes were written over: `since` is where the ring begins
#define PORTA_HEARD_MORE_GROUPS 0x02u  // more bands and modes than the groups sent; they only count
#define PORTA_HEARD_MORE        0x04u  // older matching decodes than the page's rows
#define PORTA_HEARD_LOST        0x08u  // `before` reached past the oldest, and older ones were written over
typedef struct {
    uint32_t count;       // every decode the filter matches
    uint32_t since_secs;  // UTC seconds of the oldest timed decode the ring holds, any call; 0 with none
    uint32_t hour_end;    // the UTC hour (seconds / 3600) the groups' hourly series end on
    uint8_t  flags;
} porta_heard_summary_t;

size_t porta_proto_encode_heard_summary(const porta_heard_summary_t *s, uint8_t *out, size_t out_cap);
bool porta_proto_parse_heard_summary(const porta_frame_t *f, porta_heard_summary_t *out);

// JSON for GET /api/heard (porta_event_json.c), shared by the sidekick and the simulator: a row in
// /api/events' decode shape, its `s` the ring's seq; a group; and the summary's members, written after the
// rows' array.
size_t porta_event_json_heard_row(char *out, size_t cap, const porta_heard_row_t *r);
size_t porta_event_json_heard_group(char *out, size_t cap, const porta_heard_group_t *g);
size_t porta_event_json_heard_summary(char *out, size_t cap, const porta_heard_summary_t *s);

// --- Link stress test (docs/architecture/sidekick.md, Port A) -------------
// One direction's payloads. The sequence starts at 0 when that direction
// starts; both directions share the seed from LINK_TEST start and keep
// their own sequences. Pattern is seq % 5, in this order: 0xC6, 0x00, 0xFF,
// alternating 0xAA/0x55, then a per-byte mix of (seed, seq, index) so a gap
// does not desync the checker. Bytes 0..3 are the sequence, little-endian;
// the checker regenerates the whole payload and compares every byte.
// CRC failures stay on porta_decoder_t. This checker only sees a frame the
// decoder already accepted, and counts a drop, a duplicate, or a mismatch.

typedef enum {
    PORTA_LINK_PAT_SYNC = 0,
    PORTA_LINK_PAT_ZERO = 1,
    PORTA_LINK_PAT_ONES = 2,
    PORTA_LINK_PAT_ALT  = 3,
    PORTA_LINK_PAT_PRNG = 4,
    PORTA_LINK_PAT_COUNT = 5,
} porta_link_pattern_t;

typedef enum {
    PORTA_LINK_START    = 1,  // + u32 seed + u8 tune + u32 pass_bytes
    PORTA_LINK_SET_RATE = 2,  // + u32 baud, one of porta_link_rate_at()
    PORTA_LINK_STOP     = 3,
    PORTA_LINK_RESULT   = 4,  // this end's counters for the rate in progress
} porta_link_cmd_t;

// No LINK_DATA for this long and the rate falls back to PORTA_BAUD.
// Also how long a sender waits after its own quota for the other direction.
#define PORTA_LINK_IDLE_MS 3000u

// Payload bytes one direction must exchange, clean, before that rate passes.
// This is the final pass: about 10x the largest firmware image.
// Settings may start a shorter run; the quota has to be one porta_link_pass_at()
// returns, and the start frame carries it so both ends use the same number.
#define PORTA_LINK_PASS_BYTES 14000000u

// After the set-rate frame has left the wire, wait this long before the next
// data frame. The peer may still be shifting out a full TX ring (4096 bytes,
// about 360 ms at 115200) before it can change baud.
#define PORTA_LINK_SETTLE_MS 800u

typedef struct {
    uint32_t seed;
    uint32_t next_seq;
    uint32_t frames_ok;
    uint32_t drops;
    uint32_t duplicates;
    uint32_t mismatches;
} porta_link_checker_t;

void porta_link_data_fill(uint8_t payload[PORTA_PROTO_MAX_PAYLOAD],
                          uint32_t seed, uint32_t seq);
void porta_link_checker_init(porta_link_checker_t *c, uint32_t seed);
// False if `payload` is not one max-length stress payload. Counters unchanged.
bool porta_link_checker_push(porta_link_checker_t *c, const uint8_t *payload,
                             uint8_t len);

// Index 0 is PORTA_BAUD. The other entries are the rates the diagnostic can
// switch to. A baud not in the list is refused by encode and by parse.
unsigned porta_link_rate_count(void);
uint32_t porta_link_rate_at(unsigned index);
bool porta_link_rate_allowed(uint32_t baud);

// Quotas Settings may ask for, shortest first. The last is PORTA_LINK_PASS_BYTES.
unsigned porta_link_pass_count(void);
uint32_t porta_link_pass_at(unsigned index);
bool porta_link_pass_allowed(uint32_t bytes);

// Baud to run at `now_ms`. `last_data_ms` is the last LINK_DATA on this
// rate (set it to `now_ms` when the rate is applied). An idle gap of
// PORTA_LINK_IDLE_MS, or a baud that is not allowed, returns PORTA_BAUD.
uint32_t porta_link_baud_now(uint32_t requested_baud, uint32_t now_ms,
                            uint32_t last_data_ms);

size_t porta_proto_encode_link_start(uint32_t seed, bool tune, uint32_t pass_bytes,
                                     uint8_t *out, size_t out_cap);
size_t porta_proto_encode_link_set_rate(uint32_t baud, uint8_t *out, size_t out_cap);
size_t porta_proto_encode_link_stop(uint8_t *out, size_t out_cap);
size_t porta_proto_encode_link_data(uint32_t seed, uint32_t seq,
                                   uint8_t *out, size_t out_cap);
bool porta_proto_parse_link_start(const porta_frame_t *f, uint32_t *seed_out,
                                  bool *tune_out, uint32_t *pass_bytes_out);
bool porta_proto_parse_link_set_rate(const porta_frame_t *f, uint32_t *baud_out);
bool porta_proto_parse_link_stop(const porta_frame_t *f);

// One end's view of the rate in progress. crc_errors is the delta since the
// rate started, not the decoder's lifetime total.
typedef struct {
    uint32_t baud;
    uint32_t frames_ok;
    uint32_t drops;
    uint32_t duplicates;
    uint32_t mismatches;
    uint32_t crc_errors;
    uint32_t tx_bytes;
    bool running;
    bool failed;
    bool passed;
    bool tune;
} porta_link_status_t;

size_t porta_proto_encode_link_result(const porta_link_status_t *status,
                                     uint8_t *out, size_t out_cap);
bool porta_proto_parse_link_result(const porta_frame_t *f, porta_link_status_t *out);

typedef enum {
    PORTA_LINK_PHASE_IDLE = 0,
    PORTA_LINK_PHASE_RUN = 1,
    PORTA_LINK_PHASE_SETTLE = 2,
    PORTA_LINK_PHASE_DONE = 3,
} porta_link_phase_t;

// Coordinator (the sidekick) sends start, advances the rate, and sends stop.
// The peer (a main board) starts when it sees start, and follows set-rate.
typedef struct {
    porta_link_phase_t phase;
    bool coordinator;
    bool tune;
    bool hold_tx;
    bool stop_requested;
    bool stop_sent;
    bool need_start;
    // Coordinator only. After START, switch once to rate_last before any
    // quota. The run does not visit the rates in between.
    bool need_rate;
    bool rate_failed;
    bool sweep_passed;
    bool note_ready;
    bool crc_latched;
    uint32_t seed;
    uint32_t pass_bytes;
    uint32_t tx_seq;
    uint32_t tx_bytes;
    uint32_t baud;
    uint32_t pending_baud;
    uint32_t settle_at_ms;
    uint32_t last_data_ms;
    uint32_t last_rx_ms;
    uint32_t last_result_ms;
    uint32_t crc_base;
    unsigned rate_index;
    unsigned rate_last;  // the one rate to run, as an index; the peer does not use it
    porta_link_checker_t rx;
    porta_link_status_t peer;
    bool peer_valid;
    // After a rate switch the peer stays quiet until the coordinator's first
    // frame on the new rate, so the two settles cannot eat a sequence number.
    bool await_coord;
    char note[PORTA_EVENT_TEXT_MAX + 1];
} porta_link_run_t;

void porta_link_run_init(porta_link_run_t *r);
void porta_link_run_begin(porta_link_run_t *r, uint32_t seed, uint32_t pass_bytes,
                          bool coordinator, bool tune, unsigned last_rate,
                          uint32_t now_ms);
void porta_link_run_stop(porta_link_run_t *r);
bool porta_link_run_active(const porta_link_run_t *r);

// `apply_baud` is set when this frame must leave the UART before the baud
// changes (a set-rate). Zero means no change. Call porta_link_run_applied
// after that frame has been flushed and the UART is on `apply_baud`.
size_t porta_link_run_next(porta_link_run_t *r, uint32_t now_ms, uint32_t crc_errors,
                           uint8_t *out, size_t out_cap, uint32_t *apply_baud);

// `switch_baud` is set when the peer must change baud before reading further.
void porta_link_run_on_frame(porta_link_run_t *r, const porta_frame_t *f,
                             uint32_t now_ms, uint32_t crc_errors, uint32_t *switch_baud);
void porta_link_run_applied(porta_link_run_t *r, uint32_t now_ms);
void porta_link_run_status(const porta_link_run_t *r, uint32_t crc_errors,
                           porta_link_status_t *out);
// A one-line note when a rate finishes, or 0 if nothing new. Fits the log.
size_t porta_link_run_take_note(porta_link_run_t *r, char *out, size_t cap);

// Browser event rows. The sidekick's GET /api/events and the host scenario
// simulator both call these, so the JSON the page polls has one encoder.
// Each writes one JSON object, no leading comma. Returns the bytes written,
// excluding the NUL, or 0 if `out` is too small. `seq` is the ring cursor
// the poll's `since` compares against.
size_t porta_event_json_log(char *out, size_t cap, uint32_t seq,
                            uint32_t epoch_secs, const char *text);
size_t porta_event_json_decode(char *out, size_t cap, uint32_t seq,
                               const porta_decode_event_t *ev);
size_t porta_event_json_queue(char *out, size_t cap, uint32_t seq,
                              const porta_queue_entry_event_t *ev);
size_t porta_event_json_slot(char *out, size_t cap, uint32_t seq,
                             const porta_slot_state_event_t *ev);
size_t porta_event_json_tx_hud(char *out, size_t cap, uint32_t seq,
                               const porta_tx_hud_event_t *ev);
size_t porta_event_json_usb(char *out, size_t cap, uint32_t seq,
                            const porta_usb_status_event_t *ev);
size_t porta_event_json_sweep(char *out, size_t cap, uint32_t seq,
                              const porta_sweep_event_t *ev);
size_t porta_event_json_radio(char *out, size_t cap, uint32_t seq,
                              const porta_radio_state_event_t *ev);
size_t porta_event_json_activity(char *out, size_t cap, uint32_t seq,
                                 const porta_activity_event_t *ev);
size_t porta_event_json_undecoded(char *out, size_t cap, uint32_t seq,
                                  const porta_undecoded_event_t *ev);

#ifdef __cplusplus
}
#endif
