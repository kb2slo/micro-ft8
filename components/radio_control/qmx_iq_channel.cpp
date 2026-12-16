#include "qmx_iq_channel.h"

double qmx_iq_channel_center_hz(int32_t dial_offset_hz)
{
    return kQmxIqFt8CenterHz + (double)dial_offset_hz;
}

const char* qmx_iq_channel_refusal(int32_t dial_offset_hz)
{
    const double center = qmx_iq_channel_center_hz(dial_offset_hz);
    if (center + kQmxIqChannelHalfHz > kQmxIqWindowEdgeHz || center - kQmxIqChannelHalfHz < -kQmxIqWindowEdgeHz) {
        return "outside the QMX's receive window on this band";
    }
    // The LO's own leakage sits at 0 Hz: a channel over it would decode through that spur.
    if (center - kQmxIqChannelHalfHz < 0.0 && center + kQmxIqChannelHalfHz > 0.0) {
        return "on the QMX's LO on this band";
    }
    return nullptr;
}

void qmx_rx_place(const RxChannel* want, int n, RxPlacement* out)
{
    *out = RxPlacement{};
    if (n < 1 || n > RX_MAX_CHANNELS) {
        out->refusal = n < 1 ? "no channel to listen to" : "more channels than this build holds";
        out->refused = n < 1 ? 0 : RX_MAX_CHANNELS;
        return;
    }
    out->radio_dial_hz = want[0].dial_hz;
    for (int c = 0; c < n; ++c) {
        const int32_t offset = (int32_t)((int64_t)want[c].dial_hz - (int64_t)want[0].dial_hz);
        if (const char* why = qmx_iq_channel_refusal(offset)) {
            out->refusal = why;
            out->refused = c;
            out->n = 0;
            return;
        }
        out->placed[c].stream = 0;
        out->placed[c].stream_hz = want[0].dial_hz - (uint32_t)kQmxIqLoBelowDialHz;
        out->placed[c].center_hz = (int32_t)qmx_iq_channel_center_hz(offset);
        out->n = c + 1;
    }
}
