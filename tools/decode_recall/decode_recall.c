// Host CLI for the recall harness (docs/architecture/decode.md). Decodes one or more WAVs with the firmware's decode steps
// (bench_run_slot) and prints one jt9-style line per message. A 12 kHz WAV is
// low-pass filtered and decimated to 6 kHz here; that filter is not the firmware's
// I/Q front end. `--synth` writes the tier-1 AWGN grid.

#include <getopt.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_subtract.h"
#include "bench_core.h"
#include "decode_limits.h"
#include "decode_subtract.h"
#include "common/wave.h"
#include "ft8/constants.h"
#include "ft8/encode.h"
#include "ft8/message.h"

void synth_gfsk(const uint8_t* symbols, int n_sym, float f0, float symbol_bt,
                 float symbol_period, int signal_rate, float* signal);

#define DECIM_FROM 12000
#define DECIM_TAPS 1023

static int64_t clock_us(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}

static void on_message(void* context, const char* text, float freq_hz, float time_s, int snr)
{
    (void)context;
    printf("000000 %3d %+5.2f %4.0f ~ %s\n", snr, time_s, freq_hz, text);
}

// --audio-rounds: decode, take every new message out of the audio (audio_subtract.c), decode what is left.
#define ROUND_MAX_MESSAGES 256
static int g_audio_rounds;
static int g_audio_verbose;
static int g_partner_candidates;  // --partner-candidates: the window search's cap. 0 = the configuration's
static AsubParams g_asub = { .refine = 1, .time_bias_s = -0.155f, .time_span_s = 0.08f, .freq_span_hz = 4.0f, .window_symbols = 2.0f };

typedef struct {
    char text[FTX_MAX_MESSAGE_LENGTH];
    float freq_hz;
    float time_s;
    int snr;
} RoundMessage;

typedef struct {
    RoundMessage messages[ROUND_MAX_MESSAGES];
    int count;
    int first_new;  // messages from this index on are this round's
    int quiet;      // 1 = collect only; 0 = print each new message as on_message() does
    const char* want;  // partner test: the message looked for
    int found;
} RoundList;

static void on_round_message(void* context, const char* text, float freq_hz, float time_s, int snr)
{
    RoundList* list = (RoundList*)context;
    if (list->want != NULL && strcmp(list->want, text) == 0) list->found = 1;
    for (int i = 0; i < list->count; ++i) {
        if (strcmp(list->messages[i].text, text) == 0) return;
    }
    if (list->count >= ROUND_MAX_MESSAGES) return;
    RoundMessage* m = &list->messages[list->count++];
    snprintf(m->text, sizeof(m->text), "%s", text);
    m->freq_hz = freq_hz;
    m->time_s = time_s;
    m->snr = snr;
    if (!list->quiet) on_message(NULL, text, freq_hz, time_s, snr);
}

static int by_snr_desc(const void* a, const void* b)
{
    return ((const RoundMessage*)b)->snr - ((const RoundMessage*)a)->snr;
}

