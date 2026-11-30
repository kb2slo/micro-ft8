#include "bench_asub.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_subtract.h"
#include "ft8/constants.h"
#include "ft8/encode.h"
#include "ft8/message.h"

#define ASUB_BENCH_MAX 64
#define ASUB_BENCH_OVERLAP_HZ 56.0f

typedef struct {
    char text[FTX_MAX_MESSAGE_LENGTH];
    float freq_hz;
    float time_s;
    int snr;
} Heard;

typedef struct {
    Heard heard[ASUB_BENCH_MAX];
    int count;
    int first_new;  // print as AMSG the messages past this index
    int slot;
} HeardList;

static HeardList s_list;
static AsubParams s_params = {
    .refine = 1, .time_bias_s = -0.155f, .time_span_s = 0.08f, .freq_span_hz = 4.0f, .window_symbols = 2.0f,
};
static int64_t s_refine_us, s_phase_us, s_envelope_us;

static void on_heard(void* context, const char* text, float freq_hz, float time_s, int snr)
{
    HeardList* list = (HeardList*)context;
    for (int i = 0; i < list->count; ++i) {
        if (strcmp(list->heard[i].text, text) == 0) return;
    }
    if (list->count >= ASUB_BENCH_MAX) return;
    Heard* h = &list->heard[list->count++];
    snprintf(h->text, sizeof(h->text), "%s", text);
    h->freq_hz = freq_hz;
    h->time_s = time_s;
    h->snr = snr;
    if (list->count > list->first_new && list->first_new > 0) {
        printf("AMSG %d %4.0f %+5.2f %s\n", list->slot, freq_hz, time_s, text);
    }
}

static int by_snr_desc(const void* a, const void* b)
{
    return ((const Heard*)b)->snr - ((const Heard*)a)->snr;
}

// Take out of `audio` the first `n` heard stations within `near_hz` of `hz` (any when near_hz <= 0).
static int take_out(float* audio, size_t count, int rate, int n, float hz, float near_hz)
{
    int taken = 0;
    for (int i = 0; i < n; ++i) {
        const Heard* h = &s_list.heard[i];
        if (near_hz > 0.0f && fabsf(h->freq_hz - hz) >= near_hz) continue;
        ftx_message_t msg;
        if (ftx_message_encode(&msg, NULL, h->text) != FTX_MESSAGE_RC_OK) continue;
        uint8_t tones[FT8_NN];
        ft8_encode(msg.payload, tones);
        AsubFit fit;
        if (!audio_subtract_one(audio, (int)count, rate, tones, h->freq_hz, h->time_s, &s_params, &fit)) continue;
        ++taken;
        s_refine_us += fit.refine_us;
        s_phase_us += fit.phase_us;
        s_envelope_us += fit.envelope_us;
    }
    return taken;
}

static void to_int16(const float* in, int16_t* out, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        float v = in[i];
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        out[i] = (int16_t)lrintf(v);
    }
}

void bench_audio_subtract(const BenchConfig* config, int slot, const int16_t* samples, size_t count,
                          bench_clock_fn clock_us)
{
    const int rate = config->sample_rate > 0 ? config->sample_rate : BENCH_SAMPLE_RATE;
    float* audio = (float*)asub_alloc(sizeof(float) * count);
    int16_t* left = (int16_t*)asub_alloc(sizeof(int16_t) * count);
    if (audio == NULL || left == NULL) {
        printf("ASUB %d ok=0\n", slot);
        asub_free(audio);
        asub_free(left);
        return;
    }
    memset(&s_list, 0, sizeof(s_list));
    s_list.slot = slot;
    s_params.clock_us = clock_us;
    BenchResult first;
    bench_run_slot(config, samples, count, clock_us, on_heard, &s_list, &first);
    const int heard = s_list.count;
    qsort(s_list.heard, (size_t)heard, sizeof(Heard), by_snr_desc);
    if (heard == 0) {
        printf("ASUB %d ok=1 stations=0\n", slot);
        asub_free(audio);
        asub_free(left);
        return;
    }

    // The slice: the strongest station stands for the partner's frequency.
    const float hz = s_list.heard[0].freq_hz;
    for (size_t i = 0; i < count; ++i) audio[i] = samples[i];
    int64_t t0 = clock_us();
    const int near = take_out(audio, count, rate, heard, hz, ASUB_BENCH_OVERLAP_HZ);
    to_int16(audio, left, count);
    const int64_t near_us = clock_us() - t0;
    static const int caps[] = { 0, 16, 8 };  // the window search's candidates: the configuration's, then fewer
    for (size_t c = 0; c < sizeof(caps) / sizeof(caps[0]); ++c) {
        BenchConfig window = *config;
        window.f_min_hz = hz - 12.5f;
        window.f_max_hz = hz + 62.5f;
        window.budget_units = 0;
        if (caps[c] > 0) window.max_candidates = caps[c];
        BenchResult win;
        bench_run_slot(&window, left, count, clock_us, NULL, NULL, &win);
        printf("AWIN %d ok=%d hz=%.0f cap=%d taken=%d subtract_ms=%.1f process_ms=%.1f find_ms=%.1f decode_ms=%.1f cand=%d tried=%d dec=%d\n",
               slot, win.ok, hz, window.max_candidates, near, near_us / 1000.0, win.process_us / 1000.0,
               win.find_us / 1000.0, win.decode_us / 1000.0, win.candidates, win.tried, win.decoded);
    }

    // Band-wide: every station out, then the firmware's decode again.
    for (size_t i = 0; i < count; ++i) audio[i] = samples[i];
    s_refine_us = s_phase_us = s_envelope_us = 0;
    t0 = clock_us();
    const int taken = take_out(audio, count, rate, heard, 0.0f, 0.0f);
    to_int16(audio, left, count);
    const int64_t all_us = clock_us() - t0;
    const double each = taken > 0 ? 1.0 / (1000.0 * taken) : 0.0;
    printf("ASUB %d ok=1 stations=%d taken=%d subtract_ms=%.1f each_ms=%.2f refine_ms=%.2f phase_ms=%.2f envelope_ms=%.2f\n",
           slot, heard, taken, all_us / 1000.0, all_us * each, s_refine_us * each, s_phase_us * each,
           s_envelope_us * each);
    s_list.first_new = heard;
    BenchConfig again = *config;
    again.budget_units = 0;
    BenchResult rest;
    bench_run_slot(&again, left, count, clock_us, on_heard, &s_list, &rest);
    printf("AALL %d ok=%d first_dec=%d first_ms=%.1f new=%d process_ms=%.1f find_ms=%.1f decode_ms=%.1f tried=%d iters=%d\n",
           slot, rest.ok, heard, (first.find_us + first.decode_us) / 1000.0, s_list.count - heard,
           rest.process_us / 1000.0, rest.find_us / 1000.0, rest.decode_us / 1000.0, rest.tried, rest.iterations);
    asub_free(audio);
    asub_free(left);
}
