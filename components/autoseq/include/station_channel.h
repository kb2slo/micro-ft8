#pragma once

#include <cstdint>
#include <cstdio>

#include "decode_types.h"

// The station's channels, and whether the radio is on them (docs/architecture/autoseq.md, The queue). Header
// only, so host_mock tests the rule the main board runs.

// The dial of the station's channel in `mode` on one QMX: FT8's dial on the band, and FT4's beside it is FT8's
// plus the band's FT4 offset, as WSJT-X logs it. An unknown dial (0) stays unknown.
inline uint32_t queue_mode_dial_hz(RxMode mode, uint32_t ft8_dial_hz, int32_t ft4_dial_offset_hz) {
    if (mode != RxMode::FT4 || ft8_dial_hz == 0) {
        return ft8_dial_hz;
    }
    return (uint32_t)((int64_t)ft8_dial_hz + ft4_dial_offset_hz);
}

// The modes a band is listened to in, as station.h has them (kStationListen*), so this header needs no station.h.
constexpr int kListenFt8 = 1;
constexpr int kListenFt4 = 2;
constexpr int kListenBoth = kListenFt8 | kListenFt4;

// What a band's channels ask of the radio (docs/architecture/decode.md, Channels): the dial it is set to, the
// channels heard there (kListen*), and FT4's dial minus that dial while FT4 is heard beside FT8.
struct StationPlan {
    uint32_t radio_dial_hz = 0;
    int listen = kListenFt8;
    int32_t ft4_offset_hz = 0;
};

// The plan for a band whose FT8 dial is `ft8_dial_hz` and FT4 dial `ft8_dial_hz + ft4_minus_ft8_hz`, listening to
// `listen`. FT8 alone, or FT8 and FT4 where `both_fit` (the radio's window holds both: qmx_iq_channel_refusal()
// on a QMX), keeps the dial at FT8's; FT4 alone puts it at FT4's, on any band. Both where they do not fit, a
// choice made before the radio changed, is FT8 alone: CONFIG refuses to store it for the radio in use.
inline StationPlan station_plan(uint32_t ft8_dial_hz, int32_t ft4_minus_ft8_hz, int listen, bool both_fit) {
    StationPlan p;
    p.radio_dial_hz = ft8_dial_hz;
    if (listen == kListenFt4) {
        p.radio_dial_hz = queue_mode_dial_hz(RxMode::FT4, ft8_dial_hz, ft4_minus_ft8_hz);
        p.listen = kListenFt4;
    } else if (listen == kListenBoth && both_fit) {
        p.listen = kListenBoth;
        p.ft4_offset_hz = ft4_minus_ft8_hz;
    }
    return p;
}

// The plan as the list of channels the radio is asked to place (rx_placement.h), FT8's first where the band
// listens to both, so the radio's dial is the first channel's. Returns how many, at most `max`.
inline int station_rx_channels(const StationPlan& p, RxChannel* out, int max) {
    int n = 0;
    if (p.radio_dial_hz == 0 || max < 1) return 0;
    if (p.listen == kListenFt4) {
        out[n++] = RxChannel{p.radio_dial_hz, RxMode::FT4};
        return n;
    }
    out[n++] = RxChannel{p.radio_dial_hz, RxMode::FT8};
    if (p.listen == kListenBoth && n < max) {
        out[n++] = RxChannel{(uint32_t)((int64_t)p.radio_dial_hz + p.ft4_offset_hz), RxMode::FT4};
    }
    return n;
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

// The station's channel in `mode`, if it listens to one: the plan's, at the radio's dial, or for FT4 beside FT8
// at FT4's beside it; none while the radio is off the station's dial.
inline bool station_channel(const StationDials& d, RxMode mode, RxChannel* out) {
    if (!station_on_dial(d)) return false;
    if (!(d.plan.listen & (mode == RxMode::FT4 ? kListenFt4 : kListenFt8))) return false;
    const int32_t off = (mode == RxMode::FT4 && d.plan.listen == kListenBoth) ? d.plan.ft4_offset_hz : 0;
    if (out) *out = RxChannel{(uint32_t)((int64_t)d.plan.radio_dial_hz + off), mode};
    return true;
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

// The reason nothing may transmit while the radio is off the station's dial, in the radio bar's words, or
// nullptr while it is on it. "Radio not on 14.074 MHz": the dial in MHz with its trailing zeros dropped.
inline const char* station_off_dial_refusal(const StationDials& d, char* buf, size_t cap) {
    const uint32_t hz = d.plan.radio_dial_hz;
    if (hz == 0 || station_on_dial(d)) return nullptr;
    char mhz[16];
    snprintf(mhz, sizeof mhz, "%u.%06u", (unsigned)(hz / 1000000), (unsigned)(hz % 1000000));
    size_t n = 0;
    while (mhz[n]) ++n;
    while (n > 0 && mhz[n - 1] == '0') mhz[--n] = '\0';
    if (n > 0 && mhz[n - 1] == '.') mhz[--n] = '\0';
    snprintf(buf, cap, "Radio not on %s MHz", mhz);
    return buf;
}
