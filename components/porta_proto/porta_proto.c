#include "porta_proto.h"

#include <string.h>
#include <stdlib.h>

enum {
    ST_IDLE = 0,   // hunting for the sync byte
    ST_TYPE,
    ST_LEN,
    ST_PAYLOAD,
    ST_CRC,
};

uint8_t porta_proto_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

size_t porta_proto_encode(uint8_t type, const uint8_t *payload, uint8_t len,
                          uint8_t *out, size_t out_cap)
{
    const size_t need = 1u + 1u + 1u + (size_t)len + 1u;
    if (!out || out_cap < need) {
        return 0;  // never a partial frame
    }
    if (len > 0 && !payload) {
        return 0;
    }

    out[0] = PORTA_PROTO_SYNC;
    out[1] = type;
    out[2] = len;
    if (len > 0) {
        memcpy(&out[3], payload, len);
    }
    // Covers type, len and payload -- not sync. See the header for why.
    out[3 + len] = porta_proto_crc8(&out[1], (size_t)len + 2u);
    return need;
}

void porta_decoder_init(porta_decoder_t *d)
{
    if (!d) {
        return;
    }
    memset(d, 0, sizeof(*d));
    d->state = ST_IDLE;
}

void porta_decoder_resync(porta_decoder_t *d)
{
    if (!d) {
        return;
    }
    d->state = ST_IDLE;
    d->got = 0;
}

bool porta_decoder_push(porta_decoder_t *d, uint8_t byte, porta_frame_t *out)
{
    if (!d || !out) {
        return false;
    }

    switch (d->state) {
    case ST_IDLE:
        // Sync is only meaningful here. Once a length is known the decoder
        // counts bytes instead of hunting, so a 0xC6 inside a payload is data.
        if (byte == PORTA_PROTO_SYNC) {
            d->state = ST_TYPE;
        }
        return false;

    case ST_TYPE:
        d->type = byte;
        d->state = ST_LEN;
        return false;

    case ST_LEN:
        d->len = byte;
        d->got = 0;
        d->state = (byte == 0) ? ST_CRC : ST_PAYLOAD;
        return false;

    case ST_PAYLOAD:
        d->payload[d->got++] = byte;
        if (d->got >= d->len) {
            d->state = ST_CRC;
        }
        return false;

    case ST_CRC: {
        uint8_t header[2];
        header[0] = d->type;
        header[1] = d->len;
        uint8_t crc = porta_proto_crc8(header, 2);
        // Continue the same CRC across the payload rather than copying the
        // frame into one contiguous buffer just to checksum it.
        for (uint16_t i = 0; i < d->len; ++i) {
            crc ^= d->payload[i];
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u) : (uint8_t)(crc << 1);
            }
        }

        const bool ok = (crc == byte);
        if (ok) {
            out->type = d->type;
            out->len = d->len;
            if (d->len > 0) {
                memcpy(out->payload, d->payload, d->len);
            }
            d->frames_ok++;
        } else {
            d->crc_errors++;
        }
        // Either way we are done with this frame. A bad one is dropped without
        // rescanning the bytes it consumed -- see the header for what that
        // costs and why it is worth it.
        d->state = ST_IDLE;
        d->got = 0;
        return ok;
    }

    default:
        d->state = ST_IDLE;
        return false;
    }
}

size_t porta_proto_encode_hello(uint8_t protocol_version, const char *build_version,
                                uint8_t *out, size_t out_cap)
{
    uint8_t payload[PORTA_HELLO_PAYLOAD_LEN];
    memset(payload, 0, sizeof(payload));
    payload[0] = protocol_version;
    if (build_version) {
        // strncpy semantics without the terminator guarantee: a version that
        // fills all 32 bytes is legal and is not truncated to make room for a
        // NUL that the wire format does not carry.
        size_t n = strnlen(build_version, PORTA_HELLO_VERSION_LEN);
        memcpy(&payload[1], build_version, n);
    }
    return porta_proto_encode(PORTA_MSG_HELLO, payload, (uint8_t)sizeof(payload), out, out_cap);
}

bool porta_proto_parse_hello(const porta_frame_t *f, uint8_t *protocol_version_out,
                              char *build_version_out)
{
    if (!f || f->type != PORTA_MSG_HELLO || f->len != PORTA_HELLO_PAYLOAD_LEN) {
        return false;
    }
    if (protocol_version_out) {
        *protocol_version_out = f->payload[0];
    }
    if (build_version_out) {
        memcpy(build_version_out, &f->payload[1], PORTA_HELLO_VERSION_LEN);
        build_version_out[PORTA_HELLO_VERSION_LEN] = '\0';
    }
    return true;
}

// --- EVENT payloads ------------------------------------------------------

// Shared shape: payload[0] is the subtype, and for text-bearing events the
// remainder is the text. Callers get a NUL-terminated copy even though the wire
// carries none -- the frame length is the terminator.
// subtype(1) + epoch_secs(4), little-endian, shared by every event subtype.
#define EVENT_HEADER_LEN 5u

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static size_t event_text_out(const porta_frame_t *f, size_t body_offset,
                             char *out, size_t out_cap)
{
    if (f->len < body_offset) {
        return 0;
    }
    size_t n = (size_t)f->len - body_offset;
    if (n > out_cap - 1) {
        n = out_cap - 1;
    }
    memcpy(out, &f->payload[body_offset], n);
    out[n] = '\0';
    return n;
}

size_t porta_proto_encode_log(uint32_t epoch_secs, const char *text,
                              uint8_t *out, size_t out_cap)
{
    uint8_t payload[EVENT_HEADER_LEN + PORTA_EVENT_TEXT_MAX];
    payload[0] = PORTA_EVT_LOG;
    put_u32(&payload[1], epoch_secs);
    size_t n = text ? strnlen(text, PORTA_EVENT_TEXT_MAX) : 0;
    if (n > 0) {
        memcpy(&payload[EVENT_HEADER_LEN], text, n);
    }
    return porta_proto_encode(PORTA_MSG_EVENT, payload,
                              (uint8_t)(EVENT_HEADER_LEN + n), out, out_cap);
}

bool porta_proto_parse_log(const porta_frame_t *f, uint32_t *epoch_secs_out,
                           char *text_out)
{
    if (!f || !text_out || f->type != PORTA_MSG_EVENT || f->len < EVENT_HEADER_LEN ||
        f->payload[0] != PORTA_EVT_LOG) {
        return false;
    }
    if (epoch_secs_out) {
        *epoch_secs_out = get_u32(&f->payload[1]);
    }
    event_text_out(f, EVENT_HEADER_LEN, text_out, PORTA_EVENT_TEXT_MAX + 1);
    return true;
}

// subtype | epoch(4) | flags (cq, to me, recent, then worked's three bits) | snr | offset(2) | dt(2) | decode_id(4) |
// slot_idx(4) | slot_len_ds | dial_hz(4) | text...
#define DECODE_BODY_OFFSET (EVENT_HEADER_LEN + 6u + 4u + 9u)

size_t porta_proto_encode_decode(const porta_decode_event_t *d, uint8_t *out, size_t out_cap)
{
    if (!d) {
        return 0;
    }
    uint8_t payload[DECODE_BODY_OFFSET + PORTA_EVENT_TEXT_MAX];
    payload[0] = PORTA_EVT_DECODE;
    put_u32(&payload[1], d->epoch_secs);
    payload[5] = (uint8_t)((d->is_cq ? 0x01u : 0u) |
                           (d->is_to_me ? 0x02u : 0u) |
                           (d->is_recent_qso ? 0x04u : 0u) |
                           ((d->worked & 0x07u) << 3));
    payload[6] = (uint8_t)d->snr;
    payload[7] = (uint8_t)(d->offset_hz & 0xFFu);
    payload[8] = (uint8_t)(d->offset_hz >> 8);
    payload[9] = (uint8_t)((uint16_t)d->dt_centis & 0xFFu);
    payload[10] = (uint8_t)((uint16_t)d->dt_centis >> 8);
    put_u32(&payload[11], d->decode_id);
    put_u32(&payload[15], d->slot_idx);
    payload[19] = d->slot_len_ds;
    put_u32(&payload[20], d->dial_hz);

    size_t n = strnlen(d->text, PORTA_EVENT_TEXT_MAX);
    if (n > 0) {
        memcpy(&payload[DECODE_BODY_OFFSET], d->text, n);
    }
    return porta_proto_encode(PORTA_MSG_EVENT, payload,
                              (uint8_t)(DECODE_BODY_OFFSET + n), out, out_cap);
}

bool porta_proto_parse_decode(const porta_frame_t *f, porta_decode_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len < DECODE_BODY_OFFSET ||
        f->payload[0] != PORTA_EVT_DECODE) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->epoch_secs    = get_u32(&f->payload[1]);
    out->is_cq         = (f->payload[5] & 0x01u) != 0;
    out->is_to_me      = (f->payload[5] & 0x02u) != 0;
    out->is_recent_qso = (f->payload[5] & 0x04u) != 0;
    out->worked        = (uint8_t)((f->payload[5] >> 3) & 0x07u);
    out->snr           = (int8_t)f->payload[6];
    out->offset_hz     = (uint16_t)(f->payload[7] | ((uint16_t)f->payload[8] << 8));
    out->dt_centis     = (int16_t)(uint16_t)(f->payload[9] | ((uint16_t)f->payload[10] << 8));
    out->decode_id     = get_u32(&f->payload[11]);
    out->slot_idx      = get_u32(&f->payload[15]);
    out->slot_len_ds   = f->payload[19];
    out->dial_hz       = get_u32(&f->payload[20]);
    event_text_out(f, DECODE_BODY_OFFSET, out->text, sizeof(out->text));
    return true;
}

// subtype | epoch(4) | entry_id(2) | state | tries_sent | try_limit | flags | mode | dial_hz(4) |
// offset_hz(2) | dxcall_len | dxcall...
#define QUEUE_ENTRY_FIXED_LEN (EVENT_HEADER_LEN + 2u + 1u + 1u + 1u + 1u + 1u + 4u + 2u + 1u)