static uint16_t read_u16(const uint8_t* p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t read_u32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// 16-bit mono PCM. Extra RIFF chunks are skipped.
static int16_t* read_wav(const char* path, int* rate, size_t* count)
{
    FILE* file = fopen(path, "rb");
    if (file == NULL) return NULL;
    uint8_t header[12];
    if (fread(header, 1, 12, file) != 12 || memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
        fclose(file);
        return NULL;
    }
    int fmt_rate = 0;
    int16_t* samples = NULL;
    size_t n = 0;
    for (;;) {
        uint8_t chunk[8];
        if (fread(chunk, 1, 8, file) != 8) break;
        uint32_t size = read_u32(chunk + 4);
        if (memcmp(chunk, "fmt ", 4) == 0) {
            uint8_t fmt[16];
            if (size < 16 || fread(fmt, 1, 16, file) != 16) break;
            if (read_u16(fmt) != 1 || read_u16(fmt + 2) != 1 || read_u16(fmt + 14) != 16) {
                fclose(file);
                return NULL;
            }
            fmt_rate = (int)read_u32(fmt + 4);
            if (size > 16 && fseek(file, (long)(size - 16), SEEK_CUR) != 0) break;
        } else if (memcmp(chunk, "data", 4) == 0) {
            n = size / 2;
            samples = (int16_t*)malloc(n * sizeof(int16_t));
            if (samples == NULL || fread(samples, sizeof(int16_t), n, file) != n) {
                free(samples);
                fclose(file);
                return NULL;
            }
            break;
        } else if (fseek(file, (long)(size + (size & 1)), SEEK_CUR) != 0) {
            break;
        }
    }
    fclose(file);
    if (samples == NULL || fmt_rate <= 0) {
        free(samples);
        return NULL;
    }
    *rate = fmt_rate;
    *count = n;
    return samples;
}

// Blackman-Harris low-pass, cutoff 2900 Hz, then keep every other sample.
// Group delay is compensated by centring the window on the kept sample.
static int16_t* decimate_12k_to_6k(const int16_t* in, size_t in_count, size_t* out_count)
{
    static float taps[DECIM_TAPS];
    static int ready = 0;
    if (!ready) {
        const double fc = 2900.0 / DECIM_FROM;
        const int mid = (DECIM_TAPS - 1) / 2;
        double sum = 0.0;
        for (int n = 0; n < DECIM_TAPS; ++n) {
            double k = (double)n - mid;
            double sinc = (k == 0.0) ? 2.0 * fc : sin(2.0 * M_PI * fc * k) / (M_PI * k);
            double phase = 2.0 * M_PI * n / (DECIM_TAPS - 1);
            double window = 0.35875 - 0.48829 * cos(phase) + 0.14128 * cos(2.0 * phase) - 0.01168 * cos(3.0 * phase);
            taps[n] = (float)(sinc * window);
            sum += taps[n];
        }
        for (int n = 0; n < DECIM_TAPS; ++n) taps[n] = (float)(taps[n] / sum);
        ready = 1;
    }
    const int mid = (DECIM_TAPS - 1) / 2;
    size_t n_out = in_count / 2;
    int16_t* out = (int16_t*)malloc(n_out * sizeof(int16_t));
    if (out == NULL) return NULL;
    for (size_t n = 0; n < n_out; ++n) {
        int center = (int)(2 * n);
        double acc = 0.0;
        for (int k = 0; k < DECIM_TAPS; ++k) {
            int idx = center + k - mid;
            if (idx >= 0 && (size_t)idx < in_count) acc += (double)taps[k] * (in[idx] / 32768.0);
        }
        if (acc > 1.0) acc = 1.0;
        if (acc < -1.0) acc = -1.0;
        out[n] = (int16_t)lrint(acc * 32767.0);
    }
    *out_count = n_out;
    return out;
}

// A path "ft4:<file>" is decoded as FT4, with FT4's search cost unless one was given; any other as the run's
// mode. One run can so mix both modes through the same decoder and helper thread, as the P4's two channels do.
// One slot's samples at the configuration's rate: a 12 kHz file decimated when that is 6 kHz. NULL on failure.
static int16_t* load_slot(const char* path, const BenchConfig* config, int* rate, size_t* count)
{
    int16_t* samples = read_wav(path, rate, count);
    if (samples == NULL) {
        fprintf(stderr, "cannot read %s\n", path);
        return NULL;
    }
    const int want = config->sample_rate > 0 ? config->sample_rate : BENCH_SAMPLE_RATE;
    if (*rate == DECIM_FROM && want == BENCH_SAMPLE_RATE) {
        int16_t* owned = decimate_12k_to_6k(samples, *count, count);
        free(samples);
        samples = owned;
        if (samples == NULL) return NULL;
        *rate = BENCH_SAMPLE_RATE;
    }
    if (*rate != want) {
        fprintf(stderr, "%s: sample rate %d, want %d\n", path, *rate, want);
        free(samples);
        return NULL;
    }
    return samples;
}

static int decode_file(const char* arg, const BenchConfig* run_config, int search_given)
{
    BenchConfig mixed = *run_config;
    const char* path = arg;
    if (strncmp(arg, "ft4:", 4) == 0) {
        path = arg + 4;
        mixed.ft4 = 1;
        if (!search_given) mixed.cost_search = DECODE_COST_SEARCH_FT4;
    }
    const BenchConfig* config = &mixed;
    int rate = 0;
    size_t count = 0;
    int16_t* samples = load_slot(path, config, &rate, &count);
    if (samples == NULL) return 1;
    printf("FILE %s\n", arg);
    BenchResult result;
    int64_t t0 = clock_us();
    if (g_audio_rounds > 0 && !config->ft4) {
        static RoundList list;
        memset(&list, 0, sizeof(list));
        float* audio = (float*)malloc(sizeof(float) * count);
        if (audio == NULL) return 1;
        for (size_t i = 0; i < count; ++i) audio[i] = samples[i];
        BenchResult total;
        memset(&total, 0, sizeof(total));
        for (int round = 0; round <= g_audio_rounds; ++round) {
            list.first_new = list.count;
            bench_run_slot(config, samples, count, clock_us, on_round_message, &list, &result);
            if (!result.ok) break;
            if (round == 0) total.candidates = result.candidates;
            total.ok = 1;
            total.find_us += result.find_us;
            total.decode_us += result.decode_us;
            total.searches += result.searches;
            total.tried += result.tried;
            total.iterations += result.iterations;
            const int fresh = list.count - list.first_new;
            int taken = 0;
            if (fresh == 0 || round == g_audio_rounds) {
                printf("ROUND %d new=%d\n", round, fresh);
                break;
            }
            // Strongest first, each fitted on what the ones before it left.
            qsort(&list.messages[list.first_new], (size_t)fresh, sizeof(RoundMessage), by_snr_desc);
            int64_t sub_t0 = clock_us();
            for (int i = list.first_new; i < list.count; ++i) {
                const RoundMessage* m = &list.messages[i];
                ftx_message_t msg;
                if (ftx_message_encode(&msg, NULL, m->text) != FTX_MESSAGE_RC_OK) continue;
                uint8_t tones[FT8_NN];
                ft8_encode(msg.payload, tones);
                AsubFit fit;
                if (!audio_subtract_one(audio, (int)count, rate, tones, m->freq_hz, m->time_s, &g_asub, &fit)) continue;
                ++taken;
                if (g_audio_verbose) {
                    printf("SUB %3d %+6.3f %7.2f dt=%+.3f df=%+.2f removed=%.2f dB  %s\n", m->snr, fit.time_s,
                           fit.freq_hz, fit.time_s - m->time_s, fit.freq_hz - m->freq_hz, fit.removed_db, m->text);
                }
            }
            printf("ROUND %d new=%d subtracted=%d subtract_ms=%lld\n", round, fresh, taken,
                   (long long)((clock_us() - sub_t0) / 1000));
            for (size_t i = 0; i < count; ++i) {
                float v = audio[i];
                if (v > 32767.0f) v = 32767.0f;
                if (v < -32768.0f) v = -32768.0f;
                samples[i] = (int16_t)lrintf(v);
            }
        }
        free(audio);
        total.decoded = list.count;
        result = total;
    } else {
        bench_run_slot(config, samples, count, clock_us, on_message, NULL, &result);
    }
    int64_t wall_ms = (clock_us() - t0) / 1000;
    free(samples);
    if (!result.ok) {
        printf("FAIL %s\n", path);
        return 1;
    }
    printf("END cand=%d dec=%d wall_ms=%lld find_ms=%lld decode_ms=%lld searches=%d tried=%d iters=%d units=%d cut=%d find_us=%lld decode_us=%lld redone=%d wasted=%d\n",
           result.candidates, result.decoded, (long long)wall_ms,
           (long long)(result.find_us / 1000), (long long)(result.decode_us / 1000), result.searches,
           result.tried, result.iterations, result.units, result.cut, (long long)result.find_us,
           (long long)result.decode_us, result.redone, result.wasted);
    return 0;
}

static uint32_t g_rng;

static float urand(void)
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return (g_rng >> 8) * (1.0f / 16777216.0f);
}

