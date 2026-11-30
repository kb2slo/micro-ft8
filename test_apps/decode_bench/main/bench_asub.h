#pragma once

// Audio subtraction on the bench (ROADMAP row kkap; tools/decode_recall/audio_subtract.c): what taking
// decoded stations out of a slot's audio costs on the board, and that the board decodes from what is left
// what the host does.

#include <stddef.h>
#include <stdint.h>

#include "bench_core.h"

#ifdef __cplusplus
extern "C" {
#endif

// Decode `samples` at `config` (the firmware's), then print:
//   ASUB  every decoded station taken out of the audio: how many, and the time for all and for one;
//   AWIN  the slice for a QSO: the stations within 56 Hz of the strongest taken out, then the waterfall and
//         search of a 75 Hz window there, each timed;
//   AALL  the whole band decoded again from what ASUB left, each step timed;
//   AMSG  each message AALL found that the first decode had not.
void bench_audio_subtract(const BenchConfig* config, int slot, const int16_t* samples, size_t count,
                          bench_clock_fn clock_us);

#ifdef __cplusplus
}
#endif