size_t porta_proto_encode_queue_entry(const porta_queue_entry_event_t *q,
                                      uint8_t *out, size_t out_cap)
{
    if (!q) {
        return 0;
    }
    const size_t call_n = strnlen(q->dxcall, PORTA_CALLSIGN_MAX + 1);
    if (call_n > PORTA_CALLSIGN_MAX) {
        return 0;
    }
    uint8_t payload[QUEUE_ENTRY_FIXED_LEN + PORTA_CALLSIGN_MAX];
    payload[0] = PORTA_EVT_QUEUE_ENTRY;
    put_u32(&payload[1], q->epoch_secs);
    put_u16(&payload[5], q->entry_id);
    payload[7] = q->state;
    payload[8] = q->tries_sent;
    payload[9] = q->try_limit;
    payload[10] = q->flags;
    payload[11] = q->mode;
    put_u32(&payload[12], q->dial_hz);
    put_u16(&payload[16], q->offset_hz);
    payload[18] = (uint8_t)call_n;
    if (call_n > 0) {
        memcpy(&payload[QUEUE_ENTRY_FIXED_LEN], q->dxcall, call_n);
    }
    return porta_proto_encode(PORTA_MSG_EVENT, payload,
                              (uint8_t)(QUEUE_ENTRY_FIXED_LEN + call_n), out, out_cap);
}

bool porta_proto_parse_queue_entry(const porta_frame_t *f, porta_queue_entry_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len < QUEUE_ENTRY_FIXED_LEN ||
        f->payload[0] != PORTA_EVT_QUEUE_ENTRY) {
        return false;
    }
    const uint8_t call_n = f->payload[18];
    if ((size_t)QUEUE_ENTRY_FIXED_LEN + call_n > f->len || call_n > PORTA_CALLSIGN_MAX) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->epoch_secs   = get_u32(&f->payload[1]);
    out->entry_id     = get_u16(&f->payload[5]);
    out->state        = f->payload[7];
    out->tries_sent   = f->payload[8];
    out->try_limit    = f->payload[9];
    out->flags        = f->payload[10];
    out->mode         = f->payload[11];
    out->dial_hz      = get_u32(&f->payload[12]);
    out->offset_hz    = get_u16(&f->payload[16]);
    memcpy(out->dxcall, &f->payload[QUEUE_ENTRY_FIXED_LEN], call_n);
    out->dxcall[call_n] = '\0';
    return true;
}

// subtype | epoch(4) | slot_parity | resolved_offset_hz(2)
#define SLOT_STATE_LEN (EVENT_HEADER_LEN + 1u + 2u + 1u)