static float gauss(void)
{
    float u1 = urand();
    if (u1 < 1e-7f) u1 = 1e-7f;
    float u2 = urand();
    return sqrtf(-2.0f * logf(u1)) * cosf(2.0f * (float)M_PI * u2);
}

// One full FT8 signal in white noise. SNR is in a 2500 Hz bandwidth, WSJT-X's definition.
// The whole buffer is scaled so nothing clips; that scale does not change the SNR.
static int write_synth(const char* dir, int index, const char* message, float freq_hz, int snr_db)
{
    ftx_message_t msg;
    if (ftx_message_encode(&msg, NULL, message) != FTX_MESSAGE_RC_OK) {
        fprintf(stderr, "cannot encode %s\n", message);
        return 1;
    }
    uint8_t tones[FT8_NN];
    ft8_encode(msg.payload, tones);

    const int rate = BENCH_SAMPLE_RATE;
    const int n_signal = (int)(0.5f + FT8_NN * FT8_SYMBOL_PERIOD * rate);
    const int n_slot = (int)(0.5f + FT8_SLOT_TIME * rate);
    float* slot = (float*)calloc((size_t)n_slot, sizeof(float));
    if (slot == NULL) return 1;
    synth_gfsk(tones, FT8_NN, freq_hz, 2.0f, FT8_SYMBOL_PERIOD, rate, slot);

    double power = 0.0;
    for (int i = 0; i < n_signal; ++i) power += (double)slot[i] * slot[i];
    power /= n_signal;
    double snr_lin = pow(10.0, snr_db / 10.0);
    // Noise power in 2500 Hz equals Ps / snr. Discrete white noise spreads across fs/2.
    double sigma = sqrt(power * (double)rate / (5000.0 * snr_lin));
    g_rng = 0xC0FFEEu ^ ((uint32_t)snr_db * 131u) ^ (uint32_t)freq_hz ^ ((uint32_t)index << 16);
    float peak = 0.0f;
    for (int i = 0; i < n_slot; ++i) {
        slot[i] += gauss() * (float)sigma;
        float a = fabsf(slot[i]);
        if (a > peak) peak = a;
    }
    if (peak > 0.95f) {
        float scale = 0.95f / peak;
        for (int i = 0; i < n_slot; ++i) slot[i] *= scale;
    }

    char path[512];
    snprintf(path, sizeof(path), "%s/snr%d_f%d_%d.wav", dir, snr_db, (int)freq_hz, index);
    int rc = save_wav(slot, n_slot, rate, path);
    free(slot);
    if (rc != 0) return 1;
    printf("%d\t%d\t%s\t%s\n", snr_db, (int)freq_hz, message, path);
    return 0;
}

