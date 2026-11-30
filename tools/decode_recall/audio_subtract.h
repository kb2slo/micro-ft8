#pragma once

// Audio-domain subtraction, host research (ROADMAP row kkap). See audio_subtract.c.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int refine;             // 1 = search the start and frequency around the decoder's before subtracting
    float time_bias_s;      // added to the decoder's start: where its block grid sits against the samples
    float time_span_s;      // refine: search this far either side of that
    float freq_span_hz;     // refine: and this far either side of its frequency
    float window_symbols;   // base width of the triangular low-pass on the envelope, in symbols
    int64_t (*clock_us)(void);  // NULL, or a clock for AsubFit's step times
} AsubParams;

typedef struct {
    float freq_hz;          // tone 0, as refined
    float time_s;           // first symbol's start, from the buffer's first sample
    double metric;          // the refine search's best value
    double signal_power;    // mean square of what was taken out
    double removed_db;      // power in the signal's span before over after: all of it, not this signal's share
    int64_t refine_us;      // with AsubParams.clock_us: the search for start and frequency,
    int64_t phase_us;       // the reference's phase track,
    int64_t envelope_us;    // and the envelope and the subtraction
} AsubFit;

// Take one FT8 signal out of `x` (mono, `count` samples at `rate`) in place. `tones` is its FT8_NN symbols,
// `f0` tone 0's frequency and `t0` the first symbol's start in seconds from x[0], both as the decoder
// reported them. Returns 1 when it subtracted.
int audio_subtract_one(float* x, int count, int rate, const uint8_t* tones, float f0, float t0,
                       const AsubParams* p, AsubFit* fit);

// Memory for a slot's audio and the fit's working arrays: PSRAM on the P4, the heap elsewhere.
void* asub_alloc(size_t bytes);
void asub_free(void* p);

#ifdef __cplusplus
}
#endif
