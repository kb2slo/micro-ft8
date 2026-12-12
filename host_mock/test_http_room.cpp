// http_room: which connection the sidekick's web server closes to make room for a new one
// (sidekick/main/http_room.h; docs/architecture/sidekick.md, Tasks and cores).

#include <cstdio>

#include "http_room.h"

static int g_fails = 0;
static void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_fails;
    }
}

// The index picked, or -1 for none.
static long pick(const http_room_conn_t* c, size_t n, uint32_t now_ms)
{
    bool found = false;
    const size_t i = http_room_pick(c, n, now_ms, HTTP_ROOM_IDLE_MS, &found);
    return found ? (long)i : -1;
}

int main()
{
    // Two pages' connections at 10 s: polled a moment ago, one answering, and one of a new page that was just
    // answered, as when esp_http_server's own purge closed the new page's.
    {
        const http_room_conn_t c[] = {
            {false, 9600}, {false, 9300}, {true, 1000}, {false, 9900}, {false, 9000},
        };
        check(pick(c, 5, 10000) == -1, "none quiet for 2 s: nothing is closed, the new connection waits");
    }
    {
        const http_room_conn_t c[] = {
            {false, 9600}, {false, 6500}, {false, 7900}, {false, 4000}, {false, 9990},
        };
        check(pick(c, 5, 10000) == 3, "the one quiet longest is closed");
    }
    {
        const http_room_conn_t c[] = {
            {true, 0}, {false, 9000}, {true, 100},
        };
        check(pick(c, 3, 10000) == -1, "a connection being answered is never closed, however long ago it began");
    }
    {
        const http_room_conn_t c[] = {
            {false, 8000}, {false, 9000},
        };
        check(pick(c, 2, 10000) == 0, "quiet exactly the limit counts");
        check(pick(c, 2, 9999) == -1, "a millisecond short does not");
    }
    {
        // The millisecond clock wrapped between the last activity and now.
        const http_room_conn_t c[] = {
            {false, 0xFFFFF000u}, {false, 500},
        };
        check(pick(c, 2, 3000) == 0, "quiet across the clock's wrap counts forward");
    }
    check(pick(nullptr, 0, 10000) == -1, "no connections, nothing to close");

    if (g_fails) {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("http_room: all checks passed\n");
    return 0;
}
