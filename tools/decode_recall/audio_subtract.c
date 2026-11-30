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

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

// The working arrays are a few hundred KB a signal: on the P4 they go in PSRAM, where the waterfall is.
void* asub_alloc(size_t bytes)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
#else
    return malloc(bytes);
#endif
}

void asub_free(void* p)
{
    free(p);
}

static void* asub_zalloc(size_t bytes)
{
    void* p = asub_alloc(bytes);
    if (p != NULL) memset(p, 0, bytes);
    return p;
}

// FT8's frequency pulse, three symbols long (BT 2.0), as ft8_lib's gen_ft8.c computes it.
static void gfsk_pulse(int n_spsym, float symbol_bt, float* pulse)
{
    const float k = 5.336446f;  // pi * sqrt(2 / ln 2)
    for (int i = 0; i < 3 * n_spsym; ++i) {
        const float t = i / (float)n_spsym - 1.5f;
        pulse[i] = (erff(k * symbol_bt * (t + 0.5f)) - erff(k * symbol_bt * (t - 0.5f))) / 2;
    }
}

// Kept cheap, since the P4 has to pay for it. The search runs on the signal mixed to DC at tone 0 and summed in
// blocks of ASUB_DECIM samples: at modulation index 1 every tone turns a whole number of cycles in a symbol,
// so each symbol's tone is a fixed table row there. The envelope is the full-rate product summed in blocks of
// ASUB_ENV_BLOCK, smoothed at that rate and interpolated back. Sines come from a table. A fit of every sample
// at full rate, 70 times the work, recalled less on the 2026-11-02 corpus (66.8% of jt9 against 67.7%).

#define ASUB_TABLE_BITS 12
#define ASUB_TABLE (1 << ASUB_TABLE_BITS)
#define ASUB_DECIM 15      // 6 kHz to 400 Hz: 64 samples a symbol
#define ASUB_ENV_BLOCK 60  // 6 kHz to 100 Hz: 16 envelope points a symbol
#define ASUB_SUB 8         // chunks a symbol in the frequency search

static float s_cos[ASUB_TABLE + ASUB_TABLE / 4];
static int s_table_ready;

static void table_init(void)
{
    if (s_table_ready) return;
    for (int i = 0; i < ASUB_TABLE + ASUB_TABLE / 4; ++i) s_cos[i] = (float)cos(2.0 * M_PI * i / ASUB_TABLE);
    s_table_ready = 1;
}

// cos and sin of a phase held as a 32-bit fraction of a turn.
static inline float tcos(uint32_t ph) { return s_cos[ph >> (32 - ASUB_TABLE_BITS)]; }
static inline float tsin(uint32_t ph) { return s_cos[((ph >> (32 - ASUB_TABLE_BITS)) + 3 * ASUB_TABLE / 4) & (ASUB_TABLE - 1)]; }

static inline uint32_t turns(double cycles) { return (uint32_t)(int64_t)llround((cycles - floor(cycles)) * 4294967296.0); }

// Tone phase of the 79 symbols per sample, as a fraction of a turn, carrier left out.
static uint32_t* tone_turns(const uint8_t* tones, int n_spsym)
{
    static float* pulse;
    static int pulse_spsym;
    if (pulse == NULL || pulse_spsym != n_spsym) {
        asub_free(pulse);
        pulse = (float*)asub_alloc(sizeof(float) * 3 * (size_t)n_spsym);
        if (pulse == NULL) return NULL;
        gfsk_pulse(n_spsym, 2.0f, pulse);
        pulse_spsym = n_spsym;
    }
    const int n_wave = FT8_NN * n_spsym;
    float* dphi = (float*)asub_zalloc(sizeof(float) * (size_t)(n_wave + 2 * n_spsym));
    uint32_t* phase = (uint32_t*)asub_alloc(sizeof(uint32_t) * (size_t)n_wave);
    if (dphi == NULL || phase == NULL) {
        asub_free(dphi);
        asub_free(phase);
        return NULL;
    }
    for (int i = 0; i < FT8_NN; ++i) {
        if (tones[i] == 0) continue;
        for (int j = 0; j < 3 * n_spsym; ++j) dphi[i * n_spsym + j] += tones[i] * pulse[j];
    }
    for (int j = 0; j < 2 * n_spsym; ++j) {
        dphi[j] += pulse[j + n_spsym] * tones[0];
        dphi[j + FT8_NN * n_spsym] += pulse[j] * tones[FT8_NN - 1];
    }
    // Single precision throughout: the P4 has no double-precision FPU. A tone step is a turn a symbol; the
    // rounding here adds up to under 1e-4 of a turn over the 79 symbols.
    const float step = 4294967296.0f / n_spsym;
    uint32_t phi = 0;
    for (int k = 0; k < n_wave; ++k) {
        phase[k] = phi;
        phi += (uint32_t)lrintf(dphi[k + n_spsym] * step);
    }
    asub_free(dphi);
    return phase;
}

