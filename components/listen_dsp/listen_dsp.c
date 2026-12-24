// Listen's receive DSP: see listen_dsp.h. Written from the textbook forms (a radix-2 transform, a Hann window,
// a peak-following gain, G.711's mu-law).

#include "listen_dsp.h"

#include <math.h>
#include <string.h>

#include "iq_kaiser.h"

#define TWO_PI 6.283185307179586

// ---- The waterfall ----------------------------------------------------------------------------------------------

void listen_spectrum_init(listen_spectrum_t* s, uint32_t rate_hz, bool negate_q, uint32_t rows_per_second)
{
    s->rate_hz = rate_hz;
    s->negate_q = negate_q;
    const uint32_t period = rows_per_second ? rate_hz / rows_per_second : LISTEN_FFT_SIZE;
    s->period = period < LISTEN_FFT_SIZE ? LISTEN_FFT_SIZE : period;
    s->pos = 0;
    s->ready = false;
    for (int k = 0; k < LISTEN_FFT_SIZE / 2; ++k) {
        s->cos_table[k] = (float)cos(TWO_PI * k / LISTEN_FFT_SIZE);
        s->sin_table[k] = (float)sin(TWO_PI * k / LISTEN_FFT_SIZE);
    }
}

bool listen_spectrum_feed(listen_spectrum_t* s, const float* iq, size_t frames)
{
    if (s->ready) {
        return true;  // held until its row is made; the stream goes by
    }
    const float q_sign = s->negate_q ? -1.0f : 1.0f;
    for (size_t i = 0; i < frames; ++i) {
        if (s->pos < LISTEN_FFT_SIZE) {
            s->re[s->pos] = iq[2 * i];
            s->im[s->pos] = q_sign * iq[2 * i + 1];
        }
        ++s->pos;
        if (s->pos == LISTEN_FFT_SIZE) {
            s->ready = true;
            // The rest of this call's frames are dropped with the block held: at most a packet's.
            return true;
        }
        if (s->pos >= s->period) {
            s->pos = 0;
        }
    }
    return false;
}

// In place: the Hann window, then an iterative radix-2 transform, then each bin's power into re[].
static void transform(listen_spectrum_t* s)
{
    const int n = LISTEN_FFT_SIZE;
    float* re = s->re;
    float* im = s->im;
    // Hann: 0.5 - 0.5 cos(2 pi i / N), from the transform's own table (cos(x + pi) = -cos(x)).
    for (int i = 0; i < n; ++i) {
        const float c = i < n / 2 ? s->cos_table[i] : -s->cos_table[i - n / 2];
        const float w = 0.5f - 0.5f * c;
        re[i] *= w;
        im[i] *= w;
    }
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            const float tr = re[i], ti = im[i];
            re[i] = re[j];
            im[i] = im[j];
            re[j] = tr;
            im[j] = ti;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const int half = len >> 1;
        const int step = n / len;
        for (int start = 0; start < n; start += len) {
            for (int k = 0; k < half; ++k) {
                const float wr = s->cos_table[k * step];
                const float wi = -s->sin_table[k * step];
                const int a = start + k, b = a + half;
                const float xr = re[b] * wr - im[b] * wi;
                const float xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
            }
        }
    }
    // A full-scale tone on a bin reads 1: the window's sum is N / 2.
    const float scale = 2.0f / (float)n;
    for (int i = 0; i < n; ++i) {
        const float r = re[i] * scale, m = im[i] * scale;
        re[i] = r * r + m * m;
    }
}

