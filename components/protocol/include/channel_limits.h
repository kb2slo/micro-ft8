#pragma once

// How many channels the P4 receives and decodes at once (docs/roadmap/several-channels.md). Each one has its
// own static capture buffers and decode state, in PSRAM (docs/architecture/memory.md), so raising this costs
// RAM at build time, never at runtime. Four: FT8 and FT4 on each of two bands from one HL2
// (docs/architecture/hl2.md, Receive); a QMX carries two, FT8 and FT4 beside it (docs/architecture/decode.md, FT4).
#define RX_MAX_CHANNELS 4
