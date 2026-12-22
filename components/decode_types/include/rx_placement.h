#pragma once

// Where a radio's receive side puts the channels a plan wants (docs/architecture/decode.md, Channels: the source
// and its placement). A plan is a list of channels, each a dial and a mode; a radio places the list on its
// streams or refuses it, and then reads every channel placed. Plain data, so each radio's placement is a pure
// function the host tests (qmx_iq_channel.h, hl2_rx_frontend.h).

#include <stdint.h>

#include "channel_limits.h"
#include "decode_types.h"

// The audio offset every channel is named by: the RF frequency that comes out at this many hertz of audio is the
// channel's dial plus it.
constexpr int32_t kRxChannelAudioCenterHz = 1500;

// One channel, placed. stream_hz + center_hz is always the channel's dial + kRxChannelAudioCenterHz.
struct RxPlaced {
    int stream = 0;          // which of the radio's streams carries it
    uint32_t stream_hz = 0;  // where that stream's 0 Hz sits: a QMX's LO, an HL2 receiver's NCO
    int32_t center_hz = 0;   // the channel's centre in that stream, from its 0 Hz (iq_frontend.h, center_hz)
};

// A plan, placed or refused. The channels are placed in the plan's order.
struct RxPlacement {
    int n = 0;
    RxPlaced placed[RX_MAX_CHANNELS];
    // The dial the station sets the radio to and reports: on an HL2 the plan's first channel's, on a QMX wherever
    // every channel fits, which may be no channel's.
    uint32_t radio_dial_hz = 0;
    // Null when every channel is placed; else why not, in words the web app shows, and which channel did not fit.
    const char* refusal = nullptr;
    int refused = -1;
};