bool listen_spectrum_row(listen_spectrum_t* s, int32_t lo_hz, int32_t hi_hz, uint8_t* row, int bins)
{
    if (!s->ready || !row || bins < 1 || bins > LISTEN_ROW_BINS_MAX || hi_hz <= lo_hz) {
        return false;
    }
    if (s->pos == LISTEN_FFT_SIZE) {
        transform(s);
        ++s->pos;  // transformed: re[] is now power, and a second view reads it as it is
    }
    const int n = LISTEN_FFT_SIZE;
    const double bin_hz = (double)s->rate_hz / n;
    const double span = (double)hi_hz - (double)lo_hz;
    for (int j = 0; j < bins; ++j) {
        // The transform's bins whose centres fall in this byte's share of the span; the nearest where none does.
        const double f0 = lo_hz + span * j / bins;
        const double f1 = lo_hz + span * (j + 1) / bins;
        int k0 = (int)ceil(f0 / bin_hz);
        int k1 = (int)ceil(f1 / bin_hz) - 1;
        if (k1 < k0) {
            k0 = k1 = (int)lround((f0 + f1) / 2.0 / bin_hz);
        }
        if (k0 < -n / 2 || k1 >= n / 2) {
            row[j] = 0;
            continue;
        }
        float power = 0.0f;
        for (int k = k0; k <= k1; ++k) {
            const float p = s->re[k < 0 ? k + n : k];
            power = p > power ? p : power;
        }
        float steps = 0.0f;
        if (power > 0.0f) {
            steps = (10.0f * log10f(power) - LISTEN_ROW_FLOOR_DB) * LISTEN_ROW_STEPS_PER_DB;
        }
        row[j] = steps <= 0.0f ? 0 : steps >= 255.0f ? 255 : (uint8_t)(steps + 0.5f);
    }
    return true;
}

void listen_spectrum_release(listen_spectrum_t* s)
{
    if (s->ready) {
        s->ready = false;
        s->pos = LISTEN_FFT_SIZE >= s->period ? 0 : LISTEN_FFT_SIZE;
    }
}

// ---- The audio --------------------------------------------------------------------------------------------------

// The envelope's fall: to 1/e in this long. Long enough that speech's syllables do not pump the noise up between
// them, short enough that a strong station's end does not leave the next one inaudible for long.
#define LEVEL_DECAY_S 1.5f
#define LEVEL_TARGET 0.5f       // the peak the gain aims the audio at, against the byte's full scale
#define LEVEL_FLOOR 1.0e-7f     // -140 dBFS: no gain past this, so a dead stream stays silent
#define LEVEL_RISE_S 0.0833f    // the gain's climb toward its target: to 1/e in this long
// A start is silent while the level is found: what comes first is not the signal (the radio still moving to the
// band, the filters filling), and a level taken from it would hold the audio down for seconds, at the
// envelope's fall. So this long is passed over, and the peak of this long after it is the level begun with.
#define LEVEL_PASS_S 0.1f
#define LEVEL_FIND_S 0.1f

uint32_t listen_audio_rate_hz(uint8_t side)
{
    return side == LISTEN_SIDE_AM ? LISTEN_AM_RATE_HZ : LISTEN_AUDIO_RATE_HZ;
}

// ---- The wide channel -------------------------------------------------------------------------------------------

#define WIDE_ATTENUATION_DB 60.0
#define WIDE_KEEP_HZ 5000.0     // what the halvings keep clear of aliases, each side of the carrier
#define WIDE_HIGHPASS_HZ 60.0   // under the audio's low edge: the carrier is at 0 Hz, or a few off it

// The loop, a second-order one of the textbook kind (a proportional and an integral path), by its natural
// frequency and damping. 25 Hz: under the audio's low edge, so what it follows is the carrier and not the
// programme, and wide enough to pull a carrier 150 Hz off in a fraction of a second.
#define PLL_NATURAL_HZ 25.0
#define PLL_DAMPING 0.7071
#define PLL_RANGE_HZ 300.0      // the carrier is looked for this far each side of the dial
#define PLL_NEAR_HZ 150.0       // the loop steers by what is within about this of where it holds the carrier
#define PLL_LEAK_S 1.0          // unlocked, the loop's frequency falls back to the dial's in this long
#define PLL_AVERAGE_S 0.1       // the levels the lock is judged by
#define PLL_LOCK 0.6            // locked once the carrier is this much of the channel's level,
#define PLL_UNLOCK 0.35         // and until it is under this
#define PLL_BLEND_S 0.05        // from one sideband to both, and back
// The lean: locked, each sideband's power over LEAN_OVER_HZ is kept, and once one has LEAN_ON times the
// other's the audio is the other alone, until it has under LEAN_OFF times. Over 3 kHz because that is where the
// next station's sideband is strongest (the low end of its audio, 5 kHz away) and this one's weakest. 6 dB
// because fading alone holds the two a few dB apart for seconds; and a side this far under the carrier is
// nothing worth leaving.
#define LEAN_OVER_HZ 3000.0
#define LEAN_AVERAGE_S 0.5
#define LEAN_ON 4.0f
#define LEAN_OFF 2.0f
#define LEAN_LEAST 0.03f        // of the carrier, as an amplitude: -30 dBc
#define LEAN_BLEND_S 0.2
#define LEAN_HOLD_S 5.0         // a lean lasts this long past the last sign of its cause: a programme has pauses
// Locked, the gain's level is not let under this much of the carrier: half is what the detector makes of a
// fully modulated station, and a programme is rarely over 70% of that. So a pause in it does not bring the
// noise up, and the gain follows the carrier through a fade, as an AM receiver's does.
#define CARRIER_LEVEL 0.35f
#define NCO_RESYNC 256

