// Host test: when a sidekick on a weak access point looks for a stronger one, and what counts as stronger
// (sidekick/main/wifi_move.h; docs/architecture/sidekick.md (The access point)).

#include "wifi_move.h"

#include <cstdio>

static int g_fail = 0;

static void check(bool ok, const char *what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_fail++;
    }
}

// Ticks n seconds at one signal; how many of them said to look.
static int run(wifi_move_t *m, int n, bool joined, int rssi)
{
    int looks = 0;
    for (int i = 0; i < n; ++i) {
        looks += wifi_move_tick(m, joined, rssi) ? 1 : 0;
    }
    return looks;
}

int main()
{
    // A good link never looks: the near node at -68 dBm, for a day.
    wifi_move_t m = {0};
    check(run(&m, 86400, true, -68) == 0, "a usable signal never scans");
    check(run(&m, 86400, true, WIFI_MOVE_WEAK_DBM) == 0, "nor one exactly at the threshold");

    // A weak link looks once every WIFI_MOVE_CHECK_S seconds, not before.
    m = {0};
    check(run(&m, WIFI_MOVE_CHECK_S - 1, true, -87) == 0, "not before the interval is up");
    check(run(&m, 1, true, -87) == 1, "then once");
    // A look that leaves the link weak doubles the wait before the next: a stronger node that answers no join
    // would otherwise take the sidekick off its network every interval for good.
    check(run(&m, 2 * WIFI_MOVE_CHECK_S - 1, true, -87) == 0, "the second waits twice as long");
    check(run(&m, 1, true, -87) == 1, "and then looks");
    check(run(&m, 4 * WIFI_MOVE_CHECK_S, true, -87) == 1, "the third four times");
    m = {0};
    check(run(&m, 86400, true, -87) == 7, "seven looks in a day on a link that stays weak, not 144");
    check(wifi_move_wait_s(WIFI_MOVE_DOUBLINGS) == wifi_move_wait_s(WIFI_MOVE_DOUBLINGS + 3) &&
          wifi_move_wait_s(WIFI_MOVE_DOUBLINGS) == (uint32_t)WIFI_MOVE_CHECK_S * 64, "the wait stops doubling at 64 intervals");
    // The move itself is a loss of the network: it clears the seconds, and not the looks.
    m = {0};
    check(run(&m, WIFI_MOVE_CHECK_S, true, -87) == 1, "a look");
    run(&m, 5, false, 0);
    check(run(&m, 2 * WIFI_MOVE_CHECK_S - 1, true, -87) == 0 && run(&m, 1, true, -87) == 1, "back on the far node: the next still waits twice as long");
    // A link usable for an interval on end is no longer the weak one: the next look comes as soon as the first.
    run(&m, WIFI_MOVE_CHECK_S, true, -60);
    check(run(&m, WIFI_MOVE_CHECK_S - 1, true, -87) == 0 && run(&m, 1, true, -87) == 1, "after an interval at a usable signal the wait is the first one again");

    // A signal that wanders across the threshold still gets its look: usable seconds do not count, nor clear.
    m = {0};
    int looks = 0;
    for (int i = 0; i < 2 * WIFI_MOVE_CHECK_S; ++i) {
        looks += wifi_move_tick(&m, true, i % 2 ? -79 : -82) ? 1 : 0;
    }
    check(looks == 1, "weak half the time: one look in twice the interval");

    // Losing the network starts over, and nothing looks while not joined (AP mode, a rejoin under way).
    m = {0};
    run(&m, WIFI_MOVE_CHECK_S - 1, true, -87);
    check(run(&m, 1, false, 0) == 0, "not joined: no look");
    check(run(&m, WIFI_MOVE_CHECK_S - 1, true, -87) == 0, "and the count started over");
    check(run(&m, 86400, false, -90) == 0, "never while not joined");

    // Worth moving for: WIFI_MOVE_GAIN_DB stronger, as the near node was (-87 against -67).
    check(wifi_move_better(-87, -67), "20 dB stronger is worth a move");
    check(wifi_move_better(-87, -87 + WIFI_MOVE_GAIN_DB), "so is exactly the gain");
    check(!wifi_move_better(-87, -87 + WIFI_MOVE_GAIN_DB - 1), "a dB short is not");
    check(!wifi_move_better(-87, -88), "two far nodes a dB apart: stay");

    if (g_fail == 0) {
        std::printf("host_test_wifi_move: ok\n");
    }
    return g_fail ? 1 : 0;
}
