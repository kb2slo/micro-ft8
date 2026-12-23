#pragma once

// Listen's stream on its way to a page (docs/architecture/listen.md): the LISTEN payloads the main board sends,
// kept for the second or so a page takes to come back for them. A byte ring of records, each a length byte and
// that many bytes of payload, read by position: a count of every byte ever written, so a reader's place stays
// good however often the ring wraps, and one that fell behind is told so. Pure; the caller owns the memory and
// the locking. Host-tested by host_test_listen_ring.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *buf;
    size_t cap;
    uint32_t head;  // the position after the newest record
    uint32_t tail;  // the position of the oldest record still whole
} listen_ring_t;

// An empty ring over buf, cap a power of two (any other holds nothing). Positions go on from `from`, so a ring made again never hands a reader of the last
// one a place that looks good and is not.
void listen_ring_init(listen_ring_t *ring, uint8_t *buf, size_t cap, uint32_t from);

// Adds a record, dropping the oldest for room. One of no bytes, or longer than fits, is not added.
void listen_ring_push(listen_ring_t *ring, const uint8_t *payload, uint8_t len);

// Copies whole records, oldest first, from position `since` into out, as many as fit in cap, and says where
// the next read starts. A `since` the ring no longer holds, or never did, reads from the oldest record, with
// *lost set. Returns the bytes copied: 0 when the reader is up to date.
size_t listen_ring_read(const listen_ring_t *ring, uint32_t since, uint8_t *out, size_t cap, uint32_t *next,
                        bool *lost);

// One reply to a page, from the two rings the stream is kept in: `sound` holds the audio and the status, `rows`
// the waterfall. Kept apart so that a reader a second late still gets its audio whole: the rows are most of the
// stream's bytes, and in one ring they would push the audio out. The audio goes in first and the rows take the
// room it leaves, so a reader catching up hears before it sees.
//
// The reply: where to read each ring from next (two u32, little-endian, sound then rows), a flags byte, then the
// records. Returns its length, at most cap; 0 if cap has no room for the header.
#define LISTEN_REPLY_HEADER 9u
#define LISTEN_REPLY_LOST 0x01u       // the reader's place had left the sound ring: audio is missing
#define LISTEN_REPLY_ROWS_LOST 0x02u  // and the rows ring: the waterfall has a hole
size_t listen_reply(const listen_ring_t *sound, const listen_ring_t *rows, uint32_t since, uint32_t rows_since,
                    uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