static bool wide_init(listen_wide_t* w, uint32_t rate_hz, bool negate_q, int32_t carrier_hz)
{
    memset(w, 0, sizeof *w);
    if (rate_hz <= LISTEN_AM_RATE_HZ || rate_hz % LISTEN_AM_RATE_HZ != 0) {
        return false;
    }
    const uint32_t ratio = rate_hz / LISTEN_AM_RATE_HZ;
    int stages = 0;
    while ((1u << stages) < ratio) {
        ++stages;
    }
    if ((1u << stages) != ratio || stages > LISTEN_WIDE_STAGES_MAX) {
        return false;
    }
    if (fabs((double)carrier_hz) + WIDE_KEEP_HZ > rate_hz / 2.0) {
        return false;
    }
    w->rate_hz = rate_hz;
    w->negate_q = negate_q;
    w->stages = stages;
    const double beta = iq_kaiser_beta(WIDE_ATTENUATION_DB);

    // Each halving passes the carrier's WIDE_KEEP_HZ and stops what would alias onto it.
    double stage_rate = rate_hz;
    for (int s = 0; s < stages; ++s) {
        int taps = iq_kaiser_taps(WIDE_ATTENUATION_DB, (stage_rate / 2.0 - 2.0 * WIDE_KEEP_HZ) / stage_rate);
        while (taps % 4 != 3) {
            ++taps;
        }
        if (taps > LISTEN_WIDE_HALFBAND_TAPS_MAX) {
            return false;
        }
        listen_halfband_t* h = &w->halfband[s];
        const int sides = (taps + 1) / 4;
        double sum = iq_kaiser_sinc(0, taps, 0.25, beta);
        for (int j = 0; j < sides; ++j) {
            sum += 2.0 * iq_kaiser_sinc(2 * j + 1, taps, 0.25, beta);
        }
        h->taps = taps;
        h->center = (float)(iq_kaiser_sinc(0, taps, 0.25, beta) / sum);
        for (int j = 0; j < sides; ++j) {
            h->side[j] = (float)(iq_kaiser_sinc(2 * j + 1, taps, 0.25, beta) / sum);
        }
        stage_rate /= 2.0;
    }

    // The sideband: the audio's band, L to H above the carrier, is moved to sit about 0 Hz, low-passed to its
    // half-width P, and moved back. The other sideband's nearest part, L below the carrier, is then P + 2L from
    // the middle, where the stop band begins (iq_frontend.c has the same filter, and the reasoning, at length).
    const double fo = LISTEN_AM_RATE_HZ;
    const double half_width = (LISTEN_WIDE_HIGH_HZ - LISTEN_WIDE_LOW_HZ) / 2.0;
    const double transition = 2.0 * LISTEN_WIDE_LOW_HZ;
    const int shift = (LISTEN_WIDE_HIGH_HZ + LISTEN_WIDE_LOW_HZ) / 2;
    int taps = iq_kaiser_taps(WIDE_ATTENUATION_DB, transition / fo);
    if (taps % 2 == 0) {
        ++taps;
    }
    if (taps > LISTEN_WIDE_CHANNEL_TAPS_MAX) {
        return false;
    }
    w->channel_taps = taps;
    const double cutoff = (half_width + transition / 2.0) / fo;
    double sum = 0.0;
    for (int k = 0; k <= taps / 2; ++k) {
        const double c = iq_kaiser_sinc(k, taps, cutoff, beta);
        sum += k == 0 ? c : 2.0 * c;
    }
    for (int k = 0; k <= taps / 2; ++k) {
        w->channel[k] = (float)(iq_kaiser_sinc(k, taps, cutoff, beta) / sum);
    }
    // Both sidebands: the same length, passing to the audio's top and stopping where the sideband's filter does.
    const double dsb_cutoff = (LISTEN_WIDE_HIGH_HZ + LISTEN_WIDE_LOW_HZ) / fo;
    sum = 0.0;
    for (int k = 0; k <= taps / 2; ++k) {
        const double c = iq_kaiser_sinc(k, taps, dsb_cutoff, beta);
        sum += k == 0 ? c : 2.0 * c;
    }
    for (int k = 0; k <= taps / 2; ++k) {
        w->dsb[k] = (float)(iq_kaiser_sinc(k, taps, dsb_cutoff, beta) / sum);
    }
    for (int m = 0; m < LISTEN_WIDE_SHIFT_PERIOD; ++m) {
        const double angle = TWO_PI * (double)((m * shift) % LISTEN_AM_RATE_HZ) / fo;
        w->shift_cos[m] = (float)cos(angle);
        w->shift_sin[m] = (float)sin(angle);
    }

    // A Butterworth high-pass (the Audio EQ Cookbook's): b0, -2 b0, b0 over 1, a1, a2.
    const double w0 = TWO_PI * WIDE_HIGHPASS_HZ / fo;
    const double alpha = sin(w0) / (2.0 * 0.7071067811865476);
    const double a0 = 1.0 + alpha;
    w->hp_b0 = (float)((1.0 + cos(w0)) / 2.0 / a0);
    w->hp_a1 = (float)(-2.0 * cos(w0) / a0);
    w->hp_a2 = (float)((1.0 - alpha) / a0);

    const double natural = TWO_PI * PLL_NATURAL_HZ / fo;
    w->pll.re = 1.0f;
    w->pll_alpha = (float)(2.0 * PLL_DAMPING * natural);
    w->pll_beta = (float)(natural * natural);
    w->pll_omega_max = (float)(TWO_PI * PLL_RANGE_HZ / fo);
    w->pll_leak = (float)(1.0 - 1.0 / (PLL_LEAK_S * fo));
    w->near_step = (float)(1.0 - exp(-TWO_PI * PLL_NEAR_HZ / fo));
    w->average = (float)(1.0 / (PLL_AVERAGE_S * fo));
    w->both_step = (float)(1.0 / (PLL_BLEND_S * fo));
    {
        const double l0 = TWO_PI * LEAN_OVER_HZ / fo;
        const double la = sin(l0) / (2.0 * 0.7071067811865476), l_a0 = 1.0 + la;
        w->lean_b0 = (float)((1.0 + cos(l0)) / 2.0 / l_a0);
        w->lean_a1 = (float)(-2.0 * cos(l0) / l_a0);
        w->lean_a2 = (float)((1.0 - la) / l_a0);
        w->lean_average = (float)(1.0 / (LEAN_AVERAGE_S * fo));
        w->lean_step = (float)(1.0 / (LEAN_BLEND_S * fo));
        w->lean_hold_all = (uint32_t)(LEAN_HOLD_S * fo);
        w->lean_wait_all = (uint32_t)(4.0 * LEAN_AVERAGE_S * fo);
        w->lean_wait = w->lean_wait_all;
    }

    // The mixer brings the carrier to 0 Hz. A negative frequency wraps, which unsigned arithmetic does exactly.
    w->nco_step = (uint32_t)(int64_t)llround((double)carrier_hz / rate_hz * 4294967296.0);
    const double step_angle = -TWO_PI * (double)(int32_t)w->nco_step / 4294967296.0;
    w->nco_rotate.re = (float)cos(step_angle);
    w->nco_rotate.im = (float)sin(step_angle);
    return true;
}