size_t porta_proto_encode_slot_state(const porta_slot_state_event_t *s,
                                     uint8_t *out, size_t out_cap)
{
    if (!s) {
        return 0;
    }
    uint8_t payload[SLOT_STATE_LEN];
    payload[0] = PORTA_EVT_SLOT_STATE;
    put_u32(&payload[1], s->epoch_secs);
    payload[5] = s->slot_parity;
    put_u16(&payload[6], s->resolved_offset_hz);
    payload[8] = s->mode;
    return porta_proto_encode(PORTA_MSG_EVENT, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_slot_state(const porta_frame_t *f, porta_slot_state_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len != SLOT_STATE_LEN ||
        f->payload[0] != PORTA_EVT_SLOT_STATE) {
        return false;
    }
    out->epoch_secs        = get_u32(&f->payload[1]);
    out->slot_parity       = f->payload[5];
    out->resolved_offset_hz = get_u16(&f->payload[6]);
    out->mode              = f->payload[8];
    return true;
}

// subtype | epoch(4) | present(1) | kind(1) | vid(2) | pid(2)
#define USB_STATUS_LEN (EVENT_HEADER_LEN + 1u + 1u + 2u + 2u)

size_t porta_proto_encode_usb_status(const porta_usb_status_event_t *u,
                                     uint8_t *out, size_t out_cap)
{
    if (!u) {
        return 0;
    }
    uint8_t payload[USB_STATUS_LEN];
    payload[0] = PORTA_EVT_USB_STATUS;
    put_u32(&payload[1], u->epoch_secs);
    payload[5] = u->present ? 1u : 0u;
    payload[6] = u->kind;
    put_u16(&payload[7], u->vid);
    put_u16(&payload[9], u->pid);
    return porta_proto_encode(PORTA_MSG_EVENT, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_usb_status(const porta_frame_t *f, porta_usb_status_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len != USB_STATUS_LEN ||
        f->payload[0] != PORTA_EVT_USB_STATUS) {
        return false;
    }
    out->epoch_secs = get_u32(&f->payload[1]);
    out->present    = f->payload[5] != 0;
    out->kind       = f->payload[6];
    out->vid        = get_u16(&f->payload[7]);
    out->pid        = get_u16(&f->payload[9]);
    return true;
}

// subtype | epoch(4) | freq_hz(4) | tx(1) | mode(1) | split(1) | want_hz(4)
#define RADIO_STATE_LEN (EVENT_HEADER_LEN + 4u + 1u + 1u + 1u + 4u)

size_t porta_proto_encode_radio_state(const porta_radio_state_event_t *r,
                                      uint8_t *out, size_t out_cap)
{
    if (!r) {
        return 0;
    }
    uint8_t payload[RADIO_STATE_LEN];
    payload[0] = PORTA_EVT_RADIO_STATE;
    put_u32(&payload[1], r->epoch_secs);
    put_u32(&payload[5], r->freq_hz);
    payload[9] = r->tx ? 1u : 0u;
    payload[10] = r->mode;
    payload[11] = r->split ? 1u : 0u;
    put_u32(&payload[12], r->want_hz);
    return porta_proto_encode(PORTA_MSG_EVENT, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_radio_state(const porta_frame_t *f, porta_radio_state_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len != RADIO_STATE_LEN ||
        f->payload[0] != PORTA_EVT_RADIO_STATE) {
        return false;
    }
    out->epoch_secs = get_u32(&f->payload[1]);
    out->freq_hz    = get_u32(&f->payload[5]);
    out->tx         = f->payload[9] != 0;
    out->mode       = f->payload[10];
    out->split      = f->payload[11] != 0;
    out->want_hz    = get_u32(&f->payload[12]);
    return true;
}

// subtype | epoch(4) | slot_idx(4) | block_ms(1) | first(1) | n(1) | lo_hz(2) | hi_hz(2) | mode(1)
// | channel(1) | n x (level(1) | mask(PORTA_ACTIVITY_MASK_BYTES))
#define ACTIVITY_HEADER_LEN (EVENT_HEADER_LEN + 4u + 1u + 1u + 1u + 2u + 2u + 1u + 1u)
#define ACTIVITY_BLOCK_LEN (1u + PORTA_ACTIVITY_MASK_BYTES)

size_t porta_proto_encode_activity(const porta_activity_event_t *a, uint8_t *out, size_t out_cap)
{
    if (!a || a->n == 0 || a->n > PORTA_ACTIVITY_LEVELS_MAX) {
        return 0;
    }
    uint8_t payload[ACTIVITY_HEADER_LEN + PORTA_ACTIVITY_LEVELS_MAX * ACTIVITY_BLOCK_LEN];
    payload[0] = PORTA_EVT_ACTIVITY;
    put_u32(&payload[1], a->epoch_secs);
    put_u32(&payload[5], a->slot_idx);
    payload[9] = a->block_ms;
    payload[10] = a->first;
    payload[11] = a->n;
    put_u16(&payload[12], a->lo_hz);
    put_u16(&payload[14], a->hi_hz);
    payload[16] = a->mode;
    payload[17] = a->channel;
    for (uint8_t i = 0; i < a->n; ++i) {
        uint8_t *blk = &payload[ACTIVITY_HEADER_LEN + i * ACTIVITY_BLOCK_LEN];
        blk[0] = a->level[i];
        memcpy(&blk[1], a->mask[i], PORTA_ACTIVITY_MASK_BYTES);
    }
    return porta_proto_encode(PORTA_MSG_EVENT, payload,
                              (uint8_t)(ACTIVITY_HEADER_LEN + a->n * ACTIVITY_BLOCK_LEN), out, out_cap);
}

bool porta_proto_parse_activity(const porta_frame_t *f, porta_activity_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len < ACTIVITY_HEADER_LEN ||
        f->payload[0] != PORTA_EVT_ACTIVITY) {
        return false;
    }
    const uint8_t n = f->payload[11];
    if (n == 0 || n > PORTA_ACTIVITY_LEVELS_MAX || f->len != ACTIVITY_HEADER_LEN + n * ACTIVITY_BLOCK_LEN) {
        return false;
    }
    out->epoch_secs = get_u32(&f->payload[1]);
    out->slot_idx   = get_u32(&f->payload[5]);
    out->block_ms   = f->payload[9];
    out->first      = f->payload[10];
    out->n          = n;
    out->lo_hz      = get_u16(&f->payload[12]);
    out->hi_hz      = get_u16(&f->payload[14]);
    out->mode       = f->payload[16];
    out->channel    = f->payload[17];
    for (uint8_t i = 0; i < n; ++i) {
        const uint8_t *blk = &f->payload[ACTIVITY_HEADER_LEN + i * ACTIVITY_BLOCK_LEN];
        out->level[i] = blk[0];
        memcpy(out->mask[i], &blk[1], PORTA_ACTIVITY_MASK_BYTES);
    }
    return true;
}

// subtype | epoch(4) | slot_idx(4) | slot_len_ds(1) | why(1)
#define UNDECODED_LEN (EVENT_HEADER_LEN + 4u + 1u + 1u)

size_t porta_proto_encode_undecoded(const porta_undecoded_event_t *u, uint8_t *out, size_t out_cap)
{
    if (!u) {
        return 0;
    }
    uint8_t payload[UNDECODED_LEN];
    payload[0] = PORTA_EVT_UNDECODED;
    put_u32(&payload[1], u->epoch_secs);
    put_u32(&payload[5], u->slot_idx);
    payload[9] = u->slot_len_ds;
    payload[10] = u->why;
    return porta_proto_encode(PORTA_MSG_EVENT, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_undecoded(const porta_frame_t *f, porta_undecoded_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len != UNDECODED_LEN ||
        f->payload[0] != PORTA_EVT_UNDECODED) {
        return false;
    }
    out->epoch_secs  = get_u32(&f->payload[1]);
    out->slot_idx    = get_u32(&f->payload[5]);
    out->slot_len_ds = f->payload[9];
    out->why         = f->payload[10];
    return true;
}

// subtype | boot_id(4)
#define BOOT_LEN (1u + 4u)

size_t porta_proto_encode_boot(uint32_t boot_id, uint8_t *out, size_t out_cap)
{
    uint8_t payload[BOOT_LEN];
    payload[0] = PORTA_EVT_BOOT;
    put_u32(&payload[1], boot_id);
    return porta_proto_encode(PORTA_MSG_EVENT, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_boot(const porta_frame_t *f, uint32_t *boot_id_out)
{
    if (!f || !boot_id_out || f->type != PORTA_MSG_EVENT || f->len != BOOT_LEN ||
        f->payload[0] != PORTA_EVT_BOOT) {
        return false;
    }
    *boot_id_out = get_u32(&f->payload[1]);
    return *boot_id_out != 0;
}

// subtype | epoch(4) | kind(1) | range_index(1) | freq_hz(4) | swr_c(2) | reason(1)
#define SWEEP_EVENT_LEN (EVENT_HEADER_LEN + 1u + 1u + 4u + 2u + 1u)

size_t porta_proto_encode_sweep_event(const porta_sweep_event_t *e, uint8_t *out, size_t out_cap)
{
    if (!e) {
        return 0;
    }
    uint8_t payload[SWEEP_EVENT_LEN];
    payload[0] = PORTA_EVT_SWEEP;
    put_u32(&payload[1], e->epoch_secs);
    payload[5] = e->kind;
    payload[6] = e->range_index;
    put_u32(&payload[7], e->freq_hz);
    put_u16(&payload[11], (uint16_t)e->swr_c);
    payload[13] = e->reason;
    return porta_proto_encode(PORTA_MSG_EVENT, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_sweep_event(const porta_frame_t *f, porta_sweep_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len != SWEEP_EVENT_LEN ||
        f->payload[0] != PORTA_EVT_SWEEP) {
        return false;
    }
    out->epoch_secs  = get_u32(&f->payload[1]);
    out->kind        = f->payload[5];
    out->range_index = f->payload[6];
    out->freq_hz     = get_u32(&f->payload[7]);
    out->swr_c       = (int16_t)get_u16(&f->payload[11]);
    out->reason      = f->payload[13];
    return true;
}

// subtype | epoch(4) | flags | power_dw(2) | swr_c(2) | battery_pct(1) |
// offset_hz(2) | mode(1) | dial_hz(4) | reason_len(1) | reason... | text...
// reason is length-prefixed (short, and text still needs to be the trailing
// free-running field); text runs to the end of the frame same as elsewhere.
#define TX_HUD_FIXED_LEN (EVENT_HEADER_LEN + 1u + 2u + 2u + 1u + 2u + 1u + 4u + 1u)

size_t porta_proto_encode_tx_hud(const porta_tx_hud_event_t *h, uint8_t *out, size_t out_cap)
{
    if (!h) {
        return 0;
    }
    const size_t reason_n = strnlen(h->reason, PORTA_TX_HUD_REASON_MAX + 1);
    if (reason_n > PORTA_TX_HUD_REASON_MAX) {
        return 0;
    }
    uint8_t payload[TX_HUD_FIXED_LEN + PORTA_TX_HUD_REASON_MAX + PORTA_TX_HUD_TEXT_MAX];
    payload[0] = PORTA_EVT_TX_HUD;
    put_u32(&payload[1], h->epoch_secs);
    payload[5] = (uint8_t)((h->active ? 0x01u : 0u) |
                           (h->aborted ? 0x02u : 0u) |
                           (h->writes_blocked ? 0x04u : 0u) |
                           (h->not_keyed ? 0x08u : 0u));
    put_u16(&payload[6], (uint16_t)h->power_dw);
    put_u16(&payload[8], (uint16_t)h->swr_c);
    payload[10] = (uint8_t)h->battery_pct;
    put_u16(&payload[11], h->offset_hz);
    payload[13] = h->mode;
    put_u32(&payload[14], h->dial_hz);
    payload[18] = (uint8_t)reason_n;
    size_t p = TX_HUD_FIXED_LEN;
    if (reason_n > 0) {
        memcpy(&payload[p], h->reason, reason_n);
    }
    p += reason_n;

    const size_t text_n = strnlen(h->text, PORTA_TX_HUD_TEXT_MAX);
    if (text_n > 0) {
        memcpy(&payload[p], h->text, text_n);
    }
    p += text_n;
    return porta_proto_encode(PORTA_MSG_EVENT, payload, (uint8_t)p, out, out_cap);
}

bool porta_proto_parse_tx_hud(const porta_frame_t *f, porta_tx_hud_event_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_EVENT || f->len < TX_HUD_FIXED_LEN ||
        f->payload[0] != PORTA_EVT_TX_HUD) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->epoch_secs      = get_u32(&f->payload[1]);
    out->active          = (f->payload[5] & 0x01u) != 0;
    out->aborted         = (f->payload[5] & 0x02u) != 0;
    out->writes_blocked  = (f->payload[5] & 0x04u) != 0;
    out->not_keyed       = (f->payload[5] & 0x08u) != 0;
    out->power_dw        = (int16_t)get_u16(&f->payload[6]);
    out->swr_c           = (int16_t)get_u16(&f->payload[8]);
    out->battery_pct     = (int8_t)f->payload[10];
    out->offset_hz       = get_u16(&f->payload[11]);
    out->mode            = f->payload[13];
    out->dial_hz         = get_u32(&f->payload[14]);

    const uint8_t reason_n = f->payload[18];
    if (reason_n > PORTA_TX_HUD_REASON_MAX || TX_HUD_FIXED_LEN + reason_n > f->len) {
        return false;
    }
    memcpy(out->reason, &f->payload[TX_HUD_FIXED_LEN], reason_n);
    out->reason[reason_n] = '\0';

    event_text_out(f, TX_HUD_FIXED_LEN + reason_n, out->text, sizeof(out->text));
    return true;
}

// --- ACTION payloads -----------------------------------------------------

uint32_t porta_proto_dated_slot_idx(uint32_t epoch_secs, int64_t slot_idx, uint8_t slot_len_ds)
{
    if (epoch_secs == 0 || slot_idx <= 0 || slot_len_ds == 0) {
        return 0;
    }
    if (slot_idx * (int64_t)slot_len_ds / 10 < (int64_t)PORTA_CLOCK_FLOOR_SECS || slot_idx > UINT32_MAX) {
        return 0;
    }
    return (uint32_t)slot_idx;
}

size_t porta_proto_encode_set_clock(uint32_t epoch_secs, uint16_t millis,
                                    uint8_t *out, size_t out_cap)
{
    uint8_t payload[7];
    payload[0] = PORTA_ACT_SET_CLOCK;
    put_u32(&payload[1], epoch_secs);
    payload[5] = (uint8_t)(millis & 0xFFu);
    payload[6] = (uint8_t)(millis >> 8);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_set_clock(const porta_frame_t *f, uint32_t *epoch_secs_out,
                                 uint16_t *millis_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 7 ||
        f->payload[0] != PORTA_ACT_SET_CLOCK) {
        return false;
    }
    if (epoch_secs_out) {
        *epoch_secs_out = get_u32(&f->payload[1]);
    }
    if (millis_out) {
        *millis_out = (uint16_t)(f->payload[5] | ((uint16_t)f->payload[6] << 8));
    }
    return true;
}

size_t porta_proto_encode_tx_cancel(uint8_t *out, size_t out_cap)
{
    const uint8_t verb = PORTA_ACT_TX_CANCEL;
    return porta_proto_encode(PORTA_MSG_ACTION, &verb, 1, out, out_cap);
}

bool porta_proto_parse_tx_cancel(const porta_frame_t *f)
{
    return f && f->type == PORTA_MSG_ACTION && f->len == 1 &&
           f->payload[0] == PORTA_ACT_TX_CANCEL;
}

size_t porta_proto_encode_connect(uint8_t *out, size_t out_cap)
{
    const uint8_t verb = PORTA_ACT_CONNECT;
    return porta_proto_encode(PORTA_MSG_ACTION, &verb, 1, out, out_cap);
}

bool porta_proto_parse_connect(const porta_frame_t *f)
{
    return f && f->type == PORTA_MSG_ACTION && f->len == 1 &&
           f->payload[0] == PORTA_ACT_CONNECT;
}

size_t porta_proto_encode_tune(bool on, uint32_t dial_hz, uint8_t *out, size_t out_cap)
{
    uint8_t payload[6] = {PORTA_ACT_TUNE, on ? 1u : 0u};
    put_u32(&payload[2], dial_hz);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, dial_hz ? 6u : 2u, out, out_cap);
}

bool porta_proto_parse_tune(const porta_frame_t *f, bool *on_out, uint32_t *dial_hz_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || (f->len != 2 && f->len != 6) ||
        f->payload[0] != PORTA_ACT_TUNE) {
        return false;
    }
    if (on_out) {
        *on_out = (f->payload[1] != 0);
    }
    if (dial_hz_out) {
        *dial_hz_out = f->len == 6 ? get_u32(&f->payload[2]) : 0u;
    }
    return true;
}

uint32_t porta_listen_rate_hz(uint8_t rate)
{
    switch (rate) {
        case PORTA_LISTEN_RATE_48K:
            return 48000u;
        case PORTA_LISTEN_RATE_96K:
            return 96000u;
        case PORTA_LISTEN_RATE_192K:
            return 192000u;
        case PORTA_LISTEN_RATE_384K:
            return 384000u;
        default:
            return 0u;
    }
}

#define LISTEN_WANT_LEN 18u  // rate, four u32, side

static void put_listen(uint8_t *p, const porta_listen_t *w)
{
    p[0] = w->rate;
    put_u32(&p[1], w->center_hz);
    put_u32(&p[5], w->view_lo_hz);
    put_u32(&p[9], w->view_hi_hz);
    put_u32(&p[13], w->carrier_hz);
    p[17] = w->side;
}

static bool get_listen(const uint8_t *p, porta_listen_t *w)
{
    w->rate = p[0];
    w->center_hz = get_u32(&p[1]);
    w->view_lo_hz = get_u32(&p[5]);
    w->view_hi_hz = get_u32(&p[9]);
    w->carrier_hz = get_u32(&p[13]);
    w->side = p[17];
    return porta_listen_rate_hz(w->rate) != 0 && w->view_hi_hz > w->view_lo_hz && w->side <= PORTA_LISTEN_SIDE_AM;
}

size_t porta_proto_encode_listen(bool on, const porta_listen_t *want, uint8_t *out, size_t out_cap)
{
    uint8_t payload[2 + LISTEN_WANT_LEN] = {PORTA_ACT_LISTEN, on ? 1u : 0u};
    if (!on) {
        return porta_proto_encode(PORTA_MSG_ACTION, payload, 2, out, out_cap);
    }
    porta_listen_t check;
    if (!want) {
        return 0;
    }
    put_listen(&payload[2], want);
    if (!get_listen(&payload[2], &check)) {
        return 0;  // never a frame the other end would refuse
    }
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_listen(const porta_frame_t *f, bool *on_out, porta_listen_t *want_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len < 2 || f->payload[0] != PORTA_ACT_LISTEN) {
        return false;
    }
    porta_listen_t want = {0};
    const bool on = f->payload[1] != 0;
    if (on ? (f->len != 2 + LISTEN_WANT_LEN || f->payload[1] != 1 || !get_listen(&f->payload[2], &want))
           : f->len != 2) {
        return false;
    }
    if (on_out) {
        *on_out = on;
    }
    if (want_out) {
        *want_out = want;
    }
    return true;
}

size_t porta_proto_encode_listen_status(const porta_listen_status_t *st, uint8_t *out, size_t out_cap)
{
    uint8_t p[PORTA_LISTEN_STATUS_LEN];
    if (!st) {
        return 0;
    }
    p[0] = PORTA_LISTEN_STATUS;
    p[1] = st->gen;
    put_listen(&p[2], &st->now);
    put_u16(&p[20], st->bins);
    put_u16(&p[22], (uint16_t)st->floor_db);
    p[24] = (uint8_t)st->level_db;
    p[25] = (uint8_t)st->lna_db;
    p[26] = st->flags;
    put_u16(&p[27], st->lost);
    return porta_proto_encode(PORTA_MSG_LISTEN, p, sizeof(p), out, out_cap);
}

bool porta_proto_parse_listen_status(const porta_frame_t *f, porta_listen_status_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_LISTEN || f->len != PORTA_LISTEN_STATUS_LEN ||
        f->payload[0] != PORTA_LISTEN_STATUS) {
        return false;
    }
    const uint8_t *p = f->payload;
    out->gen = p[1];
    if (!get_listen(&p[2], &out->now)) {
        return false;
    }
    out->bins = get_u16(&p[20]);
    out->floor_db = (int16_t)get_u16(&p[22]);
    out->level_db = (int8_t)p[24];
    out->lna_db = (int8_t)p[25];
    out->flags = p[26];
    out->lost = get_u16(&p[27]);
    return true;
}

size_t porta_proto_encode_listen_row(uint8_t gen, uint16_t row, uint16_t offset, const uint8_t *bytes, size_t n,
                                     uint8_t *out, size_t out_cap)
{
    uint8_t p[PORTA_PROTO_MAX_PAYLOAD];
    if (!bytes || n == 0 || n > PORTA_LISTEN_ROW_BYTES_MAX) {
        return 0;
    }
    p[0] = PORTA_LISTEN_ROW;
    p[1] = gen;
    put_u16(&p[2], row);
    put_u16(&p[4], offset);
    memcpy(&p[PORTA_LISTEN_ROW_HEADER], bytes, n);
    return porta_proto_encode(PORTA_MSG_LISTEN, p, (uint8_t)(PORTA_LISTEN_ROW_HEADER + n), out, out_cap);
}

size_t porta_proto_encode_listen_audio(uint32_t first_sample, const uint8_t *ulaw, size_t n, uint8_t *out,
                                       size_t out_cap)
{
    uint8_t p[PORTA_PROTO_MAX_PAYLOAD];
    if (!ulaw || n == 0 || n > PORTA_LISTEN_AUDIO_BYTES_MAX) {
        return 0;
    }
    p[0] = PORTA_LISTEN_AUDIO;
    put_u32(&p[1], first_sample);
    memcpy(&p[PORTA_LISTEN_AUDIO_HEADER], ulaw, n);
    return porta_proto_encode(PORTA_MSG_LISTEN, p, (uint8_t)(PORTA_LISTEN_AUDIO_HEADER + n), out, out_cap);
}

size_t porta_proto_encode_factory_reset(uint8_t flags, uint8_t *out, size_t out_cap)
{
    uint8_t payload[2] = {PORTA_ACT_FACTORY_RESET, flags};
    return porta_proto_encode(PORTA_MSG_ACTION, payload, 2, out, out_cap);
}

bool porta_proto_parse_factory_reset(const porta_frame_t *f, uint8_t *flags_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 2 ||
        f->payload[0] != PORTA_ACT_FACTORY_RESET) {
        return false;
    }
    if (flags_out) {
        *flags_out = f->payload[1];
    }
    return true;
}

size_t porta_proto_encode_update_mode(bool on, uint8_t *out, size_t out_cap)
{
    const uint8_t payload[2] = {PORTA_ACT_UPDATE_MODE, on ? 1u : 0u};
    return porta_proto_encode(PORTA_MSG_ACTION, payload, 2, out, out_cap);
}

bool porta_proto_parse_update_mode(const porta_frame_t *f, bool *on_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 2 ||
        f->payload[0] != PORTA_ACT_UPDATE_MODE || f->payload[1] > 1) {
        return false;
    }
    if (on_out) {
        *on_out = (f->payload[1] != 0);
    }
    return true;
}

