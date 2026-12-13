// net_watch.c -- see net_watch.h.
#include "net_watch.h"

static void forget_probes(net_watch_t *w)
{
    w->open = false;
    w->got = false;
    w->answered = 0;
    w->judged = 0;
}

static unsigned answered_count(const net_watch_t *w)
{
    unsigned n = 0;
    for (unsigned i = 0; i < w->judged; ++i) {
        n += (w->answered >> i) & 1u;
    }
    return n;
}

// A probe's answer counts for it until the next is sent.
static void note_probes(net_watch_t *w, const net_watch_in_t *in)
{
    if (in->probed) {
        if (w->open) {
            w->answered = (uint16_t)((w->answered << 1) | (w->got ? 1u : 0u));
            w->answered &= (uint16_t)((1u << NET_WATCH_WINDOW) - 1u);
            if (w->judged < NET_WATCH_WINDOW) {
                w->judged++;
            }
        }
        w->open = true;
        w->got = false;
    }
    if (in->replied && w->open) {
        w->got = true;
    }
}

net_watch_act_t net_watch_step(net_watch_t *w, const net_watch_in_t *in)
{
    if (!in->station) {
        *w = (net_watch_t){ 0 };
        return NET_WATCH_NONE;
    }
    if (w->since_s && ++w->since_s > NET_WATCH_AGAIN_S) {
        w->since_s = 0;
    }
    if (in->replied) {
        w->armed = true;
    }
    if (!w->armed || in->busy) {
        w->quiet_s = 0;
        w->rejoined = false;
        forget_probes(w);
        return NET_WATCH_NONE;
    }
    if (w->rejoined) {
        // Online or not: a join that cannot complete is as much the fault as one that completes and is deaf.
        if (in->replied) {
            w->rejoined = false;
            w->quiet_s = 0;
            forget_probes(w);
            return NET_WATCH_NONE;
        }
        if (++w->quiet_s >= NET_WATCH_RESTART_S) {
            *w = (net_watch_t){ 0 };
            return NET_WATCH_RESTART;
        }
        return NET_WATCH_NONE;
    }
    if (!in->online) {
        // A link that is down is the join's to bring back, and it says so itself.
        w->quiet_s = 0;
        forget_probes(w);
        return NET_WATCH_NONE;
    }
    note_probes(w, in);
    w->quiet_s = in->replied ? 0 : w->quiet_s + 1;

    const bool silent = w->quiet_s >= NET_WATCH_REJOIN_S;
    const bool few = w->judged >= NET_WATCH_WINDOW && answered_count(w) <= NET_WATCH_FEW;
    if (!silent && !few) {
        return NET_WATCH_NONE;
    }
    if (w->since_s) {
        // The rejoin did not cure it.
        if (in->uptime_s < NET_WATCH_SETTLE_S) {
            w->quiet_s = 0;
            forget_probes(w);
            return NET_WATCH_NONE;
        }
        *w = (net_watch_t){ 0 };
        return NET_WATCH_RESTART;
    }
    w->rejoined = silent;  // silence is followed to the restart; a few answers are judged again afterwards
    w->quiet_s = 0;
    w->since_s = 1;
    forget_probes(w);
    return NET_WATCH_REJOIN;
}
