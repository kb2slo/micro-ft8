#pragma once

// How the HL2's receive stream goes through components/iq_frontend (decode.md, The HL2's channel; row mg9c), and where
// FT4's channel sits beside FT8's (below). Header only; the P4's hl2_transport.cpp and porta_host.cpp use it, and
// host_test_hl2_frontend pins it.
//
// The HL2's receiver NCO sits on the dial, so FT8's audio band, 0 to 3 kHz above the dial, is 0 to 3 kHz above the
// LO, and 1,500 Hz of audio is 1,500 Hz above it. The HL2's Q is the negative of the standard convention, so a
// signal above the NCO arrives as I = cos, Q = -sin: with Q taken as sent, 40 m found 256 candidates a slot and
// decoded none; with it negated, 9 to 30 a slot (bench, gateware 74.2, 2026-11-03).
// No IF and no analog mixer, so no image to correct and no trim.

#include <stdint.h>

#include "iq_frontend.h"
#include "rx_placement.h"

static const iq_frontend_config_t kHl2RxFrontendConfig = {
    48000,   // input_rate_hz: one receiver at 48 kHz
    6000,    // output_rate_hz: the pipeline's
    1500.0,  // center_hz: 1,500 Hz of audio is 1,500 Hz above the NCO
    0.0,     // if_trim_hz
    false,   // swap_iq
    true,    // negate_q: the HL2's Q (above)
};

// ---- FT4 beside FT8 (docs/architecture/hl2.md, Receive) ----------------------------------------------------------
//
// One receiver carries both channels, each its own front end on the same I/Q, so no second receiver's packets are
// spent on a band. The NCO stays on FT8's dial wherever FT4's channel then fits the window, which is every
// standard pair but 40 m's, 15 m's and 10 m's; where it does not, the NCO sits midway between the two dials, which
// brings in 40 m (FT4 26.5 kHz below FT8). A channel's audio spans 1,500 Hz either side of its centre, as on a QMX
// (qmx_iq_channel.h).

// How far from the NCO a channel's audio may reach, either side, of the 24 kHz the 48 kHz stream carries. Chosen,
// not measured: 4 kHz inside the stream's edge, where a decimating filter rolls off. 40 m's pair reaches 16.25 kHz.
static constexpr double kHl2IqWindowEdgeHz = 20000.0;
static constexpr double kHl2IqChannelHalfHz = 1500.0;

// The furthest FT4's dial may sit from FT8's, either way, with the NCO midway: 34 kHz.
static constexpr int32_t kHl2Ft4BesideMaxHz = (int32_t)(2.0 * (kHl2IqWindowEdgeHz - 2.0 * kHl2IqChannelHalfHz));

// Null if FT4, its dial ft4_minus_ft8_hz from FT8's, is heard beside FT8; else why not, for the log.
inline const char* hl2_iq_channel_refusal(int32_t ft4_minus_ft8_hz)
{
    if (ft4_minus_ft8_hz > kHl2Ft4BesideMaxHz || ft4_minus_ft8_hz < -kHl2Ft4BesideMaxHz) {
        return "outside the HL2's receive window on this band";
    }
    return nullptr;
}

// The receiver's NCO minus FT8's dial while FT4 is heard beside it: 0 where FT4's channel fits with the NCO on
// FT8's dial, else half the way to FT4's.
inline int32_t hl2_iq_nco_shift_hz(int32_t ft4_minus_ft8_hz)
{
    const double ft4_center = kHl2RxFrontendConfig.center_hz + (double)ft4_minus_ft8_hz;
    if (ft4_center + kHl2IqChannelHalfHz <= kHl2IqWindowEdgeHz &&
        ft4_center - kHl2IqChannelHalfHz >= -kHl2IqWindowEdgeHz) {
        return 0;
    }
    return ft4_minus_ft8_hz / 2;
}

// A channel's centre against the NCO (iq_frontend.h, center_hz), the NCO nco_shift_hz from FT8's dial and the
// channel's dial dial_offset_hz from it: 0 for FT8's, FT4's dial minus FT8's for FT4's.
inline double hl2_iq_channel_center_hz(int32_t dial_offset_hz, int32_t nco_shift_hz)
{
    return kHl2RxFrontendConfig.center_hz + (double)dial_offset_hz - (double)nco_shift_hz;
}

// ---- Placing a plan (rx_placement.h) -----------------------------------------------------------------------------

// How many receivers a plan may use. The gateware has four (HL2_MAX_RECEIVERS); two is what has run on the
// main board: 667 packets a second against one receiver's 381, none lost (docs/architecture/hl2.md, Receive).
static constexpr int kHl2RxReceivers = 2;

// Places a plan on the HL2's receivers, a receiver per band. The radio's dial is the first channel's. Each channel
// goes, in the plan's order, onto the first receiver whose channels it fits beside, no two dials on a receiver
// more than kHl2Ft4BesideMaxHz apart, else onto the next receiver; with none left it is refused. A receiver's NCO
// sits on its first channel's dial while every channel on it then fits the window, else midway between its lowest
// and highest dial, which is hl2_iq_nco_shift_hz()'s rule for a pair. A placement's stream is the receiver. Pure.
inline void hl2_rx_place(const RxChannel* want, int n, RxPlacement* out)
{
    *out = RxPlacement{};
    if (n < 1 || n > RX_MAX_CHANNELS) {
        out->refusal = n < 1 ? "no channel to listen to" : "more channels than this build holds";
        out->refused = n < 1 ? 0 : RX_MAX_CHANNELS;
        return;
    }
    out->radio_dial_hz = want[0].dial_hz;
    int receivers = 0;
    int receiver_of[RX_MAX_CHANNELS] = {};
    int64_t first[kHl2RxReceivers] = {};          // each receiver's first channel's dial
    int32_t lo[kHl2RxReceivers] = {}, hi[kHl2RxReceivers] = {};  // its dials' span, against that
    for (int c = 0; c < n; ++c) {
        int r = 0;
        for (; r < receivers; ++r) {
            const int64_t offset = (int64_t)want[c].dial_hz - first[r];
            const int64_t new_lo = offset < lo[r] ? offset : lo[r];
            const int64_t new_hi = offset > hi[r] ? offset : hi[r];
            if (new_hi - new_lo <= kHl2Ft4BesideMaxHz) {
                lo[r] = (int32_t)new_lo;
                hi[r] = (int32_t)new_hi;
                break;
            }
        }
        if (r == receivers) {
            if (receivers == kHl2RxReceivers) {
                // One receiver is the plan's first band: a channel off it with no receiver left is outside
                // the window, as it always was; past that the receivers have run out.
                out->refusal = receivers == 1 ? "outside the HL2's receive window on this band"
                                              : "more bands than the HL2's receivers in use";
                out->refused = c;
                return;
            }
            first[r] = (int64_t)want[c].dial_hz;
            ++receivers;
        }
        receiver_of[c] = r;
    }
    for (int c = 0; c < n; ++c) {
        const int r = receiver_of[c];
        // On the receiver's first dial while its furthest channel either way then fits, as a pair does; else midway.
        const int32_t shift =
            (hl2_iq_nco_shift_hz(lo[r]) == 0 && hl2_iq_nco_shift_hz(hi[r]) == 0) ? 0 : (lo[r] + hi[r]) / 2;
        const int32_t offset = (int32_t)((int64_t)want[c].dial_hz - first[r]);
        out->placed[c].stream = r;
        out->placed[c].stream_hz = (uint32_t)(first[r] + shift);
        out->placed[c].center_hz = (int32_t)hl2_iq_channel_center_hz(offset, shift);
    }
    out->n = n;
}