// --- Firmware update -----------------------------------------------------

size_t porta_proto_encode_fw_begin(const porta_fw_begin_t *begin, uint8_t *out, size_t out_cap)
{
    if (!begin) {
        return 0;
    }
    uint8_t payload[PORTA_FW_BEGIN_PAYLOAD_LEN];
    memset(payload, 0, sizeof(payload));
    put_u32(payload, begin->size);
    memcpy(&payload[4], begin->sha256, PORTA_FW_SHA256_LEN);
    memcpy(&payload[4 + PORTA_FW_SHA256_LEN], begin->version, strnlen(begin->version, PORTA_FW_VERSION_LEN));
    return porta_proto_encode(PORTA_MSG_FW_BEGIN, payload, (uint8_t)sizeof(payload), out, out_cap);
}

bool porta_proto_parse_fw_begin(const porta_frame_t *f, porta_fw_begin_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_FW_BEGIN || f->len != PORTA_FW_BEGIN_PAYLOAD_LEN) {
        return false;
    }
    out->size = get_u32(f->payload);
    memcpy(out->sha256, &f->payload[4], PORTA_FW_SHA256_LEN);
    memcpy(out->version, &f->payload[4 + PORTA_FW_SHA256_LEN], PORTA_FW_VERSION_LEN);
    out->version[PORTA_FW_VERSION_LEN] = '\0';
    return true;
}

size_t porta_proto_encode_fw_chunk(uint32_t offset, const uint8_t *data, size_t len,
                                   uint8_t *out, size_t out_cap)
{
    if (!data || len == 0 || len > PORTA_FW_CHUNK_MAX) {
        return 0;
    }
    uint8_t payload[4 + PORTA_FW_CHUNK_MAX];
    put_u32(payload, offset);
    memcpy(&payload[4], data, len);
    return porta_proto_encode(PORTA_MSG_FW_CHUNK, payload, (uint8_t)(4 + len), out, out_cap);
}

bool porta_proto_parse_fw_chunk(const porta_frame_t *f, uint32_t *offset_out,
                                const uint8_t **data_out, size_t *len_out)
{
    if (!f || f->type != PORTA_MSG_FW_CHUNK || f->len < 5 || f->len > 4 + PORTA_FW_CHUNK_MAX) {
        return false;
    }
    if (offset_out) {
        *offset_out = get_u32(f->payload);
    }
    if (data_out) {
        *data_out = &f->payload[4];
    }
    if (len_out) {
        *len_out = (size_t)f->len - 4;
    }
    return true;
}

size_t porta_proto_encode_fw_end(bool abort, uint8_t *out, size_t out_cap)
{
    const uint8_t payload[1] = {abort ? 1u : 0u};
    return porta_proto_encode(PORTA_MSG_FW_END, payload, 1, out, out_cap);
}

bool porta_proto_parse_fw_end(const porta_frame_t *f, bool *abort_out)
{
    if (!f || f->type != PORTA_MSG_FW_END || f->len != 1 || f->payload[0] > 1) {
        return false;
    }
    if (abort_out) {
        *abort_out = (f->payload[0] != 0);
    }
    return true;
}

size_t porta_proto_encode_fw_reply(uint8_t type, uint8_t status, uint32_t offset,
                                   uint8_t *out, size_t out_cap)
{
    if (type != PORTA_MSG_FW_BEGIN && type != PORTA_MSG_FW_CHUNK && type != PORTA_MSG_FW_END) {
        return 0;
    }
    uint8_t payload[PORTA_FW_REPLY_PAYLOAD_LEN];
    payload[0] = status;
    put_u32(&payload[1], offset);
    return porta_proto_encode(type, payload, (uint8_t)sizeof(payload), out, out_cap);
}

bool porta_proto_parse_fw_reply(const porta_frame_t *f, uint8_t *type_out, porta_fw_reply_t *out)
{
    if (!f || f->len != PORTA_FW_REPLY_PAYLOAD_LEN ||
        (f->type != PORTA_MSG_FW_BEGIN && f->type != PORTA_MSG_FW_CHUNK && f->type != PORTA_MSG_FW_END)) {
        return false;
    }
    if (type_out) {
        *type_out = f->type;
    }
    if (out) {
        out->status = f->payload[0];
        out->offset = get_u32(&f->payload[1]);
    }
    return true;
}

size_t porta_proto_encode_cq_call(uint8_t mode, uint32_t dial_hz, uint8_t *out, size_t out_cap)
{
    if (mode != PORTA_QUEUE_MODE_FT8 && mode != PORTA_QUEUE_MODE_FT4) {
        return 0;
    }
    uint8_t payload[6] = {PORTA_ACT_CQ_CALL, mode};
    put_u32(&payload[2], dial_hz);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_cq_call(const porta_frame_t *f, uint8_t *mode_out, uint32_t *dial_hz_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 6 || f->payload[0] != PORTA_ACT_CQ_CALL) {
        return false;
    }
    const uint8_t mode = f->payload[1];
    if (mode != PORTA_QUEUE_MODE_FT8 && mode != PORTA_QUEUE_MODE_FT4) {
        return false;
    }
    if (mode_out) {
        *mode_out = mode;
    }
    if (dial_hz_out) {
        *dial_hz_out = get_u32(&f->payload[2]);
    }
    return true;
}