// Sum over symbols of |symbol sum|^2 at decimated offset `t`, for each of `n_df` frequency offsets.
static void fast_metric(const float* zre, const float* zim, const uint8_t* tones, int sps, int t,
                        const float* dfs, int n_df, int rate_d, float* out)
{
    const int chunk = sps / ASUB_SUB;
    static float cre[FT8_NN * ASUB_SUB], cim[FT8_NN * ASUB_SUB];
    for (int k = 0; k < FT8_NN; ++k) {
        const uint32_t tone_step = (uint32_t)(4294967296.0 * tones[k] / sps);
        uint32_t ph = 0;
        const float* re = zre + t + k * sps;
        const float* im = zim + t + k * sps;
        for (int c = 0; c < ASUB_SUB; ++c) {
            float ar = 0.0f, ai = 0.0f;
            for (int i = 0; i < chunk; ++i) {
                const float cr = tcos(ph), sr = tsin(ph);
                ar += re[c * chunk + i] * cr + im[c * chunk + i] * sr;
                ai += im[c * chunk + i] * cr - re[c * chunk + i] * sr;
                ph += tone_step;
            }
            cre[k * ASUB_SUB + c] = ar;
            cim[k * ASUB_SUB + c] = ai;
        }
    }
    for (int d = 0; d < n_df; ++d) {
        const uint32_t df_step = turns((double)dfs[d] * chunk / rate_d);
        uint32_t ph = 0;
        float total = 0.0f;
        for (int k = 0; k < FT8_NN; ++k) {
            float ar = 0.0f, ai = 0.0f;
            for (int c = 0; c < ASUB_SUB; ++c) {
                const float cr = tcos(ph), sr = tsin(ph);
                ar += cre[k * ASUB_SUB + c] * cr + cim[k * ASUB_SUB + c] * sr;
                ai += cim[k * ASUB_SUB + c] * cr - cre[k * ASUB_SUB + c] * sr;
                ph += df_step;
            }
            total += ar * ar + ai * ai;
        }
        out[d] = total;
    }
}

