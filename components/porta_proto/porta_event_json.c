#include "porta_proto.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

// Same escaping host_link.c used when these rows were formatted inline.
// A quote or backslash is escaped; a control byte becomes \u00XX.
static void json_escape(const char *in, char *out, size_t out_cap)
{
    size_t w = 0;
    if (!in || out_cap == 0) {
        return;
    }
    for (size_t i = 0; in[i] && w + 7 < out_cap; ++i) {
        const unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') {
            out[w++] = '\\';
            out[w++] = (char)c;
        } else if (c < 0x20 || c == 0x7F) {
            w += (size_t)snprintf(&out[w], out_cap - w, "\\u%04x", c);
        } else {
            out[w++] = (char)c;
        }
    }
    out[w] = '\0';
}

static size_t finish(char *out, size_t cap, int n)
{
    if (n < 0 || (size_t)n >= cap) {
        if (cap > 0) {
            out[0] = '\0';
        }
        return 0;
    }
    return (size_t)n;
}

size_t porta_event_json_log(char *out, size_t cap, uint32_t seq,
                            uint32_t epoch_secs, const char *text)
{
    char esc[PORTA_EVENT_TEXT_MAX * 6 + 1];
    json_escape(text ? text : "", esc, sizeof(esc));
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":0,\"x\":\"%s\"}",
                           seq, epoch_secs, esc);
    return finish(out, cap, n);
}

size_t porta_event_json_decode(char *out, size_t cap, uint32_t seq,
                               const porta_decode_event_t *ev)
{
    char esc[PORTA_EVENT_TEXT_MAX * 6 + 1];
    if (!ev) {
        return 0;
    }
    json_escape(ev->text, esc, sizeof(esc));
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":1,\"x\":\"%s\","
                           "\"id\":%" PRIu32 ",\"snr\":%d,\"hz\":%u,\"dt\":%.2f,\"cq\":%d,\"me\":%d,\"rq\":%d,\"wk\":%u,"
                           "\"si\":%" PRIu32 ",\"sl\":%u,\"fq\":%" PRIu32 "}",
                           seq, ev->epoch_secs, esc, ev->decode_id, ev->snr,
                           ev->offset_hz, ev->dt_centis / 100.0, ev->is_cq ? 1 : 0,
                           ev->is_to_me ? 1 : 0, ev->is_recent_qso ? 1 : 0, (unsigned)ev->worked,
                           ev->slot_idx, (unsigned)ev->slot_len_ds, ev->dial_hz);
    return finish(out, cap, n);
}

size_t porta_event_json_queue(char *out, size_t cap, uint32_t seq,
                              const porta_queue_entry_event_t *ev)
{
    char esc[PORTA_CALLSIGN_MAX * 6 + 1];
    if (!ev) {
        return 0;
    }
    json_escape(ev->dxcall, esc, sizeof(esc));
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":2,\"eid\":%u,"
                           "\"st\":%u,\"ts\":%u,\"tl\":%u,\"p\":%u,\"cu\":%u,"
                           "\"md\":%u,\"fq\":%" PRIu32 ",\"off\":%u,\"x\":\"%s\"}",
                           seq, ev->epoch_secs, ev->entry_id, ev->state,
                           ev->tries_sent, ev->try_limit, (ev->flags & PORTA_QUEUE_ODD) ? 1u : 0u,
                           (ev->flags & PORTA_QUEUE_CUSTOM) ? 1u : 0u, ev->mode, ev->dial_hz,
                           ev->offset_hz, esc);
    return finish(out, cap, n);
}

size_t porta_event_json_slot(char *out, size_t cap, uint32_t seq,
                             const porta_slot_state_event_t *ev)
{
    if (!ev) {
        return 0;
    }
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":3,"
                           "\"sp\":%u,\"hz\":%u,\"md\":%u}",
                           seq, ev->epoch_secs, ev->slot_parity, ev->resolved_offset_hz, ev->mode);
    return finish(out, cap, n);
}

