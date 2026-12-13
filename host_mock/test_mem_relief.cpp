// mem_relief: which connections the sidekick resets when an allocation fails, and when it says so
// (sidekick/main/mem_relief.h; docs/architecture/sidekick.md, Tasks and cores).

#include <cstdio>

#include "mem_relief.h"

static int g_fails = 0;
static void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_fails;
    }
}

static bool sheds(bool closing, bool owned, bool has_data, uint8_t retries)
{
    const mem_relief_conn_t c = {closing, owned, has_data, retries};
    return mem_relief_sheds(&c);
}

int main()
{
    // The 2026-12-12 wedge: closed connections holding replies nobody could be sent, retransmitting for minutes.
    check(sheds(true, false, true, 5), "closed, holding bytes, retransmitting: reset");
    check(sheds(true, false, true, 1), "one retransmission is enough");
    // A reply whose last bytes are on their way to a client that is answering: resetting it is the failed
    // script a page load must not get.
    check(!sheds(true, false, true, 0), "closed with bytes in flight and no retransmission yet: left");
    check(!sheds(true, false, false, 9), "closed and holding nothing (FIN_WAIT_2): left");
    // An open connection is its socket's: the server or a sender may be using it this moment.
    check(!sheds(false, true, true, 9), "established and owned: left to its send deadline");
    check(!sheds(true, true, true, 9), "half closed but a socket still holds it: left");
    check(!sheds(false, false, true, 9), "not closing: left");

    // Sampling the count of failed allocations, once a second.
    {
        mem_relief_t m = {};
        bool began = true;
        check(mem_relief_sample(&m, 0, &began) == 0 && !began, "no failure: nothing to do");
        check(mem_relief_sample(&m, 3, &began) == 3 && began, "the first failures begin an episode");
        check(mem_relief_sample(&m, 3, &began) == 0 && !began, "none new: nothing shed");
        check(mem_relief_sample(&m, 7, &began) == 4 && !began, "more, a second later: shed again, same episode");
        for (unsigned i = 0; i < MEM_RELIEF_QUIET_SAMPLES - 1; ++i) {
            mem_relief_sample(&m, 7, &began);
        }
        check(mem_relief_sample(&m, 8, &began) == 1 && !began, "a failure before the quiet has lasted: same episode");
        for (unsigned i = 0; i < MEM_RELIEF_QUIET_SAMPLES; ++i) {
            mem_relief_sample(&m, 8, &began);
        }
        check(mem_relief_sample(&m, 9, &began) == 1 && began, "after the quiet, a failure begins a new episode");
    }
    {
        // Failures before the first sample, at boot, are reported too.
        mem_relief_t m = {};
        bool began = false;
        check(mem_relief_sample(&m, 2, &began) == 2 && began, "failures before the first sample begin an episode");
    }
    {
        // The count wraps at 2^32.
        mem_relief_t m = {};
        bool began = false;
        mem_relief_sample(&m, 0xFFFFFFFEu, &began);
        for (unsigned i = 0; i < MEM_RELIEF_QUIET_SAMPLES; ++i) {
            mem_relief_sample(&m, 0xFFFFFFFEu, &began);
        }
        check(mem_relief_sample(&m, 1, &began) == 3 && began, "a count that wrapped still gives the new failures");
    }

    if (g_fails) {
        std::fprintf(stderr, "%d check(s) failed\n", g_fails);
        return 1;
    }
    std::printf("mem_relief: all checks passed\n");
    return 0;
}
