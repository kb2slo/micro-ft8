#pragma once

#include <cstdint>
#include <cstdio>

#include "channel_limits.h"
#include "decode_types.h"
#include "rx_placement.h"

// The station's channels, and whether the radio is on them (docs/architecture/autoseq.md, The queue). Header
// only, so host_mock tests the rule the main board runs.

// What a band's channels ask of the radio (docs/architecture/decode.md, Channels): the dial it is set to, and the
// channels heard there, FT8's first, each at its own dial.
struct StationPlan {
    uint32_t radio_dial_hz = 0;  // the source's to choose (rx_placement.h); it may be no channel's
    int n = 0;
    RxChannel channels[RX_MAX_CHANNELS];
};
inline bool operator==(const StationPlan& a, const StationPlan& b) {
    if (a.radio_dial_hz != b.radio_dial_hz || a.n != b.n) return false;
    for (int i = 0; i < a.n; ++i) {
        if (a.channels[i] != b.channels[i]) return false;
    }
    return true;
}

// The plan for a band listened to on the `n` channels at `want`, FT8's before FT4's, as the radio's source places
// them (rx_source.h, place()). Channels it cannot place together, a choice made before the radio changed, are those
// ahead of the first it refuses: CONFIG refuses to store them for the radio in use. No more than RX_MAX_CHANNELS;
// none without a dial.
inline StationPlan station_plan(const RxChannel* want, int n, void (*place)(const RxChannel*, int, RxPlacement*)) {
    StationPlan p;
    if (n < 1 || want[0].dial_hz == 0 || !place) return p;
    int keep = n > RX_MAX_CHANNELS ? RX_MAX_CHANNELS : n;
    RxPlacement at;
    place(want, keep, &at);
    if (at.refusal && at.refused > 0) {
        keep = at.refused;
        place(want, keep, &at);
    }
    if (at.refusal) return p;
    p.radio_dial_hz = at.radio_dial_hz;
    while (p.n < keep) {
        p.channels[p.n] = want[p.n];
        ++p.n;
    }
    return p;
}

// Which of the radio's band's `n` channels is the station's (docs/architecture/decode.md, Channels), by place: the one
// that steps the clock. FT8 on the band's standard dial, where the most stations are, else the first. `standard` is
// station_standard_ft8_dial().
inline int station_lead_channel(const RxChannel* channels, int n, bool (*standard)(uint32_t dial_hz)) {
    for (int i = 0; i < n; ++i) {
        if (channels[i].mode == RxMode::FT8 && standard(channels[i].dial_hz)) return i;
    }
    return 0;
}

// What the main board knows when it asks: the band's plan, and the dial the radio last reported (dial_history).
struct StationDials {
    StationPlan plan;
    uint32_t reported_dial_hz = 0;
};

// The radio is on the station's dial: it reports the dial the main board set. A dial moved by hand, or one the
// radio refused, belongs to no channel, so nothing is listened to and nothing transmits until it is back.
inline bool station_on_dial(const StationDials& d) {
    return d.plan.radio_dial_hz != 0 && d.reported_dial_hz == d.plan.radio_dial_hz;
}

// The station's first channel in `mode`, if it listens to one on the radio's band; none while the radio is off the
// station's dial.
inline bool station_channel(const StationDials& d, RxMode mode, RxChannel* out) {
    if (!station_on_dial(d)) return false;
    for (int i = 0; i < d.plan.n; ++i) {
        if (d.plan.channels[i].mode == mode) {
            if (out) *out = d.plan.channels[i];
            return true;
        }
    }
    return false;
}

// Whether the station listens to `channel` now: one of the `n` channels the radio's receive side carries (`rx`,
// the operating band's and, on a radio with a receiver to spare, another band's), while the radio is on the
// station's dial. A queue entry on any other has nothing to transmit on; one on any of these is replied to where
// it was heard, on whichever band.
inline bool station_listens(const StationDials& d, const RxChannel* rx, int n, RxChannel channel) {
    if (!station_on_dial(d)) return false;
    for (int i = 0; i < n; ++i) {
        if (rx[i] == channel) return true;
    }
    return false;
}

// How far a transmission on `channel` sits from the dial the radio is set to, for tx_plan() (tx_timing.h): FT4
// beside FT8 by the band's FT4 offset, a channel on another band by the whole distance, which no tone reaches,
// so the transmission is on the channel's own dial. An unknown dial is no distance.
inline int32_t station_tx_dial_offset_hz(RxChannel channel, uint32_t radio_dial_hz) {
    if (channel.dial_hz == 0 || radio_dial_hz == 0) return 0;
    return (int32_t)((int64_t)channel.dial_hz - (int64_t)radio_dial_hz);
}

// The reason nothing may transmit while the radio is off the station's dial, or nullptr while it is on it. "Radio's
// dial was moved off 14.074 MHz": the dial in MHz with its trailing zeros dropped, which may be no channel's.
inline const char* station_off_dial_refusal(const StationDials& d, char* buf, size_t cap) {
    const uint32_t hz = d.plan.radio_dial_hz;
    if (hz == 0 || station_on_dial(d)) return nullptr;
    char mhz[16];
    snprintf(mhz, sizeof mhz, "%u.%06u", (unsigned)(hz / 1000000), (unsigned)(hz % 1000000));
    size_t n = 0;
    while (mhz[n]) ++n;
    while (n > 0 && mhz[n - 1] == '0') mhz[--n] = '\0';
    if (n > 0 && mhz[n - 1] == '.') mhz[--n] = '\0';
    snprintf(buf, cap, "Radio's dial was moved off %s MHz", mhz);
    return buf;
}