// Two passes of a centred moving average of `half` points each way, the pair a triangle 4 * half wide at its
// base. `work` is count + 1 floats.
static void smooth_f(float* v, int count, int half, float* work)
{
    for (int pass = 0; pass < 2; ++pass) {
        work[0] = 0.0f;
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
    if (n_spsym % (ASUB_DECIM * ASUB_SUB) != 0 || n_spsym % ASUB_ENV_BLOCK != 0) return 0;
    table_init();

    int start = (int)lround(((double)t0 + p->time_bias_s) * rate);
    double f = f0;
    double metric = 0.0;
    const int64_t clock0 = p->clock_us != NULL ? p->clock_us() : 0;
    if (p->refine) {
        const int sps = n_spsym / ASUB_DECIM;
        const int rate_d = rate / ASUB_DECIM;
        const int span = (int)(p->time_span_s * rate_d + 0.5f);
        const int m = FT8_NN * sps + 2 * span + 2;
        float* zre = (float*)asub_alloc(sizeof(float) * (size_t)m);
        float* zim = (float*)asub_alloc(sizeof(float) * (size_t)m);
        if (zre == NULL || zim == NULL) {
            asub_free(zre);
            asub_free(zim);
            return 0;
        }
        // Mixed to DC at tone 0, summed over ASUB_DECIM samples. Offset 0 is `span + 1` blocks before the start.
        const int origin = start - (span + 1) * ASUB_DECIM;
        const uint32_t carrier = turns((double)f0 / rate);
        uint32_t ph = 0;
        for (int i = 0; i < m; ++i) {
            float ar = 0.0f, ai = 0.0f;
            for (int j = 0; j < ASUB_DECIM; ++j) {
                const int n = origin + i * ASUB_DECIM + j;
                if (n >= 0 && n < count) {
                    ar += x[n] * tcos(ph);
                    ai -= x[n] * tsin(ph);
                }
                ph += carrier;
            }
            zre[i] = ar;
            zim[i] = ai;
        }
        float dfs[40], vals[40];
        int n_df = 0;
        for (float d = -p->freq_span_hz; d <= p->freq_span_hz + 1e-6f && n_df < 40; d += 1.0f) dfs[n_df++] = d;
        int best_t = span + 1;
        float best_df = 0.0f, best = -1.0f;
        for (int t = 1; t <= 2 * span + 1; t += 2) {
            fast_metric(zre, zim, tones, sps, t, dfs, n_df, rate_d, vals);
            for (int d = 0; d < n_df; ++d) {
                if (vals[d] > best) {
                    best = vals[d];
                    best_t = t;
                    best_df = dfs[d];
                }
            }
        }
        n_df = 0;
        for (float d = -1.0f; d <= 1.0f + 1e-6f; d += 0.125f) dfs[n_df++] = best_df + d;
        float at[3] = { 0.0f, 0.0f, 0.0f };
        int fine_t = best_t, fine_d = 0;
        best = -1.0f;
        float all[3][40];
        for (int o = -1; o <= 1; ++o) {
            const int t = best_t + o;
            if (t < 0 || t > 2 * span + 2) continue;
            fast_metric(zre, zim, tones, sps, t, dfs, n_df, rate_d, all[o + 1]);
            for (int d = 0; d < n_df; ++d) {
                if (all[o + 1][d] > best) {
                    best = all[o + 1][d];
                    fine_t = t;
                    fine_d = d;
                }
            }
        }
        // A parabola through the best offset and the ones beside it places the start inside a block.
        float frac = 0.0f;
        if (fine_t > 0 && fine_t < 2 * span + 2) {
            for (int o = -1; o <= 1; ++o) {
                float v[1];
                fast_metric(zre, zim, tones, sps, fine_t + o, &dfs[fine_d], 1, rate_d, v);
                at[o + 1] = v[0];
            }
            const float denom = at[0] - 2.0f * at[1] + at[2];
            if (denom < 0.0f) frac = 0.5f * (at[0] - at[2]) / denom;
            if (frac > 0.5f) frac = 0.5f;
            if (frac < -0.5f) frac = -0.5f;
        }
        metric = best;
        f = f0 + dfs[fine_d];
        start = origin + (int)lround(((double)fine_t + frac) * ASUB_DECIM);
        asub_free(zre);
        asub_free(zim);
    }

    const int64_t clock1 = p->clock_us != NULL ? p->clock_us() : 0;
    uint32_t* phase = tone_turns(tones, n_spsym);
    const int64_t clock2 = p->clock_us != NULL ? p->clock_us() : 0;
    const int nb = n_wave / ASUB_ENV_BLOCK;
    float* bre = (float*)asub_zalloc(sizeof(float) * (size_t)nb);
    float* bim = (float*)asub_zalloc(sizeof(float) * (size_t)nb);
    float* bin = (float*)asub_zalloc(sizeof(float) * (size_t)nb);
    float* work = (float*)asub_alloc(sizeof(float) * (size_t)(nb + 1));
    if (phase == NULL || bre == NULL || bim == NULL || bin == NULL || work == NULL) {
        asub_free(phase);
        asub_free(bre);
        asub_free(bim);
        asub_free(bin);
        asub_free(work);
        return 0;
    }
    const uint32_t carrier = turns(f / rate);
    uint32_t ph = 0;
    for (int k = 0; k < n_wave; ++k) {
        const int n = start + k;
        phase[k] += ph;  // now the whole reference phase
        ph += carrier;
        if (n < 0 || n >= count) continue;
        const int b = k / ASUB_ENV_BLOCK;
        bre[b] += x[n] * tcos(phase[k]);
        bim[b] -= x[n] * tsin(phase[k]);
        bin[b] += 1.0f;
    }
    int half = (int)(p->window_symbols * (n_spsym / ASUB_ENV_BLOCK) / 4.0f);
    if (half < 1) half = 1;
    smooth_f(bre, nb, half, work);
    smooth_f(bim, nb, half, work);
    smooth_f(bin, nb, half, work);
    for (int b = 0; b < nb; ++b) {
        const float scale = bin[b] > 0.0f ? 2.0f / bin[b] : 0.0f;
        bre[b] *= scale;
        bim[b] *= scale;
    }
    float before = 0.0f, after = 0.0f, taken = 0.0f;
    for (int k = 0; k < n_wave; ++k) {
        const int n = start + k;
        if (n < 0 || n >= count) continue;
        // The envelope between block centres, held at the first and last.
        float pos = ((float)k - 0.5f * (ASUB_ENV_BLOCK - 1)) / ASUB_ENV_BLOCK;
        if (pos < 0.0f) pos = 0.0f;
        if (pos > (float)(nb - 1)) pos = (float)(nb - 1);
        int b = (int)pos;
        if (b > nb - 2) b = nb - 2;
        const float w = pos - (float)b;
        const float er = bre[b] + w * (bre[b + 1] - bre[b]);
        const float ei = bim[b] + w * (bim[b + 1] - bim[b]);
        const float s = er * tcos(phase[k]) - ei * tsin(phase[k]);
        before += x[n] * x[n];
        x[n] -= s;
        after += x[n] * x[n];
        taken += s * s;
    }
    if (fit != NULL) {
        fit->freq_hz = (float)f;
        fit->time_s = (float)start / rate;
        fit->metric = metric;
        fit->signal_power = taken / n_wave;
        fit->refine_us = clock1 - clock0;
        fit->phase_us = clock2 - clock1;
        fit->envelope_us = (p->clock_us != NULL ? p->clock_us() : 0) - clock2;
        fit->removed_db = (before > 0.0f && after > 0.0f) ? 10.0f * log10f(before / after) : 0.0f;
    }
    asub_free(phase);
    asub_free(bre);
    asub_free(bim);
    asub_free(bin);
    asub_free(work);
    return 1;
}
