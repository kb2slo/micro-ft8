// The sidekick's ring of Listen's stream (sidekick/main/listen_ring.h): records come back whole and in order from
// the place a reader holds, a reader that fell behind starts at the oldest and is told, and positions survive the
// ring's wrap and the counter's.

#include <cstdio>
#include <cstring>
#include <vector>

#include "listen_ring.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// Record k: its length cycles 1..40, each byte the record's number.
static void push(listen_ring_t* r, unsigned k)
{
    uint8_t p[40];
    const uint8_t len = (uint8_t)(1 + k % 40);
    memset(p, (int)(k & 0xFF), len);
    listen_ring_push(r, p, len);
}

// Reads everything from `since`, checking each record is whole; returns the numbers (low bytes) read.
static std::vector<int> read_all(const listen_ring_t* r, uint32_t since, uint32_t* next, bool* lost, size_t chunk = 64)
{
    std::vector<int> seen;
    std::vector<uint8_t> out(chunk);
    bool first = true;
    while (true) {
        bool l = false;
        const size_t n = listen_ring_read(r, since, out.data(), out.size(), &since, &l);
        if (first && lost) {
            *lost = l;
        }
        expect(first || !l, "only the first read of a run can be behind");
        first = false;
        if (n == 0) {
            break;
        }
        for (size_t at = 0; at < n;) {
            const size_t len = out[at];
            expect(len >= 1 && at + 1 + len <= n, "a record is whole");
            bool same = true;
            for (size_t i = 1; i <= len; ++i) {
                same = same && out[at + i] == out[at + 1];
            }
            expect(same, "its bytes are its own");
            seen.push_back(out[at + 1]);
            at += 1 + len;
        }
    }
    if (next) {
        *next = since;
    }
    return seen;
}

static void test_from(uint32_t start)
{
    uint8_t buf[256];
    listen_ring_t r;
    listen_ring_init(&r, buf, sizeof buf, start);
    uint32_t next = 0;
    bool lost = true;
    uint8_t out[64];
    expect(listen_ring_read(&r, start, out, sizeof out, &next, &lost) == 0 && next == start && !lost, "an empty ring, up to date");
    expect(listen_ring_read(&r, start + 12345u, out, sizeof out, &next, &lost) == 0 && next == start && lost,
           "a place it never held is behind, and comes back as the start");

    for (unsigned k = 0; k < 5; ++k) {
        push(&r, k);
    }
    std::vector<int> seen = read_all(&r, start, &next, &lost);
    expect(!lost && seen.size() == 5 && seen[0] == 0 && seen[4] == 4, "five records from the start, in order");
    expect(next == r.head, "and the reader is at the head");
    expect(read_all(&r, next, &next, &lost).empty() && !lost, "nothing more");
    push(&r, 5);
    seen = read_all(&r, next, &next, &lost);
    expect(!lost && seen.size() == 1 && seen[0] == 5, "then the one added since");

    // Many times round: a reader that keeps up never loses one, in chunks that hold a single record or several.
    uint32_t keep = next;
    int want = 6;
    bool whole = true, never_lost = true;
    for (unsigned k = 6; k < 3000; ++k) {
        push(&r, k);
        if (k % 3 == 0) {
            seen = read_all(&r, keep, &keep, &lost, k % 2 ? 41 : 200);
            never_lost = never_lost && !lost;
            for (int v : seen) {
                whole = whole && v == (want & 0xFF);
                ++want;
            }
        }
    }
    expect(never_lost, "a reader that keeps up is never behind");
    expect(whole && want >= 2998, "and reads every record once, in order");

    // One that does not: it starts at the oldest whole record, which is recent, and is told.
    seen = read_all(&r, next, nullptr, &lost);
    expect(lost, "a reader the ring has lapped is told");
    expect(!seen.empty() && seen.back() == (2999 & 0xFF), "and reads up to the newest");
    expect(seen.size() >= 5 && seen.size() <= 256 / 2, "from the oldest the ring still holds");
    for (size_t i = 1; i < seen.size(); ++i) {
        expect(seen[i] == ((seen[i - 1] + 1) & 0xFF), "in order");
    }
    // A chunk too small for the next record reads nothing and stays put.
    uint8_t tiny[1];
    expect(listen_ring_read(&r, r.tail, tiny, sizeof tiny, &next, &lost) == 0 && next == r.tail, "no room, no move");
    // What cannot be a record is not added.
    const uint32_t head = r.head;
    listen_ring_push(&r, buf, 0);
    expect(r.head == head, "an empty record is not added");
    uint8_t small_buf[8];
    listen_ring_t small;
    listen_ring_init(&small, small_buf, sizeof small_buf, 0);
    uint8_t big[20] = {0};
    listen_ring_push(&small, big, 20);
    expect(small.head == 0, "nor one longer than the ring");
    listen_ring_t odd;
    uint8_t odd_buf[300];
    listen_ring_init(&odd, odd_buf, sizeof odd_buf, 0);
    listen_ring_push(&odd, big, 7);
    expect(odd.head == 0, "nor anything, in a ring whose size is not a power of two");
    listen_ring_push(&small, big, 7);
    listen_ring_push(&small, big, 7);
    expect(small.head == 16 && small.tail == 8, "a record that fills the ring takes the last one's place");
}