// The channel a Call CQ body names, "<mode> <dial_hz>": FT8 or FT4, then the channel's dial in Hz, as a
// queue entry names its channel. False for anything else.
bool porta_proto_parse_cq_body(const char *body, uint8_t *mode_out, uint32_t *dial_hz_out)
{
    uint8_t mode;
    if (strncmp(body, "FT8 ", 4) == 0) {
        mode = PORTA_QUEUE_MODE_FT8;
    } else if (strncmp(body, "FT4 ", 4) == 0) {
        mode = PORTA_QUEUE_MODE_FT4;
    } else {
        return false;
    }
    const char *digits = body + 4;
    if (*digits < '0' || *digits > '9') {
        return false;
    }
    char *end = NULL;
    const unsigned long long hz = strtoull(digits, &end, 10);
    if (*end != '\0' || hz == 0 || hz > 0xFFFFFFFFull) {
        return false;
    }
    *mode_out = mode;
    *dial_hz_out = (uint32_t)hz;
    return true;
}

size_t porta_proto_encode_radio_read(uint8_t *out, size_t out_cap)
{
    const uint8_t payload[1] = {PORTA_ACT_RADIO_READ};
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_radio_read(const porta_frame_t *f)
{
    return f && f->type == PORTA_MSG_ACTION && f->len == 1 && f->payload[0] == PORTA_ACT_RADIO_READ;
}

size_t porta_proto_encode_radio_set_ptt(uint8_t keying, uint8_t *out, size_t out_cap)
{
    const uint8_t payload[2] = {PORTA_ACT_RADIO_SET_PTT, keying};
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

static bool radio_setting_text_ok(const uint8_t *text, size_t len)
{
    if (len < 3 || len > PORTA_RADIO_SETTING_MAX) {
        return false;
    }
    size_t eq = 0;
    int eqs = 0;
    for (size_t i = 0; i < len; ++i) {
        if (text[i] < 0x21 || text[i] > 0x7e) {
            return false;
        }
        if (text[i] == '=') {
            eq = i;
            ++eqs;
        }
    }
    return eqs == 1 && eq > 0 && eq < len - 1;
}

size_t porta_proto_encode_radio_set_setting(const char *key_value, uint8_t *out, size_t out_cap)
{
    if (!key_value) {
        return 0;
    }
    const size_t len = strlen(key_value);
    if (!radio_setting_text_ok((const uint8_t *)key_value, len)) {
        return 0;
    }
    uint8_t payload[1 + PORTA_RADIO_SETTING_MAX];
    payload[0] = PORTA_ACT_RADIO_SET_SETTING;
    memcpy(payload + 1, key_value, len);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, 1 + len, out, out_cap);
}

bool porta_proto_parse_radio_set_setting(const porta_frame_t *f, char *out, size_t out_cap)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len < 1 || f->payload[0] != PORTA_ACT_RADIO_SET_SETTING) {
        return false;
    }
    const size_t len = (size_t)f->len - 1;
    if (!radio_setting_text_ok(f->payload + 1, len)) {
        return false;
    }
    if (out) {
        if (out_cap <= len) {
            return false;
        }
        memcpy(out, f->payload + 1, len);
        out[len] = 0;
    }
    return true;
}

bool porta_proto_parse_radio_set_ptt(const porta_frame_t *f, uint8_t *keying_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 2 || f->payload[0] != PORTA_ACT_RADIO_SET_PTT) {
        return false;
    }
    if (f->payload[1] != 1 && f->payload[1] != 2) {
        return false;
    }
    if (keying_out) {
        *keying_out = f->payload[1];
    }
    return true;
}

// verb | entry_id(2) | value: QUEUE_TRIES and QUEUE_PARITY share the shape.
static size_t encode_entry_u8(uint8_t verb, uint16_t entry_id, uint8_t value,
                              uint8_t *out, size_t out_cap)
{
    uint8_t payload[4];
    payload[0] = verb;
    put_u16(&payload[1], entry_id);
    payload[3] = value;
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

static bool parse_entry_u8(const porta_frame_t *f, uint8_t verb, uint16_t *entry_id_out,
                           uint8_t *value_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 4 || f->payload[0] != verb) {
        return false;
    }
    if (entry_id_out) {
        *entry_id_out = get_u16(&f->payload[1]);
    }
    if (value_out) {
        *value_out = f->payload[3];
    }
    return true;
}

size_t porta_proto_encode_queue_tries(uint16_t entry_id, uint8_t tries,
                                      uint8_t *out, size_t out_cap)
{
    return encode_entry_u8(PORTA_ACT_QUEUE_TRIES, entry_id, tries, out, out_cap);
}

bool porta_proto_parse_queue_tries(const porta_frame_t *f, uint16_t *entry_id_out,
                                   uint8_t *tries_out)
{
    return parse_entry_u8(f, PORTA_ACT_QUEUE_TRIES, entry_id_out, tries_out);
}

size_t porta_proto_encode_queue_parity(uint16_t entry_id, uint8_t parity,
                                       uint8_t *out, size_t out_cap)
{
    return encode_entry_u8(PORTA_ACT_QUEUE_PARITY, entry_id, parity, out, out_cap);
}

bool porta_proto_parse_queue_parity(const porta_frame_t *f, uint16_t *entry_id_out,
                                    uint8_t *parity_out)
{
    return parse_entry_u8(f, PORTA_ACT_QUEUE_PARITY, entry_id_out, parity_out);
}

size_t porta_proto_encode_queue_cancel(uint16_t entry_id, uint8_t *out, size_t out_cap)
{
    uint8_t payload[3];
    payload[0] = PORTA_ACT_QUEUE_CANCEL;
    put_u16(&payload[1], entry_id);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_queue_cancel(const porta_frame_t *f, uint16_t *entry_id_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 3 ||
        f->payload[0] != PORTA_ACT_QUEUE_CANCEL) {
        return false;
    }
    if (entry_id_out) {
        *entry_id_out = get_u16(&f->payload[1]);
    }
    return true;
}