// Pushes one sample; true, with *out set, on every second one.
static bool wide_halfband_push(listen_halfband_t* h, iq_frontend_complex_t x, iq_frontend_complex_t* out)
{
    const int n = h->taps;
    h->line[h->pos] = x;
    h->line[h->pos + n] = x;
    h->pos = h->pos + 1 == n ? 0 : h->pos + 1;
    h->skip ^= 1;
    if (h->skip) {
        return false;
    }
    // line[pos .. pos + n - 1] is oldest to newest.
    const iq_frontend_complex_t* w = &h->line[h->pos];
    const int mid = (n - 1) / 2;
    float re = h->center * w[mid].re;
    float im = h->center * w[mid].im;
    for (int j = 0; j < (n + 1) / 4; ++j) {
        const int d = 2 * j + 1;
        re += h->side[j] * (w[mid - d].re + w[mid + d].re);
        im += h->side[j] * (w[mid - d].im + w[mid + d].im);
    }
    out->re = re;
    out->im = im;
    return true;
}

// One frame of the stream in; true, with the carrier's 12 kHz of it in *out, once in every 2^stages.
static bool wide_push(listen_wide_t* w, float in_i, float in_q, iq_frontend_complex_t* out)
{
    if (w->negate_q) {
        in_q = -in_q;
    }
    if (w->count % NCO_RESYNC == 0) {
        const uint32_t phase = (uint32_t)(w->count * w->nco_step);
        const double angle = -TWO_PI * (double)phase / 4294967296.0;
        w->nco.re = (float)cos(angle);
        w->nco.im = (float)sin(angle);
    }
    const iq_frontend_complex_t p = w->nco;
    iq_frontend_complex_t x = {in_i * p.re - in_q * p.im, in_i * p.im + in_q * p.re};
    w->nco.re = p.re * w->nco_rotate.re - p.im * w->nco_rotate.im;
    w->nco.im = p.re * w->nco_rotate.im + p.im * w->nco_rotate.re;
    ++w->count;
    for (int s = 0; s < w->stages; ++s) {
        if (!wide_halfband_push(&w->halfband[s], x, &x)) {
            return false;
        }
    }
    *out = x;
    return true;
}

