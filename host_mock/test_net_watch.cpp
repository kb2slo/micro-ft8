// net_watch: when the sidekick decides nothing it sends is leaving, and what it does
// (sidekick/main/net_watch.h; docs/architecture/sidekick.md, Tasks and cores).

#include <cstdio>

#include "net_watch.h"

static int g_fails = 0;
static void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_fails;
    }
}

// Steps `n` seconds of the same input; the first action that is not NONE, and at which second (1-based).
struct Got {
    net_watch_act_t act;
    int at;
};
static Got run(net_watch_t* w, net_watch_in_t in, int n)
{
    for (int i = 1; i <= n; ++i) {
        const net_watch_act_t a = net_watch_step(w, &in);
        if (a != NET_WATCH_NONE) {
            return {a, i};
        }
    }
    return {NET_WATCH_NONE, 0};
}

static const net_watch_in_t ANSWER = {true, true, false, true};
static const net_watch_in_t QUIET = {true, true, false, false};

int main()
{
    {
        net_watch_t w = {};
        const Got g = run(&w, QUIET, 3600);
        check(g.act == NET_WATCH_NONE, "a gateway that never answered is never acted on");
    }
    {
        net_watch_t w = {};
        run(&w, ANSWER, 1);
        Got g = run(&w, QUIET, NET_WATCH_REJOIN_S - 1);
        check(g.act == NET_WATCH_NONE, "quiet for less than the limit: nothing");
        g = run(&w, QUIET, 1);
        check(g.act == NET_WATCH_REJOIN, "quiet for the limit, having answered: rejoin");
        g = run(&w, QUIET, NET_WATCH_RESTART_S - 1);
        check(g.act == NET_WATCH_NONE, "after the rejoin, quiet for less than the limit: nothing");
        g = run(&w, QUIET, 1);
        check(g.act == NET_WATCH_RESTART, "still quiet after the rejoin: restart");
        g = run(&w, QUIET, 3600);
        check(g.act == NET_WATCH_NONE, "after a restart it asked for, nothing until the gateway answers again");
    }
    {
        net_watch_t w = {};
        run(&w, ANSWER, 1);
        run(&w, QUIET, NET_WATCH_REJOIN_S - 1);
        run(&w, ANSWER, 1);
        const Got g = run(&w, QUIET, NET_WATCH_REJOIN_S - 1);
        check(g.act == NET_WATCH_NONE, "an answer starts the count again");
    }
    {
        net_watch_t w = {};
        run(&w, ANSWER, 1);
        Got g = run(&w, QUIET, NET_WATCH_REJOIN_S);
        check(g.act == NET_WATCH_REJOIN, "rejoin");
        run(&w, QUIET, 5);
        run(&w, ANSWER, 1);
        g = run(&w, QUIET, NET_WATCH_REJOIN_S - 1);
        check(g.act == NET_WATCH_NONE, "an answer after the rejoin: no restart, and the count starts again");
        g = run(&w, QUIET, 1);
        check(g.act == NET_WATCH_REJOIN, "and the next quiet spell is a rejoin again, not a restart");
    }
    {
        // The link down, as when the access point goes: the join's own retries bring it back or fall back to
        // the sidekick's access point, and the watch stays out of it.
        net_watch_t w = {};
        run(&w, ANSWER, 1);
        net_watch_in_t down = QUIET;
        down.online = false;
        const Got g = run(&w, down, 3600);
        check(g.act == NET_WATCH_NONE, "a link that is down is not the watch's");
    }
    {
        // After the watch's own rejoin the link is down while it joins, and may stay down.
        net_watch_t w = {};
        run(&w, ANSWER, 1);
        run(&w, QUIET, NET_WATCH_REJOIN_S);
        net_watch_in_t down = QUIET;
        down.online = false;
        const Got g = run(&w, down, 3600);
        check(g.act == NET_WATCH_RESTART && g.at == NET_WATCH_RESTART_S,
              "a rejoin that does not complete ends in a restart at the limit");
    }
    {
        net_watch_t w = {};
        run(&w, ANSWER, 1);
        net_watch_in_t busy = QUIET;
        busy.busy = true;
        Got g = run(&w, busy, 3600);
        check(g.act == NET_WATCH_NONE, "nothing during a firmware update or its trial");
        g = run(&w, QUIET, NET_WATCH_REJOIN_S - 1);
        check(g.act == NET_WATCH_NONE, "and the count starts after it, not during");
        // The update begins between the rejoin and the restart.
        run(&w, QUIET, 1);
        g = run(&w, busy, 3600);
        check(g.act == NET_WATCH_NONE, "an update that begins after the rejoin is not restarted under");
    }
    {
        net_watch_t w = {};
        run(&w, ANSWER, 1);
        net_watch_in_t ap = QUIET;
        ap.station = false;
        ap.online = false;
        Got g = run(&w, ap, 3600);
        check(g.act == NET_WATCH_NONE, "nothing on the sidekick's own access point");
        g = run(&w, QUIET, 3600);
        check(g.act == NET_WATCH_NONE, "and a station again must hear the gateway before it is watched");
    }
    if (g_fails) {
        std::fprintf(stderr, "%d check(s) failed\n", g_fails);
        return 1;
    }
    std::printf("net_watch: ok\n");
    return 0;
}