static int synth_grid(const char* dir)
{
    static const char* messages[] = { "CQ KB2SLO FN31", "W1AW KB2SLO R-15" };
    // Up to +20 dB so the SNR check sees strong signals; recall is solid well below that.
    static const int snrs[] = { -24, -22, -20, -18, -16, -14, -12, -10, -6, 0, 6, 12, 20 };
    // A quarter of a 3.125 Hz bin off centre, as an off-air signal is on average, so the SNR check sees
    // the scalloping its constant was fitted with (decode.md, SNR).
    static const float freqs[] = { 800.8f, 1500.8f };
    int index = 0;
    for (int m = 0; m < 2; ++m) {
        for (int s = 0; s < (int)(sizeof(snrs) / sizeof(snrs[0])); ++s) {
            for (int f = 0; f < 2; ++f) {
                if (write_synth(dir, index, messages[m], freqs[f], snrs[s]) != 0) return 1;
                ++index;
            }
        }
    }
    return 0;
}

// FT4 periods for the mixed-mode test: each 7.5 s at 6 kHz with stations at several frequencies and SNRs in
// white noise, each starting 0.5 s in, as on the air; written to DIR as ft4_<n>.wav. Deterministic.
static int synth_ft4(const char* dir)
{
    static const char* messages[] = { "CQ KB2SLO EM10", "W1AW K1ABC FN42", "K1ABC W1AW R-12", "CQ DX JA1XYZ PM95",
                                      "N0CALL KB2SLO -05", "KB2SLO N0CALL RR73" };
    static const float freqs[] = { 600.0f, 950.0f, 1300.0f, 1650.0f, 2000.0f, 2350.0f };
    static const int snrs[] = { -8, -12, -14, -6, -16, -10 };
    const int rate = BENCH_SAMPLE_RATE;
    const int n_period = (int)(0.5f + FT4_SLOT_TIME * rate);
    const int n_signal = (int)(0.5f + FT4_NN * FT4_SYMBOL_PERIOD * rate);
    const int start = rate / 2;
    float* period = (float*)calloc((size_t)n_period, sizeof(float));
    float* one = (float*)calloc((size_t)n_period, sizeof(float));
    if (period == NULL || one == NULL) return 1;
    for (int p = 0; p < 4; ++p) {
        memset(period, 0, sizeof(float) * (size_t)n_period);
        double noise_ref = 0.0;
        for (int k = 0; k < 6; ++k) {
            ftx_message_t msg;
            if (ftx_message_encode(&msg, NULL, messages[(k + p) % 6]) != FTX_MESSAGE_RC_OK) return 1;
            uint8_t tones[FT4_NN];
            ft4_encode(msg.payload, tones);
            memset(one, 0, sizeof(float) * (size_t)n_period);
            synth_gfsk(tones, FT4_NN, freqs[k] + 17.0f * (float)p, 1.0f, FT4_SYMBOL_PERIOD, rate, one + start);
            double power = 0.0;
            for (int i = 0; i < n_signal; ++i) power += (double)one[start + i] * one[start + i];
            power /= n_signal;
            // Every station scaled so the white noise below puts it at its SNR in 2500 Hz.
            const double scale = pow(10.0, snrs[(k + p) % 6] / 20.0);
            if (k == 0) noise_ref = power;
            const double gain = sqrt(noise_ref / power) * scale;
            for (int i = 0; i < n_period; ++i) period[i] += (float)(one[i] * gain);
        }
        const double sigma = sqrt(noise_ref * (double)rate / 5000.0);
        g_rng = 0xF74Bu + (uint32_t)p * 7919u;
        float peak = 0.0f;
        for (int i = 0; i < n_period; ++i) {
            period[i] += gauss() * (float)sigma;
            if (fabsf(period[i]) > peak) peak = fabsf(period[i]);
        }
        const float norm = peak > 0.95f ? 0.95f / peak : 1.0f;
        for (int i = 0; i < n_period; ++i) period[i] *= norm;
        char path[512];
        snprintf(path, sizeof(path), "%s/ft4_%d.wav", dir, p);
        if (save_wav(period, n_period, rate, path) != 0) return 1;
        printf("%s\n", path);
    }
    free(period);
    free(one);
    return 0;
}