// One sample of the carrier's 12 kHz in, one of audio out.
static float wide_detect(listen_wide_t* w, iq_frontend_complex_t x)
{
    // The loop. v is the channel turned by what the loop holds of the carrier's phase: locked, the carrier is
    // v's real part and its imaginary part is the error, taken against the channel's own level so that a
    // carrier in a fade moves the loop little and it coasts through. That level is of what the audio's own
    // width holds (the low-passed real part, below), not of the whole 12 kHz: the next station's carrier,
    // 5 kHz away and stronger than this one's, is in the 12 kHz, and counted there it kept the loop from
    // ever being called locked. The error is read from v low-passed to
    // the carrier's neighbourhood: the beat of anything else in the channel (a sideband with no carrier, the
    // next station's carrier) against the loop has a small steady part, which a loop with an integrator would
    // follow, slowly, all the way to its range's edge.
    const iq_frontend_complex_t p = w->pll;
    const iq_frontend_complex_t v = {x.re * p.re - x.im * p.im, x.re * p.im + x.im * p.re};
    w->carrier += (v.re - w->carrier) * w->average;
    w->near.re += (v.re - w->near.re) * w->near_step;
    w->near.im += (v.im - w->near.im) * w->near_step;
    float error = w->amp > 1.0e-12f ? w->near.im / w->amp : 0.0f;
    error = error > 1.0f ? 1.0f : error < -1.0f ? -1.0f : error;
    if (w->locked ? w->carrier < PLL_UNLOCK * w->amp : w->carrier > PLL_LOCK * w->amp) {
        w->locked = !w->locked;
    }
    w->pll_omega += w->pll_beta * error;
    if (!w->locked) {
        w->pll_omega *= w->pll_leak;  // with nothing to follow, back toward the dial
    }
    w->pll_omega = w->pll_omega > w->pll_omega_max ? w->pll_omega_max
                   : w->pll_omega < -w->pll_omega_max ? -w->pll_omega_max : w->pll_omega;
    // Turn the phasor back by the step: e^{-j d}, d under a fifth of a radian, by its series, and its length
    // held at 1 by a step of Newton's.
    const float d = w->pll_omega + w->pll_alpha * error;
    const float dc = 1.0f - d * d * (0.5f - d * d / 24.0f), ds = d * (1.0f - d * d / 6.0f);
    float re = p.re * dc + p.im * ds, im = p.im * dc - p.re * ds;
    const float fix = 1.5f - 0.5f * (re * re + im * im);
    w->pll.re = re * fix;
    w->pll.im = im * fix;

    // The upper sideband of v: down by the shift, so the audio's band sits about 0 Hz, low-passed, and back up
    // by the shift as it was when the filter's middle sample came in, so what comes out is that sideband as it
    // stood, of the same age and phase as the low-passed real part beside it.
    const int n = w->channel_taps, mid = n / 2;
    const int m = w->shift_index;
    w->shift_index = m + 1 == LISTEN_WIDE_SHIFT_PERIOD ? 0 : m + 1;
    const float c = w->shift_cos[m], s = w->shift_sin[m];
    const iq_frontend_complex_t down = {v.re * c + v.im * s, v.im * c - v.re * s};
    w->channel_line[w->channel_pos] = down;
    w->channel_line[w->channel_pos + n] = down;
    w->dsb_line[w->channel_pos] = v.re;
    w->dsb_line[w->channel_pos + n] = v.re;
    w->channel_pos = w->channel_pos + 1 == n ? 0 : w->channel_pos + 1;
    const iq_frontend_complex_t* line = &w->channel_line[w->channel_pos];
    const float* real = &w->dsb_line[w->channel_pos];
    re = w->channel[0] * line[mid].re;
    im = w->channel[0] * line[mid].im;
    float both = w->dsb[0] * real[mid];
    for (int k = 1; k <= mid; ++k) {
        re += w->channel[k] * (line[mid - k].re + line[mid + k].re);
        im += w->channel[k] * (line[mid - k].im + line[mid + k].im);
        both += w->dsb[k] * (real[mid - k] + real[mid + k]);
    }
    const int up = (m + LISTEN_WIDE_SHIFT_PERIOD - mid % LISTEN_WIDE_SHIFT_PERIOD) % LISTEN_WIDE_SHIFT_PERIOD;
    const float upper = re * w->shift_cos[up] - im * w->shift_sin[up];
    w->amp += (fabsf(both) - w->amp) * w->average;

    // The lean. The lower sideband is what the real part holds that the upper one does not.
    const float lower = both - upper;
    const float hu = w->lean_b0 * upper + w->lean_u1, hl = w->lean_b0 * lower + w->lean_l1;
    w->lean_u1 = -2.0f * w->lean_b0 * upper - w->lean_a1 * hu + w->lean_u2;
    w->lean_u2 = w->lean_b0 * upper - w->lean_a2 * hu;
    w->lean_l1 = -2.0f * w->lean_b0 * lower - w->lean_a1 * hl + w->lean_l2;
    w->lean_l2 = w->lean_b0 * lower - w->lean_a2 * hl;
    w->over_upper += (hu * hu - w->over_upper) * w->lean_average;
    w->over_lower += (hl * hl - w->over_lower) * w->lean_average;
    if (!w->locked) {
        w->lean_to = 0;
        w->lean_hold = 0;
        w->lean_wait = w->lean_wait_all;
    } else if (w->lean_wait != 0) {
        w->lean_wait--;  // the averages are not yet of the locked channel
    } else {
        const float least = LEAN_LEAST * w->carrier * LEAN_LEAST * w->carrier;
        const float more = w->over_upper > w->over_lower ? w->over_upper : w->over_lower;
        const float less = w->over_upper > w->over_lower ? w->over_lower : w->over_upper;
        if (more > LEAN_ON * less && more > least) {
            w->lean_to = w->over_upper > w->over_lower ? -1 : 1;
            w->lean_hold = w->lean_hold_all;
        } else if (w->lean_hold != 0) {
            w->lean_hold--;
        } else if (more < LEAN_OFF * less || more < least) {
            w->lean_to = 0;
        }
    }
    w->lean += w->lean < (float)w->lean_to ? w->lean_step : w->lean > (float)w->lean_to ? -w->lean_step : 0.0f;
    w->lean = fabsf(w->lean - (float)w->lean_to) < w->lean_step ? (float)w->lean_to : w->lean;
    // Each sideband alone is as loud as half the real part, so neither the lock nor the lean is a step.
    const float one = w->lean > 0.0f ? upper : lower, share = fabsf(w->lean);
    const float locked_audio = 0.5f * both + share * (one - 0.5f * both);

    w->both += w->locked ? w->both_step : -w->both_step;
    w->both = w->both > 1.0f ? 1.0f : w->both < 0.0f ? 0.0f : w->both;
    const float audio = upper + w->both * (locked_audio - upper);
    // The high-pass, transposed direct form II.
    const float y = w->hp_b0 * audio + w->hp_z1;
    w->hp_z1 = -2.0f * w->hp_b0 * audio - w->hp_a1 * y + w->hp_z2;
    w->hp_z2 = w->hp_b0 * audio - w->hp_a2 * y;
    return y;
}

