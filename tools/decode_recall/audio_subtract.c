// Audio-domain subtraction, host research (ROADMAP row kkap; docs/architecture/decode.md, Subtraction).
//
// A decoded message is synthesised again as a GFSK phase track, its start and frequency are refined on the
// slot's audio, its complex amplitude is estimated as a slowly varying envelope, and the result is taken
// out of the audio. The decoder then runs again on what is left.
//
// With x the real audio and theta[n] the reference phase, x[n] * exp(-j theta[n]) holds the signal at DC
// as A[n] / 2 and everything else away from it: a neighbour 30 Hz off is a 30 Hz tone there. A low-pass
// keeps the first, and 2 * Re(lowpass * exp(j theta)) is the signal as received, fading included.

#include "audio_subtract.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ft8/constants.h"

void gfsk_pulse(int n_spsym, float symbol_bt, float* pulse);  // vendor/demo/gen_ft8.c

#define ASUB_CHUNKS 16  // per symbol, for the frequency search: a chunk's sum stands for its samples

// Tone phase of the 79 symbols at `rate`, carrier left out: n_spsym * FT8_NN values, radians.
static double* tone_phase(const uint8_t* tones, int n_spsym)
{
    const int n_wave = FT8_NN * n_spsym;
    double* dphi = (double*)calloc((size_t)(n_wave + 2 * n_spsym), sizeof(double));
    float* pulse = (float*)malloc(sizeof(float) * 3 * (size_t)n_spsym);
    double* phase = (double*)malloc(sizeof(double) * (size_t)n_wave);
    if (dphi == NULL || pulse == NULL || phase == NULL) {
        free(dphi);
        free(pulse);
        free(phase);
        return NULL;
    }
    gfsk_pulse(n_spsym, 2.0f, pulse);
    const double peak = 2.0 * M_PI / n_spsym;
    for (int i = 0; i < FT8_NN; ++i) {
        for (int j = 0; j < 3 * n_spsym; ++j) dphi[i * n_spsym + j] += peak * tones[i] * pulse[j];
    }
    for (int j = 0; j < 2 * n_spsym; ++j) {
        dphi[j] += peak * pulse[j + n_spsym] * tones[0];
        dphi[j + FT8_NN * n_spsym] += peak * pulse[j] * tones[FT8_NN - 1];
    }
    double phi = 0.0;
    for (int k = 0; k < n_wave; ++k) {
        phase[k] = phi;
        phi = fmod(phi + dphi[k + n_spsym], 2.0 * M_PI);
    }
    free(dphi);
    free(pulse);
    return phase;
}

// Sum over symbols of |coherent sum over the symbol|^2, the signal starting at sample `start` on a carrier
// of f0 + df. The carrier at f0 is applied per sample; df per chunk.
static double sync_metric(const float* x, int count, const double* phase, int n_spsym, int start, double w0,
                          const double* dfs, int n_df, int rate, double* best_df)
{
    const int chunk = n_spsym / ASUB_CHUNKS;
    static double cre[FT8_NN * ASUB_CHUNKS], cim[FT8_NN * ASUB_CHUNKS];
    for (int m = 0; m < FT8_NN * ASUB_CHUNKS; ++m) {
        double re = 0.0, im = 0.0;
        for (int j = 0; j < chunk; ++j) {
            const int k = m * chunk + j;
            const int n = start + k;
            if (n < 0 || n >= count) continue;
            const double th = w0 * k + phase[k];
            re += x[n] * cos(th);
            im -= x[n] * sin(th);
        }
        cre[m] = re;
        cim[m] = im;
    }
    double best = -1.0;
    for (int d = 0; d < n_df; ++d) {
        const double wd = 2.0 * M_PI * dfs[d] * chunk / rate;
        double total = 0.0;
        for (int s = 0; s < FT8_NN; ++s) {
            double re = 0.0, im = 0.0;
            for (int c = 0; c < ASUB_CHUNKS; ++c) {
                const int m = s * ASUB_CHUNKS + c;
                const double cr = cos(wd * m), sr = sin(wd * m);
                re += cre[m] * cr + cim[m] * sr;
                im += cim[m] * cr - cre[m] * sr;
            }
            total += re * re + im * im;
        }
        if (total > best) {
            best = total;
            *best_df = dfs[d];
        }
    }
    return best;
}

