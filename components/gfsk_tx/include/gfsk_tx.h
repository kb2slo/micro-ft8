#pragma once

// ============================================================================
// gfsk_tx.h — an FT8 or FT4 transmission as complex baseband samples, for a radio that is handed I/Q and not
// tones (the HL2: docs/architecture/hl2.md, Transmit).
//
// The waveform is the one WSJT-X and ft8_lib's demo/gen_ft8.c make: continuous-phase FSK with modulation index 1
// (tone spacing 1 / symbol period), each tone step smoothed by a Gaussian pulse of the mode's BT, the first and
// last symbols extended by a symbol of themselves so the smoothing has something to run into, and the first and
// last eighth of a symbol ramped by a raised cosine. Written from that behaviour; the test holds it to
// demo/gen_ft8.c's own output sample by sample.
//
// A stream, not a buffer: a transmission is 600,000 samples at 48 kHz and the radio takes them 126 at a time, so
// each read makes the next few. No allocation, no ESP-IDF, single precision only (the P4 has no double FPU).
//
// Positive frequencies are I = cos, Q = sin. Whether a radio wants Q the other way round is the radio's
// business, not this file's.
// ============================================================================

#include <cstddef>
#include <cstdint>

constexpr int kGfskTxMaxSymbols = 105;  // FT4's 105; FT8 has 79
constexpr int kGfskTxMaxTone = 7;       // FT8's eight tones; FT4 uses 0..3
constexpr float kGfskTxBtFt8 = 2.0f;    // the Gaussian filter's bandwidth times the symbol period
constexpr float kGfskTxBtFt4 = 1.0f;
constexpr int kGfskTxPulseSteps = 256;  // points of the smoothing pulse kept per symbol, interpolated between

struct GfskTx {
    uint8_t symbols[kGfskTxMaxSymbols];
    int n_symbols;                 // 0: nothing begun
    uint32_t samples_per_symbol;
    uint32_t total_samples;        // n_symbols * samples_per_symbol
    uint32_t ramp_samples;         // samples_per_symbol / 8
    uint32_t sample;               // the next one to make
    uint32_t phase;                // 2^32 is one turn
    int32_t base_step;             // phase per sample at the base frequency
    float tone_step;               // phase per sample for one tone of shift
    float pulse_scale;             // table points per sample
    bool stopping;                 // gfsk_tx_stop(): ramping down early
    uint32_t stop_from;            // the sample the early ramp started at
    uint32_t stop_samples;         // and its length
    float pulse[3 * kGfskTxPulseSteps + 1];
};

// Starts a transmission of n_symbols tones at base_hz (tone 0; negative is below the carrier), each
// samples_per_symbol long at sample_rate, smoothed with the given BT. Tone spacing is sample_rate /
// samples_per_symbol: modulation index 1. False, and nothing begun, for no symbols or more than
// kGfskTxMaxSymbols, a tone above kGfskTxMaxTone, a samples_per_symbol under 8, a BT or rate that is not
// positive, or a top tone at or beyond half the sample rate.
bool gfsk_tx_begin(GfskTx* g, const uint8_t* symbols, int n_symbols, float base_hz, uint32_t samples_per_symbol,
                   float bt, uint32_t sample_rate);

// Writes the next frames, I then Q, each within ±1, at most max_frames of them. Returns how many: 0 once the
// transmission is over, or before any began.
int gfsk_tx_read(GfskTx* g, float* iq, int max_frames);

// How many frames are still to come.
uint32_t gfsk_tx_remaining(const GfskTx* g);

// Ends the transmission early without a click: the amplitude ramps to nothing over the next ramp_samples
// (fewer if less than that is left), then gfsk_tx_read() returns 0. For a cancel.
void gfsk_tx_stop(GfskTx* g, uint32_t ramp_samples);