// One reply from the two rings: the audio first, the rows in the room it leaves, each ring's place and loss its own.
static void test_reply()
{
    uint8_t sound_buf[256], rows_buf[64], out[80];
    listen_ring_t sound, rows;
    listen_ring_init(&sound, sound_buf, sizeof sound_buf, 1000);
    listen_ring_init(&rows, rows_buf, sizeof rows_buf, 50);
    const auto u32 = [&](size_t at) {
        return (uint32_t)out[at] | (uint32_t)out[at + 1] << 8 | (uint32_t)out[at + 2] << 16 | (uint32_t)out[at + 3] << 24;
    };
    expect(listen_reply(&sound, &rows, 1000, 50, out, 8) == 0, "no room for the header, no reply");
    expect(listen_reply(&sound, &rows, 1000, 50, out, sizeof out) == LISTEN_REPLY_HEADER && u32(0) == 1000 && u32(4) == 50 &&
               out[8] == 0,
           "nothing new: the header alone, both places as they were");
    uint8_t a[20], r[30];
    memset(a, 0xA0, sizeof a);
    memset(r, 0xB0, sizeof r);
    listen_ring_push(&sound, a, sizeof a);
    listen_ring_push(&rows, r, sizeof r);
    size_t n = listen_reply(&sound, &rows, 1000, 50, out, sizeof out);
    expect(n == 9 + 21 + 31 && out[9] == 20 && out[10] == 0xA0 && out[30] == 30 && out[31] == 0xB0,
           "a record of each: the audio's first, then the row's");
    expect(u32(0) == 1021 && u32(4) == 81 && out[8] == 0, "and each ring's next place");
    // Audio that fills the reply leaves the rows where they were, for the next one.
    listen_ring_push(&sound, a, sizeof a);
    listen_ring_push(&sound, a, sizeof a);
    listen_ring_push(&sound, a, sizeof a);
    n = listen_reply(&sound, &rows, 1000, 50, out, sizeof out);
    expect(n == 9 + 3 * 21 && u32(0) == 1063 && u32(4) == 50 && out[8] == 0, "audio first: no room left, the rows wait");
    n = listen_reply(&sound, &rows, 1063, 50, out, sizeof out);
    expect(n == 9 + 21 + 31 && u32(0) == 1084 && u32(4) == 81, "and come with the next");
    // The rows' ring laps and the sound's does not: only the rows are lost.
    listen_ring_push(&rows, r, sizeof r);
    listen_ring_push(&rows, r, sizeof r);
    listen_ring_push(&rows, r, sizeof r);
    n = listen_reply(&sound, &rows, 1084, 50, out, sizeof out);
    expect(out[8] == LISTEN_REPLY_ROWS_LOST && u32(0) == 1084 && n == 9 + 2 * 31, "a lapped rows ring is the rows' loss alone");
    for (int i = 0; i < 20; ++i) {
        listen_ring_push(&sound, a, sizeof a);
    }
    n = listen_reply(&sound, &rows, 1084, u32(4), out, sizeof out);
    expect(out[8] == LISTEN_REPLY_LOST && n == 9 + 3 * 21, "and a lapped sound ring the audio's");
}

int main()
{
    test_reply();
    test_from(0);
    test_from(0xFFFFFF00u);  // the counter wraps part-way through
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("listen_ring: all passed\n");
    return 0;
}