// Two passes of a centred moving average of `half` samples each way, the pair a triangle 4 * half wide at
// its base. `work` is count + 1 doubles.
static void smooth(double* v, int count, int half, double* work)
{
    for (int pass = 0; pass < 2; ++pass) {
        work[0] = 0.0;
        for (int i = 0; i < count; ++i) work[i + 1] = work[i] + v[i];
        for (int i = 0; i < count; ++i) {
            int lo = i - half, hi = i + half + 1;
            if (lo < 0) lo = 0;
            if (hi > count) hi = count;
            v[i] = work[hi] - work[lo];
        }
    }
}

int audio_subtract_one(float* x, int count, int rate, const uint8_t* tones, float f0, float t0,
                       const AsubParams* p, AsubFit* fit)
{
    const int n_spsym = (int)(0.5 + rate * FT8_SYMBOL_PERIOD);
    const int n_wave = FT8_NN * n_spsym;
    double* phase = tone_phase(tones, n_spsym);
    if (phase == NULL) return 0;

    // Refine: a coarse grid over the decoder's own resolution, then a fine one around its best point.
    int start = (int)lround(((double)t0 + p->time_bias_s) * rate);
    double f = f0;
    double metric = 0.0;
    if (p->refine) {
        const int t_span = (int)(p->time_span_s * rate);
        const int t_coarse = rate / 500;  // 2 ms
        double dfs[64];
        int n_df = 0;
        for (double d = -p->freq_span_hz; d <= p->freq_span_hz + 1e-9 && n_df < 64; d += 0.5) dfs[n_df++] = d;
        int best_start = start;
        double best_df = 0.0;
        for (int s = start - t_span; s <= start + t_span; s += t_coarse) {
            double df = 0.0;
            const double m = sync_metric(x, count, phase, n_spsym, s, 2.0 * M_PI * f0 / rate, dfs, n_df, rate, &df);
            if (m > metric) {
                metric = m;
                best_start = s;
                best_df = df;
            }
        }
        f = f0 + best_df;
        start = best_start;
        n_df = 0;
        for (double d = -0.5; d <= 0.5 + 1e-9; d += 0.0625) dfs[n_df++] = d;
        best_start = start;
        best_df = 0.0;
        metric = 0.0;
        for (int s = start - t_coarse; s <= start + t_coarse; ++s) {
            double df = 0.0;
            const double m = sync_metric(x, count, phase, n_spsym, s, 2.0 * M_PI * f / rate, dfs, n_df, rate, &df);
            if (m > metric) {
                metric = m;
                best_start = s;
                best_df = df;
            }
        }
        f += best_df;
        start = best_start;
    }

    // Envelope: mix to DC, low-pass, normalise by the same low-pass of "sample is inside the buffer".
    double* re = (double*)malloc(sizeof(double) * (size_t)n_wave);
    double* im = (double*)malloc(sizeof(double) * (size_t)n_wave);
    double* in = (double*)malloc(sizeof(double) * (size_t)n_wave);
    double* work = (double*)malloc(sizeof(double) * (size_t)(n_wave + 1));
    if (re == NULL || im == NULL || in == NULL || work == NULL) {
        free(re);
        free(im);
        free(in);
        free(work);
        free(phase);
        return 0;
    }
    const double w = 2.0 * M_PI * f / rate;
    for (int k = 0; k < n_wave; ++k) {
        const int n = start + k;
        const int inside = n >= 0 && n < count;
        const double th = w * k + phase[k];
        re[k] = inside ? x[n] * cos(th) : 0.0;
        im[k] = inside ? -x[n] * sin(th) : 0.0;
        in[k] = inside ? 1.0 : 0.0;
    }
    int half = (int)(p->window_symbols * n_spsym / 4.0);
    if (half < 1) half = 1;
    smooth(re, n_wave, half, work);
    smooth(im, n_wave, half, work);
    smooth(in, n_wave, half, work);
    double before = 0.0, after = 0.0, taken = 0.0;
    for (int k = 0; k < n_wave; ++k) {
        const int n = start + k;
        if (n < 0 || n >= count || in[k] <= 0.0) continue;
        const double th = w * k + phase[k];
        const double s = 2.0 * (re[k] * cos(th) - im[k] * sin(th)) / in[k];
        before += (double)x[n] * x[n];
        x[n] -= (float)s;
        after += (double)x[n] * x[n];
        taken += s * s;
    }
    if (fit != NULL) {
        fit->freq_hz = (float)f;
        fit->time_s = (float)start / rate;
        fit->metric = metric;
        fit->signal_power = n_wave > 0 ? taken / n_wave : 0.0;
        fit->removed_db = (before > 0.0 && after > 0.0) ? 10.0 * log10(before / after) : 0.0;
    }
    free(re);
    free(im);
    free(in);
    free(work);
    free(phase);
    return 1;
}