// --partner-test (ROADMAP row kkap, first slice): a synthetic reply placed beside a strong station of a
// recorded slot, as a QSO partner's reply lands on a crowded band, and decoded three ways:
//   A  the firmware's decode;
//   B  that, then the decoded stations overlapping the reply's 50 Hz taken out of the audio and a search of
//      that part of the band alone (the reply's frequency is known: it is the partner's);
//   C  that, then every decoded station taken out and the whole band searched again, twice at most.
// The control, D: the same reply at the same level and start, alone in the slot's emptiest spectrum (the
// frequency farthest from every station three rounds of subtraction decode), by the firmware's decode.
// One PT line per trial; tools/decode_bench/score_partner.py adds them up.
#define PT_REPLY "KB2SLO K9ZZZ R-12"
#define PT_STATIONS 3
#define PT_OVERLAP_HZ 56.0f  // tone 0 this close: the two signals' 50 Hz share bins

static void to_int16(const float* in, int16_t* out, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        float v = in[i];
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        out[i] = (int16_t)lrintf(v);
    }
}

// Take out of `audio` the messages list[from..] within `near_hz` of `hz` (any when near_hz <= 0).
static int subtract_listed(float* audio, size_t count, int rate, const RoundList* list, int from, float hz,
                           float near_hz)
{
    int taken = 0;
    for (int i = from; i < list->count; ++i) {
        const RoundMessage* m = &list->messages[i];
        if (near_hz > 0.0f && fabsf(m->freq_hz - hz) >= near_hz) continue;
        ftx_message_t msg;
        if (ftx_message_encode(&msg, NULL, m->text) != FTX_MESSAGE_RC_OK) continue;
        uint8_t tones[FT8_NN];
        ft8_encode(msg.payload, tones);
        taken += audio_subtract_one(audio, (int)count, rate, tones, m->freq_hz, m->time_s, &g_asub, NULL);
    }
    return taken;
}

