#include "qmx_iq_channel.h"

#include "station.h"

double qmx_iq_channel_center_hz(int32_t dial_offset_hz)
{
    return kQmxIqDialCenterHz + (double)dial_offset_hz;
}

bool qmx_iq_channel_fits(int32_t dial_offset_hz)
{
    const double low = qmx_iq_channel_center_hz(dial_offset_hz) - kQmxIqChannelHalfHz;
    const double high = low + 2.0 * kQmxIqChannelHalfHz;
    return low >= -kQmxIqWindowEdgeHz && high <= kQmxIqWindowEdgeHz && (low >= 0.0 || high <= 0.0);
}

static bool dial_holds(int64_t dial_hz, const RxChannel* want, int n)
{
    for (int c = 0; c < n; ++c) {
        const int64_t offset = (int64_t)want[c].dial_hz - dial_hz;
        // The bounds first: channels on two bands are further apart than the offset's type holds.
        if (offset < -kQmxIqWindowEdgeHz * 2 || offset > kQmxIqWindowEdgeHz * 2 || !qmx_iq_channel_fits((int32_t)offset)) {
            return false;
        }
    }
    return true;
}

static bool standard_ft8_dial(const RxChannel& channel)
{
    const int band = station_band_of_khz(channel.dial_hz / 1000.0);
    return channel.mode == RxMode::FT8 && band >= 0 && channel.dial_hz == station_dial_hz(kStationFt8DefaultKhz[band]);
}

// The channel the dial sits on when it can: a standard FT8 one, else an FT8 one, else any, the lowest of its kind.
static int64_t preferred_dial(const RxChannel* want, int n)
{
    const auto rank = [](const RxChannel& c) { return standard_ft8_dial(c) ? 0 : c.mode == RxMode::FT8 ? 1 : 2; };
    int best = 0;
    for (int c = 1; c < n; ++c) {
        const int now = rank(want[c]), was = rank(want[best]);
        if (now < was || (now == was && want[c].dial_hz < want[best].dial_hz)) {
            best = c;
        }
    }
    return want[best].dial_hz;
}

// The radio's dial for these channels, or false when none holds them.
static bool dial_for(const RxChannel* want, int n, int64_t* out)
{
    const int64_t from = preferred_dial(want, n);
    if (dial_holds(from, want, n)) {
        *out = from;
        return true;
    }
    // The nearest dial that holds them has a channel at one of its limits: the window's two edges and the LO's two.
    const int64_t limits[] = {-6000, 12000, 15000, 33000};
    bool found = false;
    for (int c = 0; c < n; ++c) {
        for (const int64_t limit : limits) {
            const int64_t dial = (int64_t)want[c].dial_hz + limit;
            if (!dial_holds(dial, want, n)) {
                continue;
            }
            const int64_t move = dial > from ? dial - from : from - dial;
            const int64_t least = *out > from ? *out - from : from - *out;
            if (!found || move < least || (move == least && dial < *out)) {
                *out = dial;
                found = true;
            }
        }
    }
    return found;
}

void qmx_rx_place(const RxChannel* want, int n, RxPlacement* out)
{
    *out = RxPlacement{};
    if (n < 1 || n > RX_MAX_CHANNELS) {
        out->refusal = n < 1 ? "no channel to listen to" : "more channels than this build holds";
        out->refused = n < 1 ? 0 : RX_MAX_CHANNELS;
        return;
    }
    int64_t dial = 0;
    uint32_t low = want[0].dial_hz, high = want[0].dial_hz;
    for (int c = 0; c < n; ++c) {
        low = want[c].dial_hz < low ? want[c].dial_hz : low;
        high = want[c].dial_hz > high ? want[c].dial_hz : high;
        if (!dial_for(want, c + 1, &dial)) {
            // 39 kHz: the window's 42, less the 3 a channel's audio is wide.
            out->refusal = high - low > 39000 ? "a QMX hears channels up to 39 kHz apart"
                                              : "no QMX dial hears all these channels";
            out->refused = c;
            return;
        }
    }
    out->radio_dial_hz = (uint32_t)dial;
    for (int c = 0; c < n; ++c) {
        out->placed[c].stream = 0;
        out->placed[c].stream_hz = out->radio_dial_hz - (uint32_t)kQmxIqLoBelowDialHz;
        out->placed[c].center_hz = (int32_t)qmx_iq_channel_center_hz((int32_t)((int64_t)want[c].dial_hz - dial));
    }
    out->n = n;
}