size_t porta_proto_encode_queue_reply(uint32_t decode_id, uint8_t *out, size_t out_cap)
{
    uint8_t payload[5];
    payload[0] = PORTA_ACT_QUEUE_REPLY;
    put_u32(&payload[1], decode_id);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_queue_reply(const porta_frame_t *f, uint32_t *decode_id_out)
{
    if (!f || f->type != PORTA_MSG_ACTION || f->len != 5 ||
        f->payload[0] != PORTA_ACT_QUEUE_REPLY) {
        return false;
    }
    if (decode_id_out) {
        *decode_id_out = get_u32(&f->payload[1]);
    }
    return true;
}

size_t porta_proto_encode_file_delete(const char *filename, uint8_t *out, size_t out_cap)
{
    uint8_t payload[1 + PORTA_FILENAME_MAX];
    payload[0] = PORTA_ACT_FILE_DELETE;
    size_t n = 0;
    if (filename && filename[0] != '\0') {
        n = strnlen(filename, PORTA_FILENAME_MAX + 1);
        if (n == 0 || n > PORTA_FILENAME_MAX) {
            return 0;
        }
        for (size_t i = 0; i < n; ++i) {
            if (filename[i] == '/' || filename[i] == '\\') {
                return 0;
            }
        }
        memcpy(&payload[1], filename, n);
    }
    return porta_proto_encode(PORTA_MSG_ACTION, payload, (uint8_t)(1 + n), out, out_cap);
}

bool porta_proto_parse_file_delete(const porta_frame_t *f, char *filename_out)
{
    if (!f || !filename_out || f->type != PORTA_MSG_ACTION || f->len < 1 ||
        f->payload[0] != PORTA_ACT_FILE_DELETE ||
        f->len > (uint8_t)(1 + PORTA_FILENAME_MAX)) {
        return false;
    }
    const size_t n = (size_t)f->len - 1u;
    if (n > 0) {
        memcpy(filename_out, &f->payload[1], n);
    }
    filename_out[n] = '\0';
    for (size_t i = 0; i < n; ++i) {
        if (filename_out[i] == '\0' || filename_out[i] == '/' ||
            filename_out[i] == '\\') {
            return false;
        }
    }
    return true;
}

size_t porta_proto_encode_ack(uint8_t verb, uint8_t *out, size_t out_cap)
{
    return porta_proto_encode(PORTA_MSG_ACK, &verb, 1, out, out_cap);
}

size_t porta_proto_encode_nak(uint8_t verb, const char *reason,
                              uint8_t *out, size_t out_cap)
{
    uint8_t payload[1 + PORTA_EVENT_TEXT_MAX];
    payload[0] = verb;
    size_t n = reason ? strnlen(reason, PORTA_EVENT_TEXT_MAX) : 0;
    if (n > 0) {
        memcpy(&payload[1], reason, n);
    }
    return porta_proto_encode(PORTA_MSG_NAK, payload, (uint8_t)(1 + n), out, out_cap);
}

bool porta_proto_parse_ack(const porta_frame_t *f, uint8_t *verb_out)
{
    if (!f || f->type != PORTA_MSG_ACK || f->len != 1) {
        return false;
    }
    if (verb_out) {
        *verb_out = f->payload[0];
    }
    return true;
}

bool porta_proto_parse_nak(const porta_frame_t *f, uint8_t *verb_out, char *reason_out)
{
    if (!f || f->type != PORTA_MSG_NAK || f->len < 1) {
        return false;
    }
    if (verb_out) {
        *verb_out = f->payload[0];
    }
    if (reason_out) {
        event_text_out(f, 1, reason_out, PORTA_EVENT_TEXT_MAX + 1);
    }
    return true;
}

// --- CONFIG payloads -----------------------------------------------------

static size_t encode_config_kv(uint8_t type, const char *key, const char *value,
                               bool require_key, uint8_t *out, size_t out_cap)
{
    const size_t key_n = key ? strnlen(key, PORTA_CONFIG_KEY_MAX + 1) : 0;
    if (key_n > PORTA_CONFIG_KEY_MAX) {
        return 0;
    }
    if (require_key && key_n == 0) {
        return 0;
    }
    const size_t val_n = value ? strnlen(value, PORTA_CONFIG_VALUE_MAX + 1) : 0;
    if (val_n > PORTA_CONFIG_VALUE_MAX) {
        return 0;
    }
    if (1u + key_n + val_n > PORTA_PROTO_MAX_PAYLOAD) {
        return 0;
    }
    uint8_t payload[PORTA_PROTO_MAX_PAYLOAD];
    payload[0] = (uint8_t)key_n;
    if (key_n > 0) {
        memcpy(&payload[1], key, key_n);
    }
    if (val_n > 0) {
        memcpy(&payload[1 + key_n], value, val_n);
    }
    return porta_proto_encode(type, payload, (uint8_t)(1u + key_n + val_n), out, out_cap);
}

static bool parse_config_kv(const porta_frame_t *f, uint8_t type, bool require_key,
                            char *key_out, char *value_out)
{
    if (!f || f->type != type || f->len < 1 || !key_out) {
        return false;
    }
    const uint8_t key_n = f->payload[0];
    if ((size_t)key_n + 1u > f->len || key_n > PORTA_CONFIG_KEY_MAX) {
        return false;
    }
    if (require_key && key_n == 0) {
        return false;
    }
    const size_t val_n = (size_t)f->len - 1u - (size_t)key_n;
    if (val_n > PORTA_CONFIG_VALUE_MAX) {
        return false;
    }
    memcpy(key_out, &f->payload[1], key_n);
    key_out[key_n] = '\0';
    if (value_out) {
        memcpy(value_out, &f->payload[1 + key_n], val_n);
        value_out[val_n] = '\0';
    }
    return true;
}

size_t porta_proto_encode_config_get(const char *key, uint8_t *out, size_t out_cap)
{
    // GET carries no value; empty key means get-all.
    return encode_config_kv(PORTA_MSG_CONFIG_GET, key, NULL, false, out, out_cap);
}

size_t porta_proto_encode_config_set(const char *key, const char *value,
                                     uint8_t *out, size_t out_cap)
{
    if (!value) {
        return 0;
    }
    return encode_config_kv(PORTA_MSG_CONFIG_SET, key, value, true, out, out_cap);
}

size_t porta_proto_encode_config_value(const char *key, const char *value,
                                       uint8_t *out, size_t out_cap)
{
    if (!value) {
        return 0;
    }
    return encode_config_kv(PORTA_MSG_CONFIG_VALUE, key, value, true, out, out_cap);
}

bool porta_proto_parse_config_get(const porta_frame_t *f, char *key_out)
{
    return parse_config_kv(f, PORTA_MSG_CONFIG_GET, false, key_out, NULL);
}

bool porta_proto_parse_config_set(const porta_frame_t *f, char *key_out, char *value_out)
{
    return parse_config_kv(f, PORTA_MSG_CONFIG_SET, true, key_out, value_out);
}

bool porta_proto_parse_config_value(const porta_frame_t *f, char *key_out, char *value_out)
{
    return parse_config_kv(f, PORTA_MSG_CONFIG_VALUE, true, key_out, value_out);
}

// --- LOG_PAGE / FILE_DATA payloads ------------------------------------------

// data_kind(1)=ENTRY | id(4) | date(4) | flags(1) | time_on(5, fixed "HH:MM") | band_len(1) | band... |
// call_len(1) | call... | rst_sent(1) | rst_rcvd(1) | grid_len(1) | grid... |
// freq_len(1) | freq... | my_grid_len(1) | my_grid... | comment_len(1) | comment... |
// mode_len(1) | mode... | station_callsign_len(1) | station_callsign... |
// my_pota_ref_len(1) | my_pota_ref... | my_sota_ref_len(1) | my_sota_ref...
size_t porta_proto_encode_file_entry_row(const porta_qso_entry_row_t *e,
                                         uint8_t *out, size_t out_cap)
{
    if (!e) {
        return 0;
    }
    const size_t time_n = strnlen(e->time_on, 6);
    if (time_n != 5) {
        return 0;  // qso_browse.cpp always yields exactly "HH:MM" or "??:??"
    }
    const size_t band_n = strnlen(e->band, PORTA_BAND_MAX + 1);
    const size_t call_n = strnlen(e->call, PORTA_CALLSIGN_MAX + 1);
    const size_t grid_n = strnlen(e->grid, PORTA_GRID_MAX + 1);
    const size_t freq_n = strnlen(e->freq, PORTA_FREQ_MAX + 1);
    const size_t my_grid_n = strnlen(e->my_grid, PORTA_GRID_MAX + 1);
    const size_t comment_n = strnlen(e->comment, PORTA_COMMENT_MAX + 1);
    const size_t mode_n = strnlen(e->mode, PORTA_MODE_MAX + 1);
    const size_t station_callsign_n = strnlen(e->station_callsign, PORTA_CALLSIGN_MAX + 1);
    const size_t my_pota_ref_n = strnlen(e->my_pota_ref, PORTA_POTA_REF_MAX + 1);
    const size_t my_sota_ref_n = strnlen(e->my_sota_ref, PORTA_SOTA_REF_MAX + 1);
    if (band_n > PORTA_BAND_MAX || call_n > PORTA_CALLSIGN_MAX ||
        grid_n > PORTA_GRID_MAX || freq_n > PORTA_FREQ_MAX ||
        my_grid_n > PORTA_GRID_MAX || comment_n > PORTA_COMMENT_MAX ||
        mode_n > PORTA_MODE_MAX || station_callsign_n > PORTA_CALLSIGN_MAX ||
        my_pota_ref_n > PORTA_POTA_REF_MAX || my_sota_ref_n > PORTA_SOTA_REF_MAX) {
        return 0;
    }
    uint8_t payload[1 + 4 + 4 + 1 + 5 + 1 + PORTA_BAND_MAX + 1 + PORTA_CALLSIGN_MAX + 1 + 1 +
                    1 + PORTA_GRID_MAX + 1 + PORTA_FREQ_MAX +
                    1 + PORTA_GRID_MAX + 1 + PORTA_COMMENT_MAX +
                    1 + PORTA_MODE_MAX + 1 + PORTA_CALLSIGN_MAX +
                    1 + PORTA_POTA_REF_MAX + 1 + PORTA_SOTA_REF_MAX];
    size_t p = 0;
    _Static_assert(sizeof(payload) <= PORTA_PROTO_MAX_PAYLOAD, "a QSO row fits one frame");
    payload[p++] = PORTA_FILE_DATA_ENTRY;
    put_u32(&payload[p], e->id);
    p += 4;
    put_u32(&payload[p], e->date);
    p += 4;
    payload[p++] = e->flags;
    memcpy(&payload[p], e->time_on, 5);
    p += 5;
    payload[p++] = (uint8_t)band_n;
    memcpy(&payload[p], e->band, band_n);
    p += band_n;
    payload[p++] = (uint8_t)call_n;
    memcpy(&payload[p], e->call, call_n);
    p += call_n;
    payload[p++] = (uint8_t)e->rst_sent;
    payload[p++] = (uint8_t)e->rst_rcvd;
    payload[p++] = (uint8_t)grid_n;
    memcpy(&payload[p], e->grid, grid_n);
    p += grid_n;
    payload[p++] = (uint8_t)freq_n;
    memcpy(&payload[p], e->freq, freq_n);
    p += freq_n;
    payload[p++] = (uint8_t)my_grid_n;
    memcpy(&payload[p], e->my_grid, my_grid_n);
    p += my_grid_n;
    payload[p++] = (uint8_t)comment_n;
    memcpy(&payload[p], e->comment, comment_n);
    p += comment_n;
    payload[p++] = (uint8_t)mode_n;
    memcpy(&payload[p], e->mode, mode_n);
    p += mode_n;
    payload[p++] = (uint8_t)station_callsign_n;
    memcpy(&payload[p], e->station_callsign, station_callsign_n);
    p += station_callsign_n;
    payload[p++] = (uint8_t)my_pota_ref_n;
    memcpy(&payload[p], e->my_pota_ref, my_pota_ref_n);
    p += my_pota_ref_n;
    payload[p++] = (uint8_t)my_sota_ref_n;
    memcpy(&payload[p], e->my_sota_ref, my_sota_ref_n);
    p += my_sota_ref_n;
    return porta_proto_encode(PORTA_MSG_FILE_DATA, payload, (uint8_t)p, out, out_cap);
}

bool porta_proto_parse_file_entry_row(const porta_frame_t *f, porta_qso_entry_row_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_FILE_DATA ||
        f->len < 1 + 4 + 4 + 1 + 5 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 ||
        f->payload[0] != PORTA_FILE_DATA_ENTRY) {
        return false;
    }
    size_t p = 1;
    memset(out, 0, sizeof(*out));
    out->id = get_u32(&f->payload[p]);
    p += 4;
    out->date = get_u32(&f->payload[p]);
    p += 4;
    out->flags = f->payload[p++];
    memcpy(out->time_on, &f->payload[p], 5);
    out->time_on[5] = '\0';
    p += 5;

    const uint8_t band_n = f->payload[p++];
    if (band_n > PORTA_BAND_MAX || p + band_n + 1 > f->len) {
        return false;
    }
    memcpy(out->band, &f->payload[p], band_n);
    out->band[band_n] = '\0';
    p += band_n;

    const uint8_t call_n = f->payload[p++];
    if (call_n > PORTA_CALLSIGN_MAX || p + call_n + 2 + 1 + 1 > f->len) {
        return false;
    }
    memcpy(out->call, &f->payload[p], call_n);
    out->call[call_n] = '\0';
    p += call_n;

    out->rst_sent = (int8_t)f->payload[p++];
    out->rst_rcvd = (int8_t)f->payload[p++];

    const uint8_t grid_n = f->payload[p++];
    if (grid_n > PORTA_GRID_MAX || p + grid_n + 1 > f->len) {
        return false;
    }
    memcpy(out->grid, &f->payload[p], grid_n);
    out->grid[grid_n] = '\0';
    p += grid_n;

    const uint8_t freq_n = f->payload[p++];
    if (freq_n > PORTA_FREQ_MAX || p + freq_n + 1 + 1 > f->len) {
        return false;
    }
    memcpy(out->freq, &f->payload[p], freq_n);
    out->freq[freq_n] = '\0';
    p += freq_n;

    const uint8_t my_grid_n = f->payload[p++];
    if (my_grid_n > PORTA_GRID_MAX || p + my_grid_n + 1 > f->len) {
        return false;
    }
    memcpy(out->my_grid, &f->payload[p], my_grid_n);
    out->my_grid[my_grid_n] = '\0';
    p += my_grid_n;

    const uint8_t comment_n = f->payload[p++];
    if (comment_n > PORTA_COMMENT_MAX || p + comment_n + 1 > f->len) {
        return false;
    }
    memcpy(out->comment, &f->payload[p], comment_n);
    out->comment[comment_n] = '\0';
    p += comment_n;

    const uint8_t mode_n = f->payload[p++];
    if (mode_n > PORTA_MODE_MAX || p + mode_n + 1 > f->len) {
        return false;
    }
    memcpy(out->mode, &f->payload[p], mode_n);
    out->mode[mode_n] = '\0';
    p += mode_n;

    const uint8_t station_callsign_n = f->payload[p++];
    if (station_callsign_n > PORTA_CALLSIGN_MAX || p + station_callsign_n + 1 + 1 > f->len) {
        return false;
    }
    memcpy(out->station_callsign, &f->payload[p], station_callsign_n);
    out->station_callsign[station_callsign_n] = '\0';
    p += station_callsign_n;

    const uint8_t my_pota_ref_n = f->payload[p++];
    if (my_pota_ref_n > PORTA_POTA_REF_MAX || p + my_pota_ref_n + 1 > f->len) {
        return false;
    }
    memcpy(out->my_pota_ref, &f->payload[p], my_pota_ref_n);
    out->my_pota_ref[my_pota_ref_n] = '\0';
    p += my_pota_ref_n;

    const uint8_t my_sota_ref_n = f->payload[p++];
    if (my_sota_ref_n > PORTA_SOTA_REF_MAX || p + my_sota_ref_n != f->len) {
        return false;
    }
    memcpy(out->my_sota_ref, &f->payload[p], my_sota_ref_n);
    out->my_sota_ref[my_sota_ref_n] = '\0';
    p += my_sota_ref_n;

    return true;
}