static int partner_test(const char* path, const BenchConfig* config)
{
    static const float offsets[] = { -22.0f, -9.0f, 3.0f, 9.0f, 22.0f };
    static const int levels[] = { -6, -12, -18, -24 };
    int rate = 0;
    size_t count = 0;
    int16_t* samples = load_slot(path, config, &rate, &count);
    if (samples == NULL) return 1;
    const int n_wave = (int)(0.5f + FT8_NN * FT8_SYMBOL_PERIOD * rate);
    float* base = (float*)malloc(sizeof(float) * count);
    float* work = (float*)malloc(sizeof(float) * count);
    float* wave = (float*)malloc(sizeof(float) * (size_t)n_wave);
    int16_t* trial = (int16_t*)malloc(sizeof(int16_t) * count);
    static RoundList first, list;
    BenchResult result;
    ftx_message_t reply;
    if (base == NULL || work == NULL || wave == NULL || trial == NULL ||
        ftx_message_encode(&reply, NULL, PT_REPLY) != FTX_MESSAGE_RC_OK) return 1;
    uint8_t reply_tones[FT8_NN];
    ft8_encode(reply.payload, reply_tones);
    for (size_t i = 0; i < count; ++i) base[i] = samples[i];

    memset(&first, 0, sizeof(first));
    first.quiet = 1;
    bench_run_slot(config, samples, count, clock_us, on_round_message, &first, &result);
    qsort(first.messages, (size_t)first.count, sizeof(RoundMessage), by_snr_desc);
    int eligible = 0;
    while (eligible < first.count && first.messages[eligible].snr >= 0) ++eligible;
    int picks[PT_STATIONS] = { 0, eligible / 2, eligible - 1 };

    // The emptiest spectrum: every station that three rounds find, then the tone-0 frequency farthest from all.
    memset(&list, 0, sizeof(list));
    list.quiet = 1;
    memcpy(work, base, sizeof(float) * count);
    memcpy(trial, samples, sizeof(int16_t) * count);
    for (int round = 0, from = 0; round < 4; ++round) {
        bench_run_slot(config, trial, count, clock_us, on_round_message, &list, &result);
        if (from == list.count) break;
        const int until = list.count;
        subtract_listed(work, count, rate, &list, from, 0.0f, 0.0f);
        from = until;
        to_int16(work, trial, count);
    }
    float clear_hz = 0.0f, clear_gap = -1.0f;
    for (float hz = 300.0f; hz <= 2700.0f; hz += 6.25f) {
        float gap = 1e9f;
        for (int i = 0; i < list.count; ++i) {
            const float d = fabsf(list.messages[i].freq_hz - hz);
            if (d < gap) gap = d;
        }
        if (gap > clear_gap) {
            clear_gap = gap;
            clear_hz = hz;
        }
    }
    g_rng = 0x5EED5EEDu;
    for (const char* c = path; *c; ++c) g_rng = g_rng * 31u + (uint8_t)*c;

    for (int pick = 0; pick < PT_STATIONS && eligible > 0; ++pick) {
        if (pick > 0 && picks[pick] == picks[pick - 1]) continue;
        const RoundMessage* station = &first.messages[picks[pick]];
        ftx_message_t msg;
        if (ftx_message_encode(&msg, NULL, station->text) != FTX_MESSAGE_RC_OK) continue;
        uint8_t tones[FT8_NN];
        ft8_encode(msg.payload, tones);
        memcpy(work, base, sizeof(float) * count);
        AsubFit fit;
        if (!audio_subtract_one(work, (int)count, rate, tones, station->freq_hz, station->time_s, &g_asub, &fit)) continue;
        for (size_t o = 0; o < sizeof(offsets) / sizeof(offsets[0]); ++o) {
            const float hz = fit.freq_hz + offsets[o];
            if (hz < 250.0f || hz > 2800.0f) continue;
            for (size_t l = 0; l < sizeof(levels) / sizeof(levels[0]); ++l) {
                // The reply: `levels[l]` dB under the station, starting within 0.3 s of it.
                const float amplitude = sqrtf(2.0f * (float)fit.signal_power) * powf(10.0f, levels[l] / 20.0f);
                const int start = (int)((fit.time_s + 0.6f * (urand() - 0.5f)) * rate);
                synth_gfsk(reply_tones, FT8_NN, hz, 2.0f, FT8_SYMBOL_PERIOD, rate, wave);
                memcpy(work, base, sizeof(float) * count);
                for (int k = 0; k < n_wave; ++k) {
                    const int n = start + k;
                    if (n >= 0 && (size_t)n < count) work[n] += amplitude * wave[k];
                }
                // The control first: the same wave moved to the clear frequency.
                synth_gfsk(reply_tones, FT8_NN, clear_hz, 2.0f, FT8_SYMBOL_PERIOD, rate, wave);
                float* alone = (float*)malloc(sizeof(float) * count);
                if (alone == NULL) return 1;
                memcpy(alone, base, sizeof(float) * count);
                for (int k = 0; k < n_wave; ++k) {
                    const int n = start + k;
                    if (n >= 0 && (size_t)n < count) alone[n] += amplitude * wave[k];
                }
                to_int16(alone, trial, count);
                free(alone);
                memset(&list, 0, sizeof(list));
                list.quiet = 1;
                list.want = PT_REPLY;
                bench_run_slot(config, trial, count, clock_us, on_round_message, &list, &result);
                const int d = list.found;

                to_int16(work, trial, count);
                for (size_t i = 0; i < count; ++i) work[i] = trial[i];

                memset(&list, 0, sizeof(list));
                list.quiet = 1;
                list.want = PT_REPLY;
                bench_run_slot(config, trial, count, clock_us, on_round_message, &list, &result);
                const int a = list.found;
                int b = a, c = a, near = 0;
                int64_t b_us = 0;
                if (!a) {
                    float* near_audio = (float*)malloc(sizeof(float) * count);
                    if (near_audio == NULL) return 1;
                    memcpy(near_audio, work, sizeof(float) * count);
                    int64_t t0 = clock_us();
                    near = subtract_listed(near_audio, count, rate, &list, 0, hz, PT_OVERLAP_HZ);
                    if (near > 0) {
                        to_int16(near_audio, trial, count);
                        BenchConfig window = *config;
                        window.f_min_hz = hz - 12.5f;
                        window.f_max_hz = hz + 62.5f;
                        if (g_partner_candidates > 0) window.max_candidates = g_partner_candidates;
                        RoundList* seen = (RoundList*)calloc(1, sizeof(RoundList));
                        if (seen == NULL) return 1;
                        seen->quiet = 1;
                        seen->want = PT_REPLY;
                        bench_run_slot(&window, trial, count, clock_us, on_round_message, seen, &result);
                        b = seen->found;
                        free(seen);
                    }
                    b_us = clock_us() - t0;
                    free(near_audio);

                    int from = 0;
                    for (int round = 0; round < 2 && !list.found && from < list.count; ++round) {
                        const int until = list.count;
                        subtract_listed(work, count, rate, &list, from, 0.0f, 0.0f);
                        from = until;
                        to_int16(work, trial, count);
                        bench_run_slot(config, trial, count, clock_us, on_round_message, &list, &result);
                    }
                    c = list.found;
                }
                printf("PT %s station_snr=%d offset=%+.0f level=%d a=%d b=%d c=%d d=%d gap=%d near=%d b_us=%lld\n",
                       path, station->snr, offsets[o], levels[l], a, b, c, d, (int)clear_gap, near, (long long)b_us);
            }
        }
    }
    free(base);
    free(work);
    free(wave);
    free(trial);
    free(samples);
    return 0;
}

