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
    check(run(&m, 3 * WIFI_MOVE_CHECK_S, true, -87) == 3, "and once an interval after that");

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