// flags(1) | date(4) | before_date(4) | before_time(2) | before_id(4) | take(1) [| call_len(1) | call...]
size_t porta_proto_encode_log_page_req(const porta_log_page_req_t *r, uint8_t *out, size_t out_cap)
{
    if (!r || r->take == 0) {
        return 0;
    }
    uint8_t payload[17 + PORTA_CALLSIGN_MAX];
    size_t n = 16;
    payload[0] = r->flags;
    put_u32(&payload[1], r->date);
    put_u32(&payload[5], r->before_date);
    put_u16(&payload[9], r->before_time);
    put_u32(&payload[11], r->before_id);
    payload[15] = r->take;
    if (r->flags & PORTA_LOG_PAGE_CALL) {
        const size_t call_n = strnlen(r->call, PORTA_CALLSIGN_MAX + 1);
        if (call_n == 0 || call_n > PORTA_CALLSIGN_MAX) {
            return 0;
        }
        payload[n++] = (uint8_t)call_n;
        memcpy(&payload[n], r->call, call_n);
        n += call_n;
    }
    return porta_proto_encode(PORTA_MSG_LOG_PAGE, payload, (uint8_t)n, out, out_cap);
}

bool porta_proto_parse_log_page_req(const porta_frame_t *f, porta_log_page_req_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_LOG_PAGE || f->len < 16 || f->payload[15] == 0) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->flags = f->payload[0];
    out->date = get_u32(&f->payload[1]);
    out->before_date = get_u32(&f->payload[5]);
    out->before_time = get_u16(&f->payload[9]);
    out->before_id = get_u32(&f->payload[11]);
    out->take = f->payload[15];
    if (out->flags & PORTA_LOG_PAGE_CALL) {
        if (f->len < 17) {
            return false;
        }
        const uint8_t call_n = f->payload[16];
        if (call_n == 0 || call_n > PORTA_CALLSIGN_MAX || (size_t)17 + call_n != f->len) {
            return false;
        }
        memcpy(out->call, &f->payload[17], call_n);
        out->call[call_n] = '\0';
        for (size_t i = 0; i < call_n; ++i) {
            if (out->call[i] == '\0') {
                return false;
            }
        }
        return true;
    }
    return f->len == 16;
}

// data_kind(1)=SUMMARY | total(4) | first_date(4) | last_date(4) | days(2) | pairs_total(1) | pair_count(1) |
// pair_count x (band_len(1) | band... | mode_len(1) | mode... | count(2))
size_t porta_proto_encode_file_summary_row(const porta_log_summary_t *s, uint8_t *out, size_t out_cap)
{
    if (!s || s->pair_count > PORTA_LOG_SUMMARY_PAIRS) {
        return 0;
    }
    uint8_t payload[17 + PORTA_LOG_SUMMARY_PAIRS * (1 + PORTA_BAND_MAX + 1 + PORTA_MODE_MAX + 2)];
    _Static_assert(sizeof(payload) <= PORTA_PROTO_MAX_PAYLOAD, "a summary fits one frame");
    size_t p = 0;
    payload[p++] = PORTA_FILE_DATA_SUMMARY;
    put_u32(&payload[p], s->total);
    p += 4;
    put_u32(&payload[p], s->first_date);
    p += 4;
    put_u32(&payload[p], s->last_date);
    p += 4;
    put_u16(&payload[p], s->days);
    p += 2;
    payload[p++] = s->pairs_total;
    payload[p++] = s->pair_count;
    for (size_t i = 0; i < s->pair_count; ++i) {
        const size_t band_n = strnlen(s->pairs[i].band, PORTA_BAND_MAX + 1);
        const size_t mode_n = strnlen(s->pairs[i].mode, PORTA_MODE_MAX + 1);
        if (band_n > PORTA_BAND_MAX || mode_n > PORTA_MODE_MAX) {
            return 0;
        }
        payload[p++] = (uint8_t)band_n;
        memcpy(&payload[p], s->pairs[i].band, band_n);
        p += band_n;
        payload[p++] = (uint8_t)mode_n;
        memcpy(&payload[p], s->pairs[i].mode, mode_n);
        p += mode_n;
        put_u16(&payload[p], s->pairs[i].count);
        p += 2;
    }
    return porta_proto_encode(PORTA_MSG_FILE_DATA, payload, (uint8_t)p, out, out_cap);
}

bool porta_proto_parse_file_summary_row(const porta_frame_t *f, porta_log_summary_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_FILE_DATA || f->len < 17 || f->payload[0] != PORTA_FILE_DATA_SUMMARY) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    size_t p = 1;
    out->total = get_u32(&f->payload[p]);
    p += 4;
    out->first_date = get_u32(&f->payload[p]);
    p += 4;
    out->last_date = get_u32(&f->payload[p]);
    p += 4;
    out->days = get_u16(&f->payload[p]);
    p += 2;
    out->pairs_total = f->payload[p++];
    out->pair_count = f->payload[p++];
    if (out->pair_count > PORTA_LOG_SUMMARY_PAIRS) {
        return false;
    }
    for (size_t i = 0; i < out->pair_count; ++i) {
        if (p + 1 > f->len) return false;
        const uint8_t band_n = f->payload[p++];
        if (band_n > PORTA_BAND_MAX || p + band_n + 1 > f->len) return false;
        memcpy(out->pairs[i].band, &f->payload[p], band_n);
        p += band_n;
        const uint8_t mode_n = f->payload[p++];
        if (mode_n > PORTA_MODE_MAX || p + mode_n + 2 > f->len) return false;
        memcpy(out->pairs[i].mode, &f->payload[p], mode_n);
        p += mode_n;
        out->pairs[i].count = get_u16(&f->payload[p]);
        p += 2;
    }
    return p == f->len;
}

// flags(1) | before(4) | take(1) [| call_len(1) | call...]
size_t porta_proto_encode_station_file_req(uint8_t *out, size_t out_cap)
{
    return porta_proto_encode(PORTA_MSG_STATION_FILE, NULL, 0, out, out_cap);
}

bool porta_proto_parse_station_file_req(const porta_frame_t *f)
{
    return f && f->type == PORTA_MSG_STATION_FILE && f->len == 0;
}

size_t porta_proto_encode_station_text(const char *text, size_t len, uint8_t *out, size_t out_cap)
{
    if (!text || len == 0 || len > PORTA_STATION_TEXT_MAX) {
        return 0;
    }
    uint8_t payload[PORTA_PROTO_MAX_PAYLOAD];
    payload[0] = PORTA_FILE_DATA_TEXT;
    memcpy(payload + 1, text, len);
    return porta_proto_encode(PORTA_MSG_FILE_DATA, payload, (uint8_t)(len + 1), out, out_cap);
}

bool porta_proto_parse_station_text(const porta_frame_t *f, const char **text_out, size_t *len_out)
{
    if (!f || !text_out || !len_out || f->type != PORTA_MSG_FILE_DATA || f->len < 2 ||
        f->payload[0] != PORTA_FILE_DATA_TEXT) {
        return false;
    }
    *text_out = (const char *)f->payload + 1;
    *len_out = (size_t)f->len - 1;
    return true;
}

size_t porta_proto_encode_heard_page_req(const porta_heard_page_req_t *r, uint8_t *out, size_t out_cap)
{
    if (!r || r->take == 0) {
        return 0;
    }
    uint8_t payload[7 + PORTA_CALLSIGN_MAX];
    size_t n = 6;
    payload[0] = r->flags;
    put_u32(&payload[1], r->before);
    payload[5] = r->take;
    if (r->flags & PORTA_HEARD_PAGE_CALL) {
        const size_t call_n = strnlen(r->call, PORTA_CALLSIGN_MAX + 1);
        if (call_n == 0 || call_n > PORTA_CALLSIGN_MAX) {
            return 0;
        }
        payload[n++] = (uint8_t)call_n;
        memcpy(&payload[n], r->call, call_n);
        n += call_n;
    }
    return porta_proto_encode(PORTA_MSG_HEARD_PAGE, payload, (uint8_t)n, out, out_cap);
}

bool porta_proto_parse_heard_page_req(const porta_frame_t *f, porta_heard_page_req_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_HEARD_PAGE || f->len < 6 || f->payload[5] == 0) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->flags = f->payload[0];
    out->before = get_u32(&f->payload[1]);
    out->take = f->payload[5];
    if (!(out->flags & PORTA_HEARD_PAGE_CALL)) {
        return f->len == 6;
    }
    if (f->len < 7) {
        return false;
    }
    const uint8_t call_n = f->payload[6];
    if (call_n == 0 || call_n > PORTA_CALLSIGN_MAX || (size_t)7 + call_n != f->len) {
        return false;
    }
    memcpy(out->call, &f->payload[7], call_n);
    out->call[call_n] = '\0';
    return strlen(out->call) == call_n;
}

