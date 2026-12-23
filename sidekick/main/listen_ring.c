#include "listen_ring.h"

void listen_ring_init(listen_ring_t *ring, uint8_t *buf, size_t cap, uint32_t from)
{
    // A power of two, so a position's place in buf is the same after the count wraps at 2^32.
    ring->buf = cap != 0 && (cap & (cap - 1u)) == 0 ? buf : NULL;
    ring->cap = cap;
    ring->head = from;
    ring->tail = from;
}

static uint8_t byte_at(const listen_ring_t *ring, uint32_t pos)
{
    return ring->buf[pos % ring->cap];
}

void listen_ring_push(listen_ring_t *ring, const uint8_t *payload, uint8_t len)
{
    const size_t need = (size_t)len + 1u;
    if (!ring->buf || !payload || len == 0 || need > ring->cap) {
        return;
    }
    // The oldest records go until this one fits. Positions wrap at 2^32 and are only ever subtracted.
    while (ring->cap - (size_t)(ring->head - ring->tail) < need) {
        ring->tail += (uint32_t)byte_at(ring, ring->tail) + 1u;
    }
    ring->buf[ring->head % ring->cap] = len;
    for (size_t i = 0; i < len; ++i) {
        ring->buf[(ring->head + 1u + i) % ring->cap] = payload[i];
    }
    ring->head += (uint32_t)need;
}

size_t listen_ring_read(const listen_ring_t *ring, uint32_t since, uint8_t *out, size_t cap, uint32_t *next,
                        bool *lost)
{
    const uint32_t held = ring->head - ring->tail;
    // In the ring: no further behind the head than the tail is. A place inside it is a record's start, since a
    // reader only ever holds a place a read gave it.
    const bool known = (uint32_t)(ring->head - since) <= held;
    uint32_t at = known ? since : ring->tail;
    size_t n = 0;
    if (lost) {
        *lost = !known;
    }
    while (ring->buf && at != ring->head) {
        const size_t record = (size_t)byte_at(ring, at) + 1u;
        if (n + record > cap) {
            break;
        }
        for (size_t i = 0; i < record; ++i) {
            out[n++] = byte_at(ring, at + (uint32_t)i);
        }
        at += (uint32_t)record;
    }
    if (next) {
        *next = at;
    }
    return n;
}

static void put_u32(uint8_t *out, uint32_t v)
{
    out[0] = (uint8_t)(v & 0xFFu);
    out[1] = (uint8_t)((v >> 8) & 0xFFu);
    out[2] = (uint8_t)((v >> 16) & 0xFFu);
    out[3] = (uint8_t)((v >> 24) & 0xFFu);
}

size_t listen_reply(const listen_ring_t *sound, const listen_ring_t *rows, uint32_t since, uint32_t rows_since,
                    uint8_t *out, size_t cap)
{
    if (cap < LISTEN_REPLY_HEADER) {
        return 0;
    }
    uint32_t next = 0, rows_next = 0;
    bool lost = false, rows_lost = false;
    size_t n = LISTEN_REPLY_HEADER;
    n += listen_ring_read(sound, since, out + n, cap - n, &next, &lost);
    n += listen_ring_read(rows, rows_since, out + n, cap - n, &rows_next, &rows_lost);
    put_u32(out, next);
    put_u32(out + 4, rows_next);
    out[8] = (uint8_t)((lost ? LISTEN_REPLY_LOST : 0u) | (rows_lost ? LISTEN_REPLY_ROWS_LOST : 0u));
    return n;
}
