// net_watch: when the sidekick decides nothing it sends is leaving, and what it does
// (sidekick/main/net_watch.h; docs/architecture/sidekick.md, Tasks and cores).

#include <cstdio>
#include <functional>

#include "net_watch.h"

static int g_fails = 0;
static void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_fails;
    }
}

// A sidekick's seconds: a probe every 5 s while joined, its answer, if one comes, a second later.
struct Sim {
    net_watch_t w = {};
    uint32_t up = 0;       // uptime, s
    long probes = 0;       // sent so far
    bool station = true;
    bool online = true;
    bool busy = false;
    bool pending = false;  // an answer is on its way
};
struct Got {
    net_watch_act_t act;
    int at;  // seconds into the run, 1-based; 0 for none
};
// Runs `n` seconds; `answers(i)` says whether the i-th probe of the sim is answered. Stops at the first act.
static Got run(Sim& s, int n, const std::function<bool(long)>& answers)
{
    for (int i = 1; i <= n; ++i) {
        net_watch_in_t in = {};
        in.station = s.station;
        in.online = s.online;
        in.busy = s.busy;
        in.uptime_s = s.up;
        in.replied = s.pending;
        s.pending = false;
        if (s.station && s.online && s.up % 5 == 0) {
            in.probed = true;
            s.pending = answers(s.probes++);
        }
        s.up++;
        const net_watch_act_t a = net_watch_step(&s.w, &in);
        if (a != NET_WATCH_NONE) {
            return {a, i};
        }
    }
    return {NET_WATCH_NONE, 0};
}
static bool all(long) { return true; }
static bool none(long) { return false; }

int main()
{
    {
        Sim s;
        check(run(s, 3600, none).act == NET_WATCH_NONE, "a gateway that never answered is never acted on");
    }
    {
        Sim s;
        run(s, 20, all);
        Got g = run(s, 60, none);
        check(g.act == NET_WATCH_REJOIN && g.at >= NET_WATCH_REJOIN_S - 5 && g.at <= NET_WATCH_REJOIN_S,
              "every probe unanswered, having been answered: a rejoin 30 s after the last answer");
        g = run(s, 60, none);
        check(g.act == NET_WATCH_RESTART && g.at == NET_WATCH_RESTART_S, "still nothing after the rejoin: restart");
        check(run(s, 3600, none).act == NET_WATCH_NONE,
              "after a restart it asked for, nothing until the gateway answers again");
    }
    {
        Sim s;
        run(s, 20, all);
        run(s, NET_WATCH_REJOIN_S - 6, none);
        run(s, 10, all);
        check(run(s, NET_WATCH_REJOIN_S - 6, none).act == NET_WATCH_NONE, "an answer starts the silence again");
    }
    {
        // The rejoin cures it.
        Sim s;
        s.up = 7200;
        run(s, 20, all);
        check(run(s, 60, none).act == NET_WATCH_REJOIN, "rejoin");
        check(run(s, 3600, all).act == NET_WATCH_NONE, "answers after the rejoin: no restart");
        check(run(s, 120, none).act == NET_WATCH_REJOIN, "and the next silence, long after, is a rejoin again");
        run(s, 20, all);
        const Got g = run(s, 120, none);
        check(g.act == NET_WATCH_RESTART && g.at <= NET_WATCH_REJOIN_S,
              "silence again within five minutes of a rejoin: a restart, with no second rejoin");
    }
    {
        // The fault of 2026-12-13: one probe in eight answered, for as long as it was watched.
        Sim s;
        s.up = 7200;
        run(s, 600, all);
        auto eighth = [](long i) { return i % 8 == 0; };
        Got g = run(s, 600, eighth);
        check(g.act == NET_WATCH_REJOIN && g.at <= 90, "one answer in eight: a rejoin within a minute and a half");
        g = run(s, 600, eighth);
        check(g.act == NET_WATCH_RESTART && g.at <= NET_WATCH_AGAIN_S,
              "and a restart when the rejoin has not cured it");
    }
    {
        // The same in the first half hour up: rejoins, spaced out, and never a restart.
        Sim s;
        run(s, 60, all);
        auto eighth = [](long i) { return i % 8 == 0; };
        int rejoins = 0;
        bool restarted = false;
        for (;;) {
            const Got g = run(s, (int)(NET_WATCH_SETTLE_S - 1 - s.up), eighth);
            if (g.act == NET_WATCH_NONE) {
                break;
            }
            restarted = restarted || g.act == NET_WATCH_RESTART;
            rejoins += g.act == NET_WATCH_REJOIN;
        }
        check(!restarted, "a few-answered link in the first half hour is not restarted");
        check(rejoins >= 1 && rejoins <= NET_WATCH_SETTLE_S / NET_WATCH_AGAIN_S + 1,
              "it is rejoined, and no more than once each five minutes");
    }
    {
        // Links that are only bad.
        Sim s;
        s.up = 7200;
        run(s, 60, all);
        check(run(s, 86400, [](long i) { return i % 3 != 0; }).act == NET_WATCH_NONE,
              "one probe in three lost for a day: nothing");
        check(run(s, 86400, [](long i) { return i % 2 == 0; }).act == NET_WATCH_NONE,
              "every other probe lost for a day: nothing");
        check(run(s, 86400, [](long i) { return i % 4 == 0; }).act == NET_WATCH_NONE,
              "one in four answered for a day: nothing, three of twelve being more than a few");
    }
    {
        // The link down, as when the access point goes: the join's own retries bring it back or fall back to
        // the sidekick's access point, and the watch stays out of it.
        Sim s;
        run(s, 20, all);
        s.online = false;
        check(run(s, 3600, none).act == NET_WATCH_NONE, "a link that is down is not the watch's");
    }
    {
        // After the watch's own rejoin the link is down while it joins, and may stay down.
        Sim s;
        run(s, 20, all);
        check(run(s, 60, none).act == NET_WATCH_REJOIN, "rejoin");
        s.online = false;
        const Got g = run(s, 3600, none);
        check(g.act == NET_WATCH_RESTART && g.at == NET_WATCH_RESTART_S,
              "a rejoin that does not complete ends in a restart at the limit");
    }
    {
        Sim s;
        s.up = 7200;
        run(s, 20, all);
        s.busy = true;
        check(run(s, 3600, none).act == NET_WATCH_NONE, "nothing during a firmware update or its trial");
        s.busy = false;
        check(run(s, NET_WATCH_REJOIN_S - 6, none).act == NET_WATCH_NONE, "and the count starts after it, not during");
        check(run(s, 30, none).act == NET_WATCH_REJOIN, "rejoin");
        s.busy = true;
        check(run(s, 3600, none).act == NET_WATCH_NONE, "an update that begins after the rejoin is not restarted under");
    }
    {
        Sim s;
        run(s, 20, all);
        s.station = false;
        s.online = false;
        check(run(s, 3600, none).act == NET_WATCH_NONE, "nothing on the sidekick's own access point");
        s.station = true;
        s.online = true;
        check(run(s, 3600, none).act == NET_WATCH_NONE, "and a station again must hear the gateway before it is watched");
    }
    if (g_fails) {
        std::fprintf(stderr, "%d check(s) failed\n", g_fails);
        return 1;
    }
    std::printf("net_watch: ok\n");
    return 0;
}
