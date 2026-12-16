// gfsk_tx.cpp — an FT8 or FT4 transmission as complex baseband samples (gfsk_tx.h).

#include <cmath>
#include <cstring>

#include "gfsk_tx.h"

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kGaussianK = 5.336446f;  // pi * sqrt(2 / ln 2): the Gaussian filter's -3 dB point at BT / T
constexpr float kTurn = 4294967296.0f;   // 2^32

// A full turn of sine in 1024 steps and one more, interpolated: its error, 5e-6, is under a 16-bit sample's step.
constexpr int kSineBits = 10;
constexpr int kSineSteps = 1 << kSineBits;
float s_sine[kSineSteps + 1];
bool s_sine_ready = false;

void sine_init()
{
    if (s_sine_ready) {
        return;
    }
    for (int i = 0; i <= kSineSteps; ++i) {
        s_sine[i] = sinf(2.0f * kPi * static_cast<float>(i) / kSineSteps);
    }
    s_sine_ready = true;
}

inline float sine_of(uint32_t phase)
{
    const uint32_t index = phase >> (32 - kSineBits);
    const float fraction = static_cast<float>(phase & ((1u << (32 - kSineBits)) - 1)) / static_cast<float>(1u << (32 - kSineBits));
    return s_sine[index] + (s_sine[index + 1] - s_sine[index]) * fraction;
}

// The smoothing pulse at `position` table points from its start; it spans three symbols.
inline float pulse_at(const GfskTx* g, float position)
{
    const int index = static_cast<int>(position);
    return g->pulse[index] + (g->pulse[index + 1] - g->pulse[index]) * (position - static_cast<float>(index));
}

// The raised cosine the first and last ramp_samples follow: 0 at step 0, 1 at step == steps.
inline float ramp(uint32_t step, uint32_t steps)
{
    return (1.0f - cosf(kPi * static_cast<float>(step) / static_cast<float>(steps))) * 0.5f;
}

}  // namespace

bool gfsk_tx_begin(GfskTx* g, const uint8_t* symbols, int n_symbols, float base_hz, uint32_t samples_per_symbol,
                   float bt, uint32_t sample_rate)
{
    g->n_symbols = 0;
    if (!symbols || n_symbols < 1 || n_symbols > kGfskTxMaxSymbols || samples_per_symbol < 8 || !(bt > 0.0f) ||
        sample_rate == 0) {
        return false;
    }
    for (int i = 0; i < n_symbols; ++i) {
        if (symbols[i] > kGfskTxMaxTone) {
            return false;
        }
    }
    const float rate = static_cast<float>(sample_rate);
    const float spacing_hz = rate / static_cast<float>(samples_per_symbol);
    const float top_hz = base_hz + kGfskTxMaxTone * spacing_hz;
    if (fabsf(base_hz) >= rate * 0.5f || fabsf(top_hz) >= rate * 0.5f) {
        return false;
    }
    sine_init();
    memcpy(g->symbols, symbols, static_cast<size_t>(n_symbols));
    g->samples_per_symbol = samples_per_symbol;
    g->total_samples = static_cast<uint32_t>(n_symbols) * samples_per_symbol;
    g->ramp_samples = samples_per_symbol / 8;
    g->sample = 0;
    g->phase = 0;
    // Once a transmission, so a double here costs nothing; a float would round the base to 9e-5 Hz at 1,500 Hz.
    g->base_step = static_cast<int32_t>(llround(static_cast<double>(base_hz) / sample_rate * 4294967296.0));
    g->tone_step = kTurn / static_cast<float>(samples_per_symbol);
    g->pulse_scale = static_cast<float>(kGfskTxPulseSteps) / static_cast<float>(samples_per_symbol);
    g->stopping = false;
    g->stop_from = 0;
    g->stop_samples = 0;
    for (int i = 0; i <= 3 * kGfskTxPulseSteps; ++i) {
        const float t = static_cast<float>(i) / kGfskTxPulseSteps - 1.5f;  // symbols from the pulse's centre
        g->pulse[i] = (erff(kGaussianK * bt * (t + 0.5f)) - erff(kGaussianK * bt * (t - 0.5f))) * 0.5f;
    }
    g->n_symbols = n_symbols;
    return true;
}

uint32_t gfsk_tx_remaining(const GfskTx* g)
{
    if (g->n_symbols == 0 || g->sample >= g->total_samples) {
        return 0;
    }
    return g->total_samples - g->sample;
}

void gfsk_tx_stop(GfskTx* g, uint32_t ramp_samples)
{
    const uint32_t left = gfsk_tx_remaining(g);
    if (left == 0 || g->stopping) {
        return;
    }
    if (ramp_samples > left) {
        ramp_samples = left;
    }
    g->stopping = true;
    g->stop_from = g->sample;
    g->stop_samples = ramp_samples;
    g->total_samples = g->sample + ramp_samples;
}

int gfsk_tx_read(GfskTx* g, float* iq, int max_frames)
{
    int made = 0;
    const uint32_t per_symbol = g->samples_per_symbol;
    const int last = g->n_symbols - 1;
    while (made < max_frames && gfsk_tx_remaining(g) > 0) {
        const uint32_t k = g->sample;
        // The sample falls in symbol `at`, `into` samples in. Its frequency is the sum of three smoothed steps:
        // the symbol before's falling edge, this symbol's own pulse, and the next one's rising edge. Before the
        // first symbol and after the last stands a copy of that symbol, so the ends do not sag toward tone 0.
        const int at = static_cast<int>(k / per_symbol);
        const float into = static_cast<float>(k % per_symbol) * g->pulse_scale;
        const uint8_t before = g->symbols[at > 0 ? at - 1 : 0];
        const uint8_t here = g->symbols[at];
        const uint8_t after = g->symbols[at < last ? at + 1 : last];
        const float tone = static_cast<float>(before) * pulse_at(g, into + 2 * kGfskTxPulseSteps) +
                           static_cast<float>(here) * pulse_at(g, into + kGfskTxPulseSteps) +
                           static_cast<float>(after) * pulse_at(g, into);

        float amplitude = 1.0f;
        if (k < g->ramp_samples) {
            amplitude = ramp(k, g->ramp_samples);
        }
        if (g->stopping) {
            amplitude *= 1.0f - ramp(k - g->stop_from + 1, g->stop_samples);
        } else if (g->total_samples - 1 - k < g->ramp_samples) {
            amplitude = ramp(g->total_samples - 1 - k, g->ramp_samples);
        }
        iq[2 * made] = amplitude * sine_of(g->phase + 0x40000000u);  // cosine: a quarter turn ahead
        iq[2 * made + 1] = amplitude * sine_of(g->phase);
        ++made;

        g->phase += static_cast<uint32_t>(g->base_step + static_cast<int32_t>(lrintf(tone * g->tone_step)));
        g->sample = k + 1;
    }
    return made;
}