size_t porta_event_json_tx_hud(char *out, size_t cap, uint32_t seq,
                               const porta_tx_hud_event_t *ev)
{
    char esc[PORTA_TX_HUD_TEXT_MAX * 6 + 1];
    char esc_reason[PORTA_TX_HUD_REASON_MAX * 6 + 1];
    if (!ev) {
        return 0;
    }
    json_escape(ev->text, esc, sizeof(esc));
    json_escape(ev->reason, esc_reason, sizeof(esc_reason));
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":4,"
                           "\"active\":%d,\"aborted\":%d,\"wrblk\":%d,\"nk\":%d,"
                           "\"pw\":%d,\"swr\":%d,\"batt\":%d,\"hz\":%u,\"md\":%u,\"fq\":%" PRIu32 ","
                           "\"reason\":\"%s\",\"x\":\"%s\"}",
                           seq, ev->epoch_secs,
                           ev->active ? 1 : 0, ev->aborted ? 1 : 0, ev->writes_blocked ? 1 : 0,
                           ev->not_keyed ? 1 : 0,
                           ev->power_dw, ev->swr_c, ev->battery_pct, ev->offset_hz, ev->mode, ev->dial_hz,
                           esc_reason, esc);
    return finish(out, cap, n);
}

size_t porta_event_json_usb(char *out, size_t cap, uint32_t seq,
                            const porta_usb_status_event_t *ev)
{
    if (!ev) {
        return 0;
    }
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":5,"
                           "\"present\":%d,\"kind\":%u,\"vid\":%u,\"pid\":%u}",
                           seq, ev->epoch_secs,
                           ev->present ? 1 : 0, ev->kind, ev->vid, ev->pid);
    return finish(out, cap, n);
}

size_t porta_event_json_sweep(char *out, size_t cap, uint32_t seq,
                              const porta_sweep_event_t *ev)
{
    if (!ev) {
        return 0;
    }
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":6,"
                           "\"k\":%u,\"r\":%u,\"hz\":%" PRIu32 ",\"swr\":%d,\"why\":%u}",
                           seq, ev->epoch_secs, ev->kind, ev->range_index, ev->freq_hz,
                           ev->swr_c, ev->reason);
    return finish(out, cap, n);
}

size_t porta_event_json_radio(char *out, size_t cap, uint32_t seq,
                              const porta_radio_state_event_t *ev)
{
    if (!ev) {
        return 0;
    }
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":7,"
                           "\"hz\":%" PRIu32 ",\"tx\":%u,\"md\":%u,\"sp\":%u,\"want\":%" PRIu32 "}",
                           seq, ev->epoch_secs, ev->freq_hz, ev->tx ? 1u : 0u, ev->mode,
                           ev->split ? 1u : 0u, ev->want_hz);
    return finish(out, cap, n);
}

size_t porta_event_json_activity(char *out, size_t cap, uint32_t seq,
                                 const porta_activity_event_t *ev)
{
    if (!ev || ev->n == 0 || ev->n > PORTA_ACTIVITY_LEVELS_MAX) {
        return 0;
    }
    // Levels as numbers; each mask as hex, its bytes in wire order, two digits each.
    char levels[PORTA_ACTIVITY_LEVELS_MAX * 4 + 1];
    char masks[PORTA_ACTIVITY_LEVELS_MAX * (PORTA_ACTIVITY_MASK_BYTES * 2 + 3) + 1];
    size_t w = 0, m = 0;
    for (uint8_t i = 0; i < ev->n; ++i) {
        w += (size_t)snprintf(&levels[w], sizeof(levels) - w, i ? ",%u" : "%u", ev->level[i]);
        m += (size_t)snprintf(&masks[m], sizeof(masks) - m, i ? ",\"" : "\"");
        for (unsigned j = 0; j < PORTA_ACTIVITY_MASK_BYTES; ++j) {
            m += (size_t)snprintf(&masks[m], sizeof(masks) - m, "%02x", ev->mask[i][j]);
        }
        m += (size_t)snprintf(&masks[m], sizeof(masks) - m, "\"");
    }
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":8,"
                           "\"ch\":%u,\"md\":%u,\"si\":%" PRIu32 ",\"bm\":%u,\"b\":%u,\"lo\":%u,\"hi\":%u,"
                           "\"v\":[%s],\"m\":[%s]}",
                           seq, ev->epoch_secs, ev->channel, ev->mode, ev->slot_idx, ev->block_ms, ev->first,
                           ev->lo_hz, ev->hi_hz, levels, masks);
    return finish(out, cap, n);
}