// ---- The audio's two channels, and its level --------------------------------------------------------------------

bool listen_audio_init(listen_audio_t* a, uint32_t rate_hz, bool negate_q, int32_t carrier_hz, uint8_t side)
{
    if (side >= LISTEN_SIDES) {
        return false;
    }
    if (side == LISTEN_SIDE_AM) {
        if (!wide_init(&a->wide, rate_hz, negate_q, carrier_hz)) {
            return false;
        }
    } else {
        // The front end's channel is the upper sideband of whatever sits 1,500 Hz below its centre. The lower
        // sideband is the upper one of the stream mirrored about 0 Hz, which is the stream with Q's sign turned.
        const bool lower = side == LISTEN_SIDE_LOWER;
        iq_frontend_config_t config = {0};
        config.input_rate_hz = rate_hz;
        config.output_rate_hz = LISTEN_AUDIO_RATE_HZ;
        config.center_hz = (lower ? -(double)carrier_hz : (double)carrier_hz) + 1500.0;
        config.negate_q = lower ? !negate_q : negate_q;
        if (iq_frontend_init(&a->frontend, &config) != IQ_FRONTEND_OK) {
            return false;
        }
    }
    const float fs = (float)listen_audio_rate_hz(side);
    a->envelope = 0.0f;
    a->decay = expf(-1.0f / (LEVEL_DECAY_S * fs));
    a->rise = 1.0f / (LEVEL_RISE_S * fs);
    a->find = (uint32_t)(LEVEL_FIND_S * fs);
    a->gain = 0.0f;
    a->settle = (uint32_t)((LEVEL_PASS_S + LEVEL_FIND_S) * fs);
    a->negate_q = negate_q;
    a->side = side;
    a->rate_hz = rate_hz;
    a->carrier_hz = carrier_hz;
    return true;
}

