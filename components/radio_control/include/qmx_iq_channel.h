#pragma once

// Where a channel sits in the QMX's 48 kHz I/Q window, whether it fits, and where the radio's dial goes to hold a
// list of them (docs/architecture/radio.md, The QMX's receive output; docs/architecture/decode.md, FT4). The LO is
// 12 kHz below the radio's dial, so a channel on that dial, audio 1,500 Hz above it, is 13,500 Hz above the LO; one
// whose dial is offset Hz from the radio's is that much further. Pure, so the host test reads it.

#include <stdint.h>

#include "rx_placement.h"

// A channel on the radio's own dial against the LO (iq_frontend.h, center_hz).
static constexpr double kQmxIqDialCenterHz = 13500.0;

// How far from the LO a channel's audio may reach, either side: FT4 decoded without thinning to 21.0 kHz
// above it on the 2026-11-02 corpus, and the radio's ADC filter ends near 21.8 kHz.
static constexpr double kQmxIqWindowEdgeHz = 21000.0;

// The channel's audio spans 1,500 Hz either side of its centre (the decoder searches 200 to 2,900 Hz).
static constexpr double kQmxIqChannelHalfHz = 1500.0;

// The centre for a channel whose dial is dial_offset_hz from the radio's.
double qmx_iq_channel_center_hz(int32_t dial_offset_hz);

// Whether that channel fits: its audio inside the window, and not over the LO, whose own leakage sits at 0 Hz.
// From 33 kHz below the radio's dial to 6 kHz above, but for 12 to 15 kHz below.
bool qmx_iq_channel_fits(int32_t dial_offset_hz);

// The QMX's LO against the dial it is set to: 12 kHz below (QMX operating manual, 5.22).
static constexpr int32_t kQmxIqLoBelowDialHz = (int32_t)kQmxIqDialCenterHz - kRxChannelAudioCenterHz;

// Places a plan on the QMX's one stream (rx_placement.h), the radio's dial where every channel fits: on the band's
// standard FT8 dial while that is one of them, else on the lowest FT8 channel's, else the lowest FT4's; and when that
// does not hold them all, the smallest move from it that does, the lower of two as small. The order of the list
// changes none of it. No dial holding them, the plan is refused at the first channel that no dial holds beside those
// before it. Pure.
void qmx_rx_place(const RxChannel* want, int n, RxPlacement* out);