// data_kind(1)=HEARD | seq(4) | slot_idx(4) | dial_hz(4) | offset_hz(2) | dt_centis(2) | snr(1) |
// slot_len_ds(1) | flags(1) | worked(1) | text_len(1) | text...
size_t porta_proto_encode_heard_row(const porta_heard_row_t *r, uint8_t *out, size_t out_cap)
{
    if (!r) {
        return 0;
    }
    const size_t text_n = strnlen(r->text, PORTA_HEARD_TEXT_MAX + 1);
    if (text_n > PORTA_HEARD_TEXT_MAX) {
        return 0;
    }
    uint8_t payload[23 + PORTA_HEARD_TEXT_MAX];
    size_t p = 0;
    payload[p++] = PORTA_FILE_DATA_HEARD;
    put_u32(&payload[p], r->seq);
    p += 4;
    put_u32(&payload[p], r->slot_idx);
    p += 4;
    put_u32(&payload[p], r->dial_hz);
    p += 4;
    put_u16(&payload[p], r->offset_hz);
    p += 2;
    put_u16(&payload[p], (uint16_t)r->dt_centis);
    p += 2;
    payload[p++] = (uint8_t)r->snr;
    payload[p++] = r->slot_len_ds;
    payload[p++] = r->flags;
    payload[p++] = r->worked;
    payload[p++] = (uint8_t)text_n;
    memcpy(&payload[p], r->text, text_n);
    p += text_n;
    return porta_proto_encode(PORTA_MSG_FILE_DATA, payload, (uint8_t)p, out, out_cap);
}

bool porta_proto_parse_heard_row(const porta_frame_t *f, porta_heard_row_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_FILE_DATA || f->len < 23 || f->payload[0] != PORTA_FILE_DATA_HEARD) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    size_t p = 1;
    out->seq = get_u32(&f->payload[p]);
    p += 4;
    out->slot_idx = get_u32(&f->payload[p]);
    p += 4;
    out->dial_hz = get_u32(&f->payload[p]);
    p += 4;
    out->offset_hz = get_u16(&f->payload[p]);
    p += 2;
    out->dt_centis = (int16_t)get_u16(&f->payload[p]);
    p += 2;
    out->snr = (int8_t)f->payload[p++];
    out->slot_len_ds = f->payload[p++];
    out->flags = f->payload[p++];
    out->worked = f->payload[p++];
    const uint8_t text_n = f->payload[p++];
    if (text_n > PORTA_HEARD_TEXT_MAX || p + text_n != f->len) {
        return false;
    }
    memcpy(out->text, &f->payload[p], text_n);
    out->text[text_n] = '\0';
    return strlen(out->text) == text_n;
}

// data_kind(1)=HEARD_GROUP | band_len(1) | band... | slot_len_ds(1) | count(4) | first_secs(4) | last_secs(4) |
// snr_now(1) | snr_median(1) | snr_best(1) | hourly(PORTA_HEARD_HOURS)
size_t porta_proto_encode_heard_group(const porta_heard_group_t *g, uint8_t *out, size_t out_cap)
{
    if (!g) {
        return 0;
    }
    const size_t band_n = strnlen(g->band, PORTA_BAND_MAX + 1);
    if (band_n > PORTA_BAND_MAX) {
        return 0;
    }
    uint8_t payload[18 + PORTA_BAND_MAX + PORTA_HEARD_HOURS];
    size_t p = 0;
    payload[p++] = PORTA_FILE_DATA_HEARD_GROUP;
    payload[p++] = (uint8_t)band_n;
    memcpy(&payload[p], g->band, band_n);
    p += band_n;
    payload[p++] = g->slot_len_ds;
    put_u32(&payload[p], g->count);
    p += 4;
    put_u32(&payload[p], g->first_secs);
    p += 4;
    put_u32(&payload[p], g->last_secs);
    p += 4;
    payload[p++] = (uint8_t)g->snr_now;
    payload[p++] = (uint8_t)g->snr_median;
    payload[p++] = (uint8_t)g->snr_best;
    for (size_t i = 0; i < PORTA_HEARD_HOURS; ++i) {
        payload[p++] = (uint8_t)g->hourly[i];
    }
    return porta_proto_encode(PORTA_MSG_FILE_DATA, payload, (uint8_t)p, out, out_cap);
}

bool porta_proto_parse_heard_group(const porta_frame_t *f, porta_heard_group_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_FILE_DATA || f->len < 2 || f->payload[0] != PORTA_FILE_DATA_HEARD_GROUP) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    size_t p = 1;
    const uint8_t band_n = f->payload[p++];
    if (band_n > PORTA_BAND_MAX || (size_t)18 + band_n + PORTA_HEARD_HOURS != f->len) {
        return false;
    }
    memcpy(out->band, &f->payload[p], band_n);
    out->band[band_n] = '\0';
    p += band_n;
    out->slot_len_ds = f->payload[p++];
    out->count = get_u32(&f->payload[p]);
    p += 4;
    out->first_secs = get_u32(&f->payload[p]);
    p += 4;
    out->last_secs = get_u32(&f->payload[p]);
    p += 4;
    out->snr_now = (int8_t)f->payload[p++];
    out->snr_median = (int8_t)f->payload[p++];
    out->snr_best = (int8_t)f->payload[p++];
    for (size_t i = 0; i < PORTA_HEARD_HOURS; ++i) {
        out->hourly[i] = (int8_t)f->payload[p++];
    }
    return strlen(out->band) == band_n;
}

// data_kind(1)=HEARD_SUMMARY | count(4) | since_secs(4) | hour_end(4) | flags(1)
size_t porta_proto_encode_heard_summary(const porta_heard_summary_t *s, uint8_t *out, size_t out_cap)
{
    if (!s) {
        return 0;
    }
    uint8_t payload[14];
    payload[0] = PORTA_FILE_DATA_HEARD_SUMMARY;
    put_u32(&payload[1], s->count);
    put_u32(&payload[5], s->since_secs);
    put_u32(&payload[9], s->hour_end);
    payload[13] = s->flags;
    return porta_proto_encode(PORTA_MSG_FILE_DATA, payload, sizeof(payload), out, out_cap);
}

bool porta_proto_parse_heard_summary(const porta_frame_t *f, porta_heard_summary_t *out)
{
    if (!f || !out || f->type != PORTA_MSG_FILE_DATA || f->len != 14 ||
        f->payload[0] != PORTA_FILE_DATA_HEARD_SUMMARY) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->count = get_u32(&f->payload[1]);
    out->since_secs = get_u32(&f->payload[5]);
    out->hour_end = get_u32(&f->payload[9]);
    out->flags = f->payload[13];
    return true;
}

// verb(1)=LOG_IMPORT | fields...
size_t porta_proto_encode_log_import(const char *fields, size_t len, uint8_t *out, size_t out_cap)
{
    if (!fields || len == 0 || len > PORTA_LOG_IMPORT_FIELDS_MAX) {
        return 0;
    }
    uint8_t payload[PORTA_PROTO_MAX_PAYLOAD];
    payload[0] = PORTA_ACT_LOG_IMPORT;
    memcpy(&payload[1], fields, len);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, (uint8_t)(1 + len), out, out_cap);
}

bool porta_proto_parse_log_import(const porta_frame_t *f, char *fields_out, size_t *len_out)
{
    if (!f || !fields_out || !len_out || f->type != PORTA_MSG_ACTION || f->len < 2 ||
        f->payload[0] != PORTA_ACT_LOG_IMPORT) {
        return false;
    }
    *len_out = (size_t)f->len - 1u;
    memcpy(fields_out, &f->payload[1], *len_out);
    fields_out[*len_out] = '\0';
    return true;
}

// verb(1)=LOG_SET | id(4) | fields...
size_t porta_proto_encode_log_set(uint32_t id, const char *fields, size_t len, uint8_t *out, size_t out_cap)
{
    if (!fields || len == 0 || len > PORTA_LOG_SET_FIELDS_MAX || id == 0) {
        return 0;
    }
    uint8_t payload[PORTA_PROTO_MAX_PAYLOAD];
    payload[0] = PORTA_ACT_LOG_SET;
    put_u32(&payload[1], id);
    memcpy(&payload[5], fields, len);
    return porta_proto_encode(PORTA_MSG_ACTION, payload, (uint8_t)(5 + len), out, out_cap);
}

bool porta_proto_parse_log_set(const porta_frame_t *f, uint32_t *id_out, char *fields_out, size_t *len_out)
{
    if (!f || !id_out || !fields_out || !len_out || f->type != PORTA_MSG_ACTION || f->len < 6 ||
        f->payload[0] != PORTA_ACT_LOG_SET) {
        return false;
    }
    *id_out = get_u32(&f->payload[1]);
    *len_out = (size_t)f->len - 5u;
    memcpy(fields_out, &f->payload[5], *len_out);
    fields_out[*len_out] = '\0';
    return *id_out != 0;
}

size_t porta_proto_encode_sweep_start(const porta_sweep_range_t *ranges, size_t count,
                                      uint8_t *out, size_t out_cap)
{
    if (!ranges || count == 0 || count > PORTA_SWEEP_MAX_RANGES) {
        return 0;
    }
    uint8_t payload[2 + 6 * PORTA_SWEEP_MAX_RANGES];
    payload[0] = PORTA_ACT_SWEEP_START;
    payload[1] = (uint8_t)count;
    for (size_t i = 0; i < count; ++i) {
        put_u16(&payload[2 + 6 * i], ranges[i].lo_khz);
        put_u16(&payload[4 + 6 * i], ranges[i].hi_khz);
        put_u16(&payload[6 + 6 * i], ranges[i].step_khz);
    }
    return porta_proto_encode(PORTA_MSG_ACTION, payload, (uint8_t)(2 + 6 * count), out, out_cap);
}

bool porta_proto_parse_sweep_start(const porta_frame_t *f, porta_sweep_range_t *ranges_out,
                                   size_t *count_out)
{
    if (!f || !ranges_out || !count_out || f->type != PORTA_MSG_ACTION || f->len < 2 ||
        f->payload[0] != PORTA_ACT_SWEEP_START) {
        return false;
    }
    const size_t count = f->payload[1];
    if (count == 0 || count > PORTA_SWEEP_MAX_RANGES || f->len != 2 + 6 * count) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        ranges_out[i].lo_khz   = get_u16(&f->payload[2 + 6 * i]);
        ranges_out[i].hi_khz   = get_u16(&f->payload[4 + 6 * i]);
        ranges_out[i].step_khz = get_u16(&f->payload[6 + 6 * i]);
    }
    *count_out = count;
    return true;
}