bool listen_audio_retune(listen_audio_t* a, int32_t carrier_hz)
{
    // The channel is designed again where it now sits: its filters start empty, a few milliseconds of
    // nothing. In place, since a copy of it is more than a task's stack.
    const float envelope = a->envelope, gain = a->gain;
    const uint32_t settle = a->settle;
    const uint32_t rate_hz = a->rate_hz;
    const int32_t was_hz = a->carrier_hz;
    const bool negate_q = a->negate_q;
    const uint8_t side = a->side;
    const bool ok = listen_audio_init(a, rate_hz, negate_q, carrier_hz, side);
    if (!ok) {
        listen_audio_init(a, rate_hz, negate_q, was_hz, side);
    }
    // Within the audio's own width the signal heard is still in it, and its level carries over. Further is
    // another signal, whose level has nothing to do with this one's: it is found afresh.
    const int32_t moved_hz = carrier_hz > was_hz ? carrier_hz - was_hz : was_hz - carrier_hz;
    if (!ok || moved_hz <= LISTEN_AUDIO_TURN_HZ) {
        a->envelope = envelope;
        a->gain = gain;
        a->settle = settle;
    }
    return ok;
}

void listen_audio_settle(listen_audio_t* a)
{
    a->envelope = 0.0f;
    a->gain = 0.0f;
    a->settle = (uint32_t)((LEVEL_PASS_S + LEVEL_FIND_S) * (float)listen_audio_rate_hz(a->side));
}