static void usage(const char* argv0)
{
    fprintf(stderr,
            "usage: %s [options] wav...\n"
            "       %s --synth DIR\n"
            "defaults are the firmware's: time-osr 2, freq-osr 2, candidates %d, decodes 32,\n"
            "min-score 5, ldpc 25, sample-rate 6000, agc on, levels 256,\n"
            "subtract-passes %d, subtract-neighbors %d, subtract-fraction 0.5,\n"
            "budget-units %d, cost-search %d, cost-candidate %d, lookahead 0, workers 1, mode ft8 (ft4: cost-search %d)\n",
            argv0, argv0, DECODE_MAX_CANDIDATES, DECODE_SUBTRACT_PASSES, DECODE_SUBTRACT_NEIGHBORS,
            DECODE_BUDGET_UNITS, DECODE_COST_SEARCH, DECODE_COST_CANDIDATE, DECODE_COST_SEARCH_FT4);
}

int main(int argc, char** argv)
{
    BenchConfig config = {
        .name = "recall",
        .time_osr = 2,
        .freq_osr = 2,
        .max_candidates = DECODE_MAX_CANDIDATES,
        .max_decodes = 32,
        .min_score = 5,
        .ldpc_iterations = 25,
        .sample_rate = 6000,
        .agc = 0,
        .mag_levels = 256,
        .subtract_passes = DECODE_SUBTRACT_PASSES,
        .subtract_neighbors = DECODE_SUBTRACT_NEIGHBORS,
        .subtract_fraction = DECODE_SUBTRACT_FRACTION,
        .budget_units = DECODE_BUDGET_UNITS,
        .cost_search = DECODE_COST_SEARCH,
        .cost_candidate = DECODE_COST_CANDIDATE,
    };
    const char* synth_dir = NULL;
    const char* synth_ft4_dir = NULL;
    int partner = 0;
    int search_given = 0;
    int ft4_search_default = 0;
    static const struct option options[] = {
        { "time-osr", required_argument, NULL, 't' },
        { "freq-osr", required_argument, NULL, 'f' },
        { "candidates", required_argument, NULL, 'c' },
        { "decodes", required_argument, NULL, 'd' },
        { "min-score", required_argument, NULL, 's' },
        { "ldpc", required_argument, NULL, 'l' },
        { "sample-rate", required_argument, NULL, 'r' },
        { "agc", required_argument, NULL, 'a' },
        { "levels", required_argument, NULL, 'q' },
        { "subtract-passes", required_argument, NULL, 'p' },
        { "subtract-neighbors", required_argument, NULL, 'n' },
        { "subtract-fraction", required_argument, NULL, 'F' },
        { "budget-units", required_argument, NULL, 'b' },
        { "cost-search", required_argument, NULL, 'S' },
        { "cost-candidate", required_argument, NULL, 'C' },
        { "lookahead", required_argument, NULL, 'L' },
        { "workers", required_argument, NULL, 'W' },
        { "mode", required_argument, NULL, 'M' },
        { "synth", required_argument, NULL, 'y' },
        { "synth-ft4", required_argument, NULL, 'Y' },
        { "trigger-blocks", required_argument, NULL, 'T' },
        { "audio-rounds", required_argument, NULL, 'A' },
        { "audio-window", required_argument, NULL, 'w' },
        { "audio-refine", required_argument, NULL, 'R' },
        { "audio-verbose", no_argument, NULL, 'v' },
        { "partner-test", no_argument, NULL, 'Z' },
        { "partner-candidates", required_argument, NULL, 'K' },
        { "audio-time-bias", required_argument, NULL, 'B' },
        { "audio-time-span", required_argument, NULL, 'P' },
        { "help", no_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    int opt;
    while ((opt = getopt_long(argc, argv, "h", options, NULL)) != -1) {
        switch (opt) {
            case 't': config.time_osr = atoi(optarg); break;
            case 'f': config.freq_osr = atoi(optarg); break;
            case 'c': config.max_candidates = atoi(optarg); break;
            case 'd': config.max_decodes = atoi(optarg); break;
            case 's': config.min_score = atoi(optarg); break;
            case 'l': config.ldpc_iterations = atoi(optarg); break;
            case 'r': config.sample_rate = atoi(optarg); break;
            case 'a':
                if (strcmp(optarg, "off") == 0) config.agc = 2;
                else if (strcmp(optarg, "on") == 0) config.agc = 0;
                else {
                    usage(argv[0]);
                    return 2;
                }
                break;
            case 'q': config.mag_levels = atoi(optarg); break;
            case 'p': config.subtract_passes = atoi(optarg); break;
            case 'n': config.subtract_neighbors = atoi(optarg); break;
            case 'F': config.subtract_fraction = (float)atof(optarg); break;
            case 'b': config.budget_units = atoi(optarg); break;
            case 'S': config.cost_search = atoi(optarg); search_given = 1; break;
            case 'C': config.cost_candidate = atoi(optarg); break;
            case 'L': config.lookahead = atoi(optarg); break;
            case 'W': config.workers = atoi(optarg); break;
            case 'M':
                if (strcmp(optarg, "ft4") == 0) {
                    config.ft4 = 1;
                    ft4_search_default = 1;
                }
                else if (strcmp(optarg, "ft8") == 0) config.ft4 = 0;
                else {
                    usage(argv[0]);
                    return 2;
                }
                break;
            case 'y': synth_dir = optarg; break;
            case 'Y': synth_ft4_dir = optarg; break;
            case 'T': config.trigger_blocks = atoi(optarg); break;
            case 'A': g_audio_rounds = atoi(optarg); break;
            case 'w': g_asub.window_symbols = (float)atof(optarg); break;
            case 'R': g_asub.refine = atoi(optarg); break;
            case 'v': g_audio_verbose = 1; break;
            case 'Z': partner = 1; break;
            case 'K': g_partner_candidates = atoi(optarg); break;
            case 'B': g_asub.time_bias_s = (float)atof(optarg); break;
            case 'P': g_asub.time_span_s = (float)atof(optarg); break;
            default:
                usage(argv[0]);
                return 2;
        }
    }
    if (config.max_candidates < 1 || config.max_candidates > BENCH_MAX_CANDIDATES ||
        config.max_decodes < 1 || config.time_osr < 1 || config.freq_osr < 1 ||
        config.subtract_passes < 0 || config.subtract_passes > 3 ||
        (config.subtract_neighbors != 0 && config.subtract_neighbors != 1) ||
        config.subtract_fraction < 0.0f || config.subtract_fraction > 1.0f || config.budget_units < 0 ||
        config.cost_search < 0 || config.cost_candidate < 0 || config.lookahead < 0 ||
        config.lookahead > BENCH_LOOKAHEAD_PASS) {
        fprintf(stderr, "candidates must be 1..%d; osr and decodes must be >= 1; "
                        "subtract-passes is 0..3; subtract-neighbors is 0 or 1; "
                        "subtract-fraction is 0 (half) or (0, 1]; budget and costs are >= 0; lookahead is 0..%d\n",
                BENCH_MAX_CANDIDATES, BENCH_LOOKAHEAD_PASS);
        return 2;
    }
    // FT4's search is its own cost (decode_limits.h), unless one was given.
    if (ft4_search_default && !search_given) config.cost_search = DECODE_COST_SEARCH_FT4;
    if (synth_dir != NULL) return synth_grid(synth_dir);
    if (synth_ft4_dir != NULL) return synth_ft4(synth_ft4_dir);
    if (optind >= argc) {
        usage(argv[0]);
        return 2;
    }
    int failed = 0;
    for (int i = optind; i < argc; ++i) {
        if ((partner ? partner_test(argv[i], &config) : decode_file(argv[i], &config, search_given)) != 0) failed = 1;
    }
    return failed;
}