size_t porta_event_json_undecoded(char *out, size_t cap, uint32_t seq,
                                  const porta_undecoded_event_t *ev)
{
    if (!ev) {
        return 0;
    }
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"t\":%" PRIu32 ",\"d\":9,"
                           "\"si\":%" PRIu32 ",\"sl\":%u,\"why\":%u}",
                           seq, ev->epoch_secs, ev->slot_idx, ev->slot_len_ds, ev->why);
    return finish(out, cap, n);
}

// GET /api/heard's rows: /api/events' decode shape, `s` the ring's seq, `t` 0 (the slot names the time). The
// station's own transmission says so with `tx`: 1 sent whole, 2 stopped, 3 not keyed.
size_t porta_event_json_heard_row(char *out, size_t cap, const porta_heard_row_t *r)
{
    char esc[PORTA_HEARD_TEXT_MAX * 6 + 1];
    if (!r) {
        return 0;
    }
    json_escape(r->text, esc, sizeof(esc));
    const int n = snprintf(out, cap,
                           "{\"s\":%" PRIu32 ",\"d\":1,\"x\":\"%s\",\"snr\":%d,\"hz\":%u,\"dt\":%.2f,\"cq\":%d,\"wk\":%u,"
                           "\"si\":%" PRIu32 ",\"sl\":%u,\"fq\":%" PRIu32 "}",
                           r->seq, esc, r->snr, (unsigned)r->offset_hz, r->dt_centis / 100.0,
                           (r->flags & PORTA_HEARD_CQ) ? 1 : 0, (unsigned)r->worked, r->slot_idx,
                           (unsigned)r->slot_len_ds, r->dial_hz);
    if (n > 0 && (size_t)n < cap && (r->flags & PORTA_HEARD_TX)) {
        // Written over the closing brace.
        const int tx = (r->flags & PORTA_HEARD_TX_NOT_KEYED) ? 3 : (r->flags & PORTA_HEARD_TX_STOPPED) ? 2 : 1;
        const int m = snprintf(out + n - 1, cap - (size_t)(n - 1), ",\"tx\":%d}", tx);
        return m > 0 ? finish(out, cap, n - 1 + m) : 0;
    }
    return finish(out, cap, n);
}

// A group: `hourly` with null for an hour with nothing heard.
size_t porta_event_json_heard_group(char *out, size_t cap, const porta_heard_group_t *g)
{
    char esc[PORTA_BAND_MAX * 6 + 1];
    if (!g) {
        return 0;
    }
    json_escape(g->band, esc, sizeof(esc));
    int n = snprintf(out, cap,
                     "{\"band\":\"%s\",\"sl\":%u,\"n\":%" PRIu32 ",\"first\":%" PRIu32 ",\"last\":%" PRIu32
                     ",\"now\":%d,\"median\":%d,\"best\":%d,\"hourly\":[",
                     esc, (unsigned)g->slot_len_ds, g->count, g->first_secs, g->last_secs, g->snr_now,
                     g->snr_median, g->snr_best);
    for (size_t i = 0; i < PORTA_HEARD_HOURS && n > 0 && (size_t)n < cap; ++i) {
        if (g->hourly[i] == PORTA_HEARD_NO_SNR) {
            n += snprintf(out + n, cap - (size_t)n, "%snull", i ? "," : "");
        } else {
            n += snprintf(out + n, cap - (size_t)n, "%s%d", i ? "," : "", g->hourly[i]);
        }
    }
    if (n > 0 && (size_t)n < cap) {
        n += snprintf(out + n, cap - (size_t)n, "]}");
    }
    return finish(out, cap, n);
}

// The summary's members, to follow the rows' array: `"total":…,"since":…,…` with no braces.
size_t porta_event_json_heard_summary(char *out, size_t cap, const porta_heard_summary_t *s)
{
    if (!s) {
        return 0;
    }
    const int n = snprintf(out, cap,
                           "\"total\":%" PRIu32 ",\"since\":%" PRIu32 ",\"hour_end\":%" PRIu32
                           ",\"wrapped\":%d,\"more_groups\":%d,\"more\":%d,\"lost\":%d",
                           s->count, s->since_secs, s->hour_end, (s->flags & PORTA_HEARD_WRAPPED) ? 1 : 0,
                           (s->flags & PORTA_HEARD_MORE_GROUPS) ? 1 : 0, (s->flags & PORTA_HEARD_MORE) ? 1 : 0,
                           (s->flags & PORTA_HEARD_LOST) ? 1 : 0);
    return finish(out, cap, n);
}