size_t listen_audio_capacity(const listen_audio_t* a, size_t frames)
{
    return frames / (a->rate_hz / listen_audio_rate_hz(a->side)) + 1;
}

// Levels one sample of audio and compands it.
static uint8_t level_byte(listen_audio_t* a, float x)
{
    const float mag = fabsf(x);
    if (a->settle != 0) {
        a->settle--;
        a->envelope = a->settle < a->find && mag > a->envelope ? mag : a->envelope;
        return listen_ulaw_encode(0);
    }
    a->envelope = mag > a->envelope ? mag : a->envelope * a->decay;
    const float want = LEVEL_TARGET / (a->envelope > LEVEL_FLOOR ? a->envelope : LEVEL_FLOOR);
    // Down at once, so a loud start is not clipped; up slowly, so the change is not heard as a click.
    a->gain = want < a->gain || a->gain == 0.0f ? want : a->gain + (want - a->gain) * a->rise;
    float y = x * a->gain * 32767.0f;
    y = y > 32767.0f ? 32767.0f : y < -32767.0f ? -32767.0f : y;
    return listen_ulaw_encode((int16_t)y);
}

int listen_audio_process(listen_audio_t* a, const float* iq, size_t frames, uint8_t* ulaw, size_t cap)
{
    if (cap < listen_audio_capacity(a, frames)) {
        return -1;
    }
    int written = 0;
    if (a->side == LISTEN_SIDE_AM) {
        iq_frontend_complex_t x;
        for (size_t i = 0; i < frames; ++i) {
            if (wide_push(&a->wide, iq[2 * i], iq[2 * i + 1], &x)) {
                const float y = wide_detect(&a->wide, x);
                const float least = a->wide.locked ? CARRIER_LEVEL * a->wide.carrier : 0.0f;
                a->envelope = a->envelope < least ? least : a->envelope;
                ulaw[written++] = level_byte(a, y);
            }
        }
        return written;
    }
    float pcm[64];
    const size_t most = sizeof pcm / sizeof pcm[0];
    // A piece at a time, each small enough that its audio fits pcm[] whatever the rate.
    const size_t ratio = a->rate_hz / LISTEN_AUDIO_RATE_HZ;
    const size_t piece = (most - 2) * ratio;
    for (size_t at = 0; at < frames; at += piece) {
        const size_t take = frames - at < piece ? frames - at : piece;
        const int got = iq_frontend_process(&a->frontend, iq + 2 * at, take, pcm, most);
        for (int i = 0; i < got; ++i) {
            ulaw[written++] = level_byte(a, pcm[i]);
        }
    }
    return written;
}

bool listen_audio_locked(const listen_audio_t* a)
{
    return a->side == LISTEN_SIDE_AM && a->wide.locked;
}

int listen_audio_lean(const listen_audio_t* a)
{
    return a->side == LISTEN_SIDE_AM ? a->wide.lean_to : 0;
}

float listen_audio_level_db(const listen_audio_t* a)
{
    return a->envelope > 1.0e-10f ? 20.0f * log10f(a->envelope) : -200.0f;
}

// G.711 mu-law: a sign, a 3-bit segment and a 4-bit step, all inverted on the wire.
uint8_t listen_ulaw_encode(int16_t sample)
{
    const int bias = 0x84, clip = 32635;
    int x = sample;
    const int sign = x < 0 ? 0x80 : 0;
    x = x < 0 ? -x : x;
    x = x > clip ? clip : x;
    x += bias;
    int segment = 7;
    for (int mask = 0x4000; segment > 0 && !(x & mask); mask >>= 1) {
        --segment;
    }
    const int step = (x >> (segment + 3)) & 0x0F;
    return (uint8_t)~(sign | (segment << 4) | step);
}

int16_t listen_ulaw_decode(uint8_t byte)
{
    const int u = (uint8_t)~byte;
    const int segment = (u >> 4) & 0x07;
    const int step = u & 0x0F;
    const int x = (((step << 3) + 0x84) << segment) - 0x84;
    return (int16_t)((u & 0x80) ? -x : x);
}
