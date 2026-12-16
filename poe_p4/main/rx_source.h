#pragma once

// A radio's receive side as a source (docs/architecture/decode.md, Channels: the source and its placement): a
// table of operations beside the radio's transmit one (radio_control.h). Given a plan, the list of channels wanted,
// it places them or refuses (rx_placement.h); told the placement, it reads, filling every channel placed. The
// decode task and the settings ask the table, never which radio it is.

#include <stdint.h>

#include "rx_placement.h"

// The longest pair_window: what the settings' refusal leaves of Port A's 64 characters after
// "FT4 is +106.0 kHz from FT8 on 160m; " (porta_host.cpp).
constexpr unsigned kRxPairWindowMax = 28;

struct rx_source_ops_t {
    const char* name;  // for the log: "QMX", "HL2"
    // How far apart the source hears FT8 and FT4 on one band, for the settings' refusal.
    const char* pair_window;
    // Places a plan. Pure: any task, whether or not this radio is the chosen one.
    void (*place)(const RxChannel* want, int n, RxPlacement* out);
    // The source's stream is up. Any task.
    bool (*ready)(void);
    // The placement the reads that follow fill, channel by channel in its order. Decode task, before a
    // pipeline run.
    void (*set_placement)(const RxPlacement* placement);
    // ft8_audio_pipeline_config_t's read, should_stop and take_frontend_us.
    int (*read)(void* ctx, float* const* out, int n_channels, int max_samples);
    bool (*should_stop)(void* ctx);
    uint32_t (*take_frontend_us)(void* ctx);
};

// The source of a Station radio value (kStationRadioQmx, kStationRadioHl2), chosen or not; null for no such radio.
const rx_source_ops_t* rx_source_for_radio(int station_radio);

// The chosen radio's source (radio_select.h), or null while none is. Any task.
const rx_source_ops_t* rx_source_active(void);
