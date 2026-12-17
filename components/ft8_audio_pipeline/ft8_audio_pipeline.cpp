#include "ft8_audio_pipeline.h"
#include "ft8_sample_ring.h"
#include "ft8_slot_deficit.h"
#include "ft8_block_activity.h"
#include "ft8_tx_slot.h"
#include "decode_tx_state.h"
#include "debug_log.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

#include "esp_memory_utils.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/portmacro.h"

extern "C" {
#include "common/decode_psram.h"
#include "common/monitor.h"
#include "ft8/constants.h"
#include "ft8/decode.h"
}

// Defined by decode_pipeline (decode_pipeline.h, decode_budget.h), which this component does not depend on.
void decode_slot(const ft8_slot_t* slot);
extern "C" int decode_trigger_blocks(int ft4, int64_t period_idx, int beside_other);
extern "C" int32_t decode_order_due_ms(int64_t now_ms, int32_t period_ms, int32_t trigger_ms, int32_t grace_ms);
extern "C" int decode_order_pick(const int* channels, int n, int reply_channel, int32_t reply_due_ms, int32_t hold_ms);
extern "C" int decode_order_reply_units(int share_units);
int64_t rtc_now_ms();

#ifndef FT8_SAMPLE_RATE
#define FT8_SAMPLE_RATE 6000
#endif

// 2.7 s at 6 kHz. Sized when decode held the capture task for about 2 s (the 20 m run dropped about
// 2 s of audio); decode now runs on its own task, so the ring covers USB jitter and a busy core only.
static constexpr unsigned kIngestRingSamples = 16384;

// One channel's capture buffers, sized for the largest configuration a channel runs: FT8 at t2/f2,
// 93 blocks x 2 x 2 x 433 bins of waterfall (FT4 needs less: 156 x 2 x 2 x 131 = 81,744) and nfft
// 1920. Two waterfalls in turn: capture writes one while decode reads and subtracts from the other
// (docs/architecture/decode.md, Channels). One set per channel, static, in PSRAM (docs/architecture/memory.md): the CPU copies into the
// ring, so no DMA reaches it. A channel that needs more is refused at start, never moved to the heap,
// so a run of the pipeline takes nothing from the heap for a channel. Only the P4 links this component.
static constexpr int kChannelNfftMax = 1920;
static constexpr size_t kChannelWaterfallBytes = 161076;
static constexpr int kWaterfalls = 2;
// The most blocks a slot has: FT4's 7.5 s of 48 ms symbols (FT8: 93).
static constexpr int kChannelBlocksMax = 156;
struct ChannelBuffers {
    WF_ELEM_T mag[kWaterfalls][kChannelWaterfallBytes / sizeof(WF_ELEM_T)];
    alignas(16) uint8_t fft_work[MONITOR_FFT_WORK_BYTES(kChannelNfftMax)];
    float window[kChannelNfftMax];
    float last_frame[kChannelNfftMax];
    kiss_fft_scalar timedata[kChannelNfftMax];
    kiss_fft_cpx freqdata[kChannelNfftMax / 2 + 1];
    float ring[kIngestRingSamples];
    // The block being filled: a symbol's samples, nfft / freq_osr, so never more than nfft.
    float block[kChannelNfftMax];
    float block_gain[kWaterfalls][kChannelBlocksMax];
};
static DECODE_PSRAM_BSS ChannelBuffers s_channel_buffers[RX_MAX_CHANNELS];

// Diagnostics for a slot whose audio came up short with nothing dropped (`lost` without `drop`, 2026-11-07):
// the longest wait between reads that returned samples, when it ended, and the reads that returned none.
// The ingest task writes them, the station's channel takes them at its boundary and logs a STALL line when
// the wait passed kStallLogUs. A stalled ingest task shows a long wait with no empty reads; a source that
// sent nothing shows the empty reads, each up to the read's own timeout.
static std::atomic<uint32_t> s_ingest_gap_max_us{0};
static std::atomic<int64_t> s_ingest_gap_end_ms{0};
static std::atomic<uint32_t> s_ingest_empty{0};
static constexpr uint32_t kStallLogUs = 50000;


// One channel's capture state (docs/roadmap/several-channels.md, A channel): its monitor and waterfall,
// the AGC, its ring, and where it is in its slot. Lives on the capture task's stack for one run;
// ft8_audio_pipeline_run() does not return while the decode task still reads any of it.
struct Ft8Channel {
    const ft8_audio_pipeline_config_t* cfg;    // the source's callbacks
    const ft8_audio_channel_config_t* chan;    // this channel
    bool beside_other;                         // the source carries another channel too
    const char* tag;
    // Port A log names: "SLOT", "BDRY", ... for the station's channel, which tools/ parse as they always
    // have; "SLOT/FT4", "BDRY/FT4", ... for a channel that only listens, and "SLOT/FT8-80m" on another band.
    char suffix[16];
    monitor_config_t mon_cfg;
    monitor_t mon;      // capture's: its wf.mag is the waterfall being filled, mag[filling]
    float* block;       // the block being filled, in the channel's ChannelBuffers
    int block_fill;
    // The AGC gain applied to each waterfall block, one array per waterfall: the decode SNR divides it
    // back out (decode.md, SNR). In the channel's ChannelBuffers.
    float* block_gain[kWaterfalls];
    int filling;        // the waterfall capture writes
    // Per waterfall: the monitor as it stood at the decode trigger, which the decode task reads, and
    // whether the decode task still has it. Capture sets `decoding` before the hand-off; the decode task
    // clears it, with release, once decode_slot() has returned.
    monitor_t decode_mon[kWaterfalls];
    std::atomic<bool> decoding[kWaterfalls];
    int64_t handed_slot_idx;  // the last slot handed to decode, which marks it applied itself
    Ft8SampleRing ring;
    int64_t slot_ms;
    int target_blocks;
    int block_ms;
    int64_t slot_idx;
    int slot_blocks;
    int64_t slot_samples;
    unsigned dropped_at_boundary;
    // monitor_process() time this slot, for BDRY's mon: the capture path's cost per channel
    // (docs/roadmap/several-channels.md, A channel), timed in place, where the cache is not warm as in decode_bench.
    int64_t slot_monitor_us;
    // The first slot has no boundary behind it to vouch for its start.
    bool slot_clean;
    // The slot began at a boundary, not where this run started: a run's first slot is cut short by the
    // restart and its read gap is the source coming up, so it sends no STALL.
    bool slot_from_boundary;
    ft8_activity_batch_t activity;
    ft8_activity_batch_t activity_out;
    // FT4's activity goes in steps of FT8_ACTIVITY_FT4_PER blocks (ft8_activity_merge_add()), so with FT8's it does
    // not fill the sidekick's event ring; activity_ms is a step's length, block_ms times activity_per.
    ft8_activity_merge_t activity_merge;
    int activity_per;
    int activity_ms;
    // The waterfall's span: bins are tone-spacing wide, from min_bin up to max_bin.
    int activity_lo_hz;
    int activity_hi_hz;
};

// ---- The decode task: decodes each finished slot off the capture task (docs/architecture/main_board.md,
// Tasks). One for every channel, created on first use and kept, so a radio's restart does not churn it. ----
// A finished slot, and the flag the decode task clears when it is done with that slot's waterfall.
struct DecodeJob {
    ft8_slot_t slot;
    std::atomic<bool>* done;
};
static QueueHandle_t s_decode_queue;


// The order slots are decoded in, where a run's channels share a budget: the channel a reply waits on first
// (decode_order_pick(), decode_budget.h; docs/architecture/decode.md, The work budget). Set by a run as it
// starts and cleared as it ends; any other run decodes in the order slots came, as one channel always has.
static constexpr int kDecodeJobs = kWaterfalls * RX_MAX_CHANNELS;
// A slot of another channel is not started this long before the reply's is due: longer than an FT4 period's
// decode at any share, so FT4's, due 20 ms before FT8's on the same receiver, does not go first.
static constexpr int32_t kOrderHoldMs = 1000;
// The reply's slot reaches the queue after its trigger by the audio still in the radio's path and the ring.
static constexpr int32_t kOrderGraceMs = 300;
static std::atomic<int (*)(void*)> s_order_reply{nullptr};
static std::atomic<void*> s_order_ctx{nullptr};
static std::atomic<int32_t> s_order_period_ms[RX_MAX_CHANNELS];
static std::atomic<int32_t> s_order_trigger_ms[RX_MAX_CHANNELS];
static std::atomic<int> s_order_channels{0};

static void decode_task(void*)
{
    static DECODE_PSRAM_BSS DecodeJob waiting[kDecodeJobs];
    int n = 0;
    for (;;) {
        // Everything handed over so far. With none in hand, wait for one; with some held back, look again.
        while (n < kDecodeJobs && xQueueReceive(s_decode_queue, &waiting[n], n == 0 ? portMAX_DELAY : 0) == pdTRUE) ++n;
        int channels[kDecodeJobs];
        for (int i = 0; i < n; ++i) channels[i] = waiting[i].slot.channel;
        int reply = -1;
        int32_t due_ms = INT32_MAX;
        if (auto asked = s_order_reply.load(std::memory_order_acquire)) {
            reply = asked(s_order_ctx.load(std::memory_order_relaxed));
            if (reply >= s_order_channels.load(std::memory_order_relaxed)) reply = -1;
            if (reply >= 0) {
                due_ms = decode_order_due_ms(rtc_now_ms(), s_order_period_ms[reply].load(std::memory_order_relaxed),
                                             s_order_trigger_ms[reply].load(std::memory_order_relaxed), kOrderGraceMs);
            }
        }
        const int pick = decode_order_pick(channels, n, reply, due_ms, kOrderHoldMs);
        if (pick < 0) {
            vTaskDelay(1);
            continue;
        }
        DecodeJob job = waiting[pick];
        if (job.slot.channel == reply) job.slot.budget_units = decode_order_reply_units(job.slot.budget_units);
        for (int i = pick + 1; i < n; ++i) waiting[i - 1] = waiting[i];
        --n;
        decode_slot(&job.slot);
        job.done->store(false, std::memory_order_release);
    }
}

// Below the capture task's priority on the same core (main.cpp pins that to core 1 at 4), so a block
// is processed as it arrives while a decode runs; the stack decode_slot() had on the capture task.
static constexpr UBaseType_t kDecodePriority = 3;
// 8,192 left 1,036 bytes free at the deepest decode seen, on two channels and on four (2026-12-16).
static constexpr uint32_t kDecodeStack = 12288;

static bool decode_task_start(const char* tag)
{
    if (s_decode_queue) return true;
    static StaticQueue_t queue_buffer;
    // In PSRAM with the channels' buffers: it grows with RX_MAX_CHANNELS, and no interrupt touches the queue.
    static DECODE_PSRAM_BSS uint8_t queue_storage[kWaterfalls * RX_MAX_CHANNELS * sizeof(DecodeJob)];
    s_decode_queue = xQueueCreateStatic(kWaterfalls * RX_MAX_CHANNELS, sizeof(DecodeJob), queue_storage, &queue_buffer);
    if (xTaskCreatePinnedToCore(decode_task, "ft8_decode", kDecodeStack, nullptr, kDecodePriority, nullptr, 1) != pdPASS) {
        ESP_LOGE(tag, "decode task create failed");
        vQueueDelete(s_decode_queue);
        s_decode_queue = nullptr;
        return false;
    }
    return true;
}

// Sets up the channel in its own buffers. False, logged, when they cannot hold its configuration or
// the heap has no room for its block buffers.
static bool channel_start(Ft8Channel* ch, const ft8_audio_pipeline_config_t* cfg,
                          const ft8_audio_channel_config_t* chan, const char* tag)
{
    new (ch) Ft8Channel();  // every field zero, the atomics false
    ch->handed_slot_idx = -1;
    ch->cfg = cfg;
    ch->chan = chan;
    // Sharing a window with another channel moves a decode's start and its budget (decode_budget.h); a channel
    // with a share of a shared budget starts as its mode does alone.
    ch->beside_other = cfg->n_channels > 1 && chan->shared_units == 0;
    ch->tag = tag;
    if (chan->channel < 0 || chan->channel >= RX_MAX_CHANNELS || chan->mode == nullptr) {
        ESP_LOGE(tag, "channel %d refused: %d channels, mode %s", chan->channel, RX_MAX_CHANNELS,
                 chan->mode ? chan->mode->name : "none");
        return false;
    }
    if (chan->station) {
        ch->suffix[0] = '\0';
    } else {
        snprintf(ch->suffix, sizeof(ch->suffix), chan->band_label ? "/%s-%s" : "/%s", chan->mode->name,
                 chan->band_label ? chan->band_label : "");
    }
    ChannelBuffers* buffers = &s_channel_buffers[chan->channel];
    ch->mon_cfg = {
        .f_min = 200.0f,
        .f_max = 2900.0f,
        .sample_rate = FT8_SAMPLE_RATE,
        .time_osr = chan->time_osr,
        .freq_osr = chan->freq_osr,
        .protocol = chan->mode->protocol_id,
    };
    const monitor_buffers_t monitor_buffers = {
        .mag = buffers->mag[0],
        .mag_bytes = sizeof(buffers->mag[0]),
        .fft_work = buffers->fft_work,
        .fft_work_bytes = sizeof(buffers->fft_work),
        .window = buffers->window,
        .last_frame = buffers->last_frame,
        .timedata = buffers->timedata,
        .freqdata = buffers->freqdata,
        .nfft_max = kChannelNfftMax,
    };

    log_heap("AUDIO_PIPE_BEFORE_MONITOR_INIT");
    monitor_init_buffers(&ch->mon, &ch->mon_cfg, &monitor_buffers);
    log_heap("AUDIO_PIPE_AFTER_MONITOR_INIT");
    if (ch->mon.wf.mag == nullptr) {
        ESP_LOGE(tag, "monitor init failed: channel %d %s t%d/f%d does not fit its buffers", chan->channel,
                 chan->mode->name, chan->time_osr, chan->freq_osr);
        return false;
    }
    ESP_LOGI(tag, "channel %d %s monitor nfft=%d freq_osr=%d waterfall=%d bytes", chan->channel, chan->mode->name,
             ch->mon.nfft, ch->mon.wf.freq_osr, ch->mon.wf.max_blocks * ch->mon.wf.block_stride);
    monitor_reset(&ch->mon);

    if (ch->mon.block_size > kChannelNfftMax || ch->mon.wf.max_blocks > kChannelBlocksMax) {
        ESP_LOGE(tag, "channel %d %s refused: a block of %d samples and %d blocks a slot, its buffers hold %d and %d",
                 chan->channel, chan->mode->name, ch->mon.block_size, ch->mon.wf.max_blocks, kChannelNfftMax,
                 kChannelBlocksMax);
        monitor_free(&ch->mon);
        return false;
    }
    ch->block = buffers->block;
    for (int w = 0; w < kWaterfalls; ++w) ch->block_gain[w] = buffers->block_gain[w];
    ch->filling = 0;

    ft8_sample_ring_init(&ch->ring, buffers->ring, kIngestRingSamples);
    ch->slot_ms = chan->mode->slot_time_ms;
    // Filled up to the latest start this mode can have (decode_trigger_blocks()), and one block more.
    const int ft4 = chan->mode->protocol_id == FTX_PROTOCOL_FT4;
    const int t0 = decode_trigger_blocks(ft4, 0, ch->beside_other);
    const int t1 = decode_trigger_blocks(ft4, 1, ch->beside_other);
    ch->target_blocks = (t0 > t1 ? t0 : t1) + 1;
    ch->block_ms = (int)lroundf(chan->mode->symbol_period * 1000.0f);
    ch->activity_per = ft4 ? FT8_ACTIVITY_FT4_PER : 1;
    ch->activity_ms = ch->block_ms * ch->activity_per;
    memset(&ch->activity_merge, 0, sizeof(ch->activity_merge));
    ft8_activity_batch_init(&ch->activity, ch->activity_ms);
    ch->activity_lo_hz = (int)lroundf(ch->mon.min_bin / ch->mon.symbol_period);
    ch->activity_hi_hz = (int)lroundf(ch->mon.max_bin / ch->mon.symbol_period);
    return true;
}

static void send_activity(const Ft8Channel* ch, const ft8_activity_batch_t& b)
{
    ch->cfg->on_activity(ch->cfg->ctx, ch->chan->mode->protocol_id == FTX_PROTOCOL_FT4 ? 1 : 0, b.slot_idx,
                         ch->activity_ms, b.first, b.level, &b.mask[0][0], b.n, ch->activity_lo_hz,
                         ch->activity_hi_hz);
}

static bool is_ft4(const Ft8Channel* ch)
{
    return ch->chan->mode->protocol_id == FTX_PROTOCOL_FT4;
}

// The transmission's slot, skipped and then cleared, and the applied marks for the TX gate (ft8_tx_slot.h).
static bool is_tx_slot(const Ft8Channel* ch)
{
    return ft8_tx_slot_is_tx(is_ft4(ch), ch->chan->station, ch->slot_idx);
}

// A channel on another band (band_label) only listens: the transmission's index and the applied marks are the
// operating band's channels' to clear and set. The marks tell channels apart by mode alone, so another band's FT4
// channel would otherwise clear the index before the operating band's FT4 channel had skipped its period, and
// open the gate on a decode that was not its own. It is still deaf in a period we transmit in (is_tx_slot()).
static void clear_tx_slot(const Ft8Channel* ch)
{
    if (ch->chan->band_label) return;
    ft8_tx_slot_clear(is_ft4(ch), ch->chan->station, ch->slot_idx);
}

static void mark_applied(const Ft8Channel* ch, int64_t slot_idx)
{
    if (ch->chan->band_label) return;
    ft8_tx_slot_mark_applied(is_ft4(ch), ch->chan->station, slot_idx);
}

// Blocks this slot's decode starts after: its mode's, and for FT4's second period beside FT8 an earlier one
// (decode_limits.h; docs/architecture/decode.md, Decoding later in the slot).
static int trigger_blocks(const Ft8Channel* ch)
{
    return decode_trigger_blocks(ch->chan->mode->protocol_id == FTX_PROTOCOL_FT4, ch->slot_idx, ch->beside_other);
}

// A slot not decoded, once it is marked applied (the TX trigger reads the mark, and a console line is
// milliseconds at 115200): a line on the console, which tools/p4_console.py records, and for the station's
// channel the UNDECODED event the page's clock cue reads. Not a Port A log line: one per slot took the
// sidekick's event ring from decodes (docs/architecture/decode.md, Slot lines).
static void slot_undecoded(const Ft8Channel* ch, const char* what, int64_t slot_idx, ft8_slot_undecoded_t why)
{
    ESP_LOGI(ch->tag, "%s%s %lld", what, ch->suffix, (long long)slot_idx);
    if (ch->chan->station && ch->cfg->on_undecoded) {
        ch->cfg->on_undecoded(ch->cfg->ctx, slot_idx, (int)ch->slot_ms, why);
    }
}

// A full block is in ch->block: AGC, waterfall, activity, then the slot boundary or the decode trigger.
// `queued` is the samples behind this block's last one, which dates the block by its audio.
static void channel_block(Ft8Channel* ch, int64_t queued)
{
    const ft8_audio_pipeline_config_t* cfg = ch->cfg;
    const ft8_audio_channel_config_t* chan = ch->chan;
    monitor_t& mon = ch->mon;
    float* block = ch->block;

    double acc = 0.0;
    for (int j = 0; j < mon.block_size; ++j) {
        acc += fabsf(block[j]);
    }
    float level = (float)(acc / mon.block_size);
    float gain = (level > 1e-6f) ? 0.1f / level : 1.0f;
    if (gain < 0.1f) gain = 0.1f;
    if (gain > 10.0f) gain = 10.0f;
    for (int j = 0; j < mon.block_size; ++j) {
        block[j] *= gain;
    }

    // Band activity from the column this block adds: its first time and frequency
    // subdivision, the 6.25 Hz grid. Not while we transmit: that audio is not the band.
    int activity_level = -1;
    uint8_t activity_mask[FT8_ACTIVITY_MASK_BYTES];
    if (mon.wf.num_blocks < ch->target_blocks && mon.wf.num_blocks < mon.wf.max_blocks) {
        ch->block_gain[ch->filling][mon.wf.num_blocks] = gain;
        const int64_t monitor_t0 = esp_timer_get_time();
        monitor_process(&mon, block);
        ch->slot_monitor_us += esp_timer_get_time() - monitor_t0;
        // The slot bar shows every channel, a bar each (docs/architecture/webapp.md, Operate's pinned regions).
        if (cfg->on_activity && !chan->band_label && !decode_tx_state_get_tx_active() &&
            !decode_tx_state_get_was_txing()) {
            activity_level = ft8_block_activity(
                mon.wf.mag + (mon.wf.num_blocks - 1) * mon.wf.block_stride,
                mon.wf.num_bins, activity_mask);
        }
    }

    if (cfg->on_block_processed) {
        cfg->on_block_processed(cfg->ctx);
    }

    // No pacing: a block is processed as soon as its last sample is in
    // the ring, so decode starts within a tick of its 79th block's audio.
    // Pacing to a 160 ms grid held each block up to a grid step, and
    // with blocks dated by their audio that lag came off the guard.
    ch->block_fill = 0;

    ch->slot_blocks++;
    // Date the block by its audio, not by when it is processed.
    const int64_t block_now_ms = rtc_now_ms();
    int64_t now_idx = ft8_block_slot_idx(block_now_ms, queued, (int)ch->slot_ms, FT8_SAMPLE_RATE);
    uint8_t step_level = 0;
    uint8_t step_mask[FT8_ACTIVITY_MASK_BYTES];
    if (activity_level >= 0 &&
        ft8_activity_merge_add(&ch->activity_merge, ch->activity_per, now_idx, (uint8_t)activity_level,
                               activity_mask, &step_level, step_mask)) {
        const int pos = ft8_block_pos(block_now_ms, queued, (int)ch->slot_ms, ch->activity_ms, FT8_SAMPLE_RATE);
        if (ft8_activity_batch_add(&ch->activity, now_idx, pos, step_level, step_mask, &ch->activity_out)) {
            send_activity(ch, ch->activity_out);
        }
    }
    if (now_idx != ch->slot_idx) {
        const int64_t lost = ft8_slot_sample_deficit(
            ch->slot_samples, now_idx - ch->slot_idx, (int)ch->slot_ms, FT8_SAMPLE_RATE);
        const unsigned dropped = ft8_sample_ring_dropped(&ch->ring);
        const unsigned drop = dropped - ch->dropped_at_boundary;
        ch->dropped_at_boundary = dropped;
        // The next slot starts on its audio only if one boundary was crossed,
        // the slot just ended was whole, and the ring kept every sample. A
        // clock set or step cuts the slot short; a drop misdates the queue.
        ch->slot_clean = now_idx == ch->slot_idx + 1 && lost <= mon.block_size && drop == 0;
        // g is blocks captured after the decode reset: about 14 is a full guard.
        // The console, not Port A: a line a slot took the sidekick's event ring from decodes
        // (docs/architecture/decode.md, Slot lines).
        {
            // fe: the receive front end's time since the last boundary (ingest task).
            const unsigned frontend_us =
                (chan->station && cfg->take_frontend_us) ? (unsigned)cfg->take_frontend_us(cfg->ctx) : 0;
            // fe is the source's, once: on the station's channel.
            ESP_LOGI(ch->tag, "BDRY%s %lld g%d lost%lld drop%u mon%lld fe%u", ch->suffix,
                     (long long)ch->slot_idx, ch->slot_blocks, (long long)lost, drop,
                     (long long)ch->slot_monitor_us, chan->station ? frontend_us : 0u);
        }
        if (chan->station) {
            const uint32_t gap_us = s_ingest_gap_max_us.exchange(0, std::memory_order_relaxed);
            const int64_t gap_end_ms = s_ingest_gap_end_ms.load(std::memory_order_relaxed);
            const uint32_t empty = s_ingest_empty.exchange(0, std::memory_order_relaxed);
            if (gap_us > kStallLogUs && ch->slot_from_boundary) {
                char buf[64];
                snprintf(buf, sizeof(buf), "STALL %lld gap%u empty%u at%lld", (long long)ch->slot_idx,
                         (unsigned)(gap_us / 1000), (unsigned)empty, (long long)(gap_end_ms % ch->slot_ms));
                debug_log_line(buf);
            }
        }
        // A slot handed to decode is marked applied by decode_slot(), after it publishes; one never
        // decoded (cut short, or dropped by a clock step) is marked here.
        if (ch->slot_idx != ch->handed_slot_idx) mark_applied(ch, ch->slot_idx);
        clear_tx_slot(ch);
        ch->slot_idx = now_idx;
        ch->slot_from_boundary = true;
        ch->slot_blocks = 0;
        ch->slot_samples = 0;
        ch->slot_monitor_us = 0;
        mon.wf.num_blocks = 0;
        monitor_reset(&mon);
    } else if (ch->slot_blocks >= trigger_blocks(ch) && mon.wf.num_blocks >= trigger_blocks(ch)) {
        ESP_LOGD(ch->tag, "Triggering decode at slot %lld blocks=%d wf=%d",
                 (long long)ch->slot_idx, ch->slot_blocks, mon.wf.num_blocks);
        // The slot's last blocks close its activity at the trigger, as its decodes follow.
        if (cfg->on_activity && !chan->band_label && ft8_activity_batch_take(&ch->activity, &ch->activity_out)) {
            send_activity(ch, ch->activity_out);
        }
        // tx_slot_idx outlives was_txing. The slot loop clears that
        // flag ~10 ms after the tones end, and the tones end at the
        // 79th block, so the flag is often already false here. Deaf by overlap
        // (docs/roadmap/several-channels.md): an FT8 transmission keys from 0.5 to
        // 13.14 s, over both FT4 periods' triggers (5.76 and 12.54 s), so each sees
        // tx_active; an FT4 one ends at 5.6 s into its period, before its own trigger,
        // so it names its period (tx_ft4_period_idx) and the FT8 slot it falls in.
        if (decode_tx_state_get_tx_active() || decode_tx_state_get_was_txing() || is_tx_slot(ch)) {
            mark_applied(ch, ch->slot_idx);
            slot_undecoded(ch, "SKIP", ch->slot_idx, FT8_SLOT_UNDECODED_TX);
            clear_tx_slot(ch);
        } else if (decode_tx_state_get_decode_enabled() &&
                   ch->decoding[1 - ch->filling].load(std::memory_order_acquire)) {
            // The decode task still has the other waterfall, from a slot ago: a decode a whole slot
            // long. Capture cannot hand this one over without a waterfall to fill, so it is not decoded.
            mark_applied(ch, ch->slot_idx);
            slot_undecoded(ch, "BUSY", ch->slot_idx, FT8_SLOT_UNDECODED_BUSY);
        } else if (decode_tx_state_get_decode_enabled()) {
            // Hand this waterfall to the decode task, and fill the other from here on.
            const int w = ch->filling;
            ch->decode_mon[w] = mon;
            const DecodeJob job = {
                .slot = {
                    .channel = chan->channel,
                    .mode = chan->mode,
                    .station = chan->station,
                    .dial_offset_hz = chan->dial_offset_hz,
                    .band_label = chan->band_label,
                    .budget_units = chan->shared_units,
                    .beside_other = ch->beside_other,
                    .monitor = &ch->decode_mon[w],
                    .block_gain = ch->block_gain[w],
                    .slot_idx = ch->slot_idx,
                    .capture_clean =
                        ch->slot_clean && ft8_sample_ring_dropped(&ch->ring) == ch->dropped_at_boundary,
                },
                .done = &ch->decoding[w],
            };
            ch->decoding[w].store(true, std::memory_order_relaxed);
            if (chan->station) decode_tx_state_set_decode_in_progress(true);
            ch->handed_slot_idx = ch->slot_idx;
            // The queue holds every waterfall of every channel, so this never waits.
            xQueueSend(s_decode_queue, &job, portMAX_DELAY);
            ch->filling = 1 - w;
            mon.wf.mag = s_channel_buffers[chan->channel].mag[ch->filling];
        } else {
            mark_applied(ch, ch->slot_idx);
            slot_undecoded(ch, "PAUSED", ch->slot_idx, FT8_SLOT_UNDECODED_PAUSED);
        }
        monitor_reset(&mon);
        mon.wf.num_blocks = 0;
        ch->slot_blocks = 0;
    }
}


// One read's samples per channel. A QMX read is 1 ms of USB audio, 6 samples at 6 kHz; this is room for a
// burst. Static: one ingest task runs at a time.
static constexpr int kIngestBlock = 512;
static DECODE_PSRAM_BSS float s_ingest_tmp[RX_MAX_CHANNELS][kIngestBlock];
// One read from a channel's ring, on the capture task. Static: one run of the pipeline at a time.
static DECODE_PSRAM_BSS float s_drain_tmp[kIngestBlock];

struct AudioIngest {
    const ft8_audio_pipeline_config_t *cfg;
    Ft8SampleRing *rings[RX_MAX_CHANNELS];
    volatile bool stop;
    volatile bool done;
};

static void audio_ingest_task(void *arg)
{
    AudioIngest *in = static_cast<AudioIngest *>(arg);
    float* outs[RX_MAX_CHANNELS];
    for (int c = 0; c < RX_MAX_CHANNELS; ++c) outs[c] = s_ingest_tmp[c];
    const int n_channels = in->cfg->n_channels;
    int64_t last_ok_us = 0;
    while (!in->stop && !in->cfg->should_stop(in->cfg->ctx)) {
        int n = in->cfg->read(in->cfg->ctx, outs, n_channels, kIngestBlock);
        if (n <= 0) {
            s_ingest_empty.fetch_add(1, std::memory_order_relaxed);
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }
        const int64_t now_us = esp_timer_get_time();
        if (last_ok_us != 0) {
            const uint32_t gap = (uint32_t)(now_us - last_ok_us);
            if (gap > s_ingest_gap_max_us.load(std::memory_order_relaxed)) {
                s_ingest_gap_max_us.store(gap, std::memory_order_relaxed);
                s_ingest_gap_end_ms.store(rtc_now_ms(), std::memory_order_relaxed);
            }
        }
        last_ok_us = now_us;
        if (n > kIngestBlock) n = kIngestBlock;
        for (int c = 0; c < n_channels; ++c) ft8_sample_ring_write(in->rings[c], outs[c], (unsigned)n);
    }
    in->done = true;
    vTaskDelete(nullptr);
}

// Feeds one channel what its ring holds, up to one read. True if there was anything.
static bool channel_drain(Ft8Channel* ch, float* temp, bool (*stop)(void*), void* ctx)
{
    int n = (int)ft8_sample_ring_read(&ch->ring, temp, kIngestBlock);
    if (n <= 0) return false;
    for (int i = 0; i < n && !stop(ctx); i++) {
        ch->block[ch->block_fill++] = temp[i];
        ch->slot_samples++;
        if (ch->block_fill >= ch->mon.block_size) {
            channel_block(ch, (int64_t)ft8_sample_ring_count(&ch->ring) + (n - i - 1));
        }
    }
    return true;
}

bool ft8_audio_pipeline_run(const ft8_audio_pipeline_config_t* cfg)
{
    if (!cfg || !cfg->read || !cfg->should_stop) return false;
    const char* tag = cfg->tag ? cfg->tag : "FT8_AUDIO";
    const int n_channels = cfg->n_channels;
    if (n_channels < 1 || n_channels > RX_MAX_CHANNELS) {
        ESP_LOGE(tag, "%d channels refused: the image holds %d", n_channels, RX_MAX_CHANNELS);
        return false;
    }

    if (!decode_task_start(tag)) return false;
    // On this task's stack: pointers, counters and two monitor copies a channel, about 1 KB each; the
    // buffers are each channel's statics.
    Ft8Channel ch[RX_MAX_CHANNELS];
    int started = 0;
    int station = 0;
    for (; started < n_channels; ++started) {
        if (!channel_start(&ch[started], cfg, &cfg->channels[started], tag)) break;
        if (cfg->channels[started].station) station = started;
    }
    if (started < n_channels) {
        for (int c = 0; c < started; ++c) monitor_free(&ch[c].mon);
        return false;
    }
    log_heap("AUDIO_PIPE_AFTER_SAMPLE_BUFFERS");

    // Start on the station channel's boundary, which is every other channel's too: an FT4 period is half
    // an FT8 slot.
    const int64_t slot_ms = ch[station].slot_ms;
    int64_t now_ms = rtc_now_ms();
    int64_t rem = now_ms % slot_ms;
    int64_t wait_ms = (rem < 100) ? 0 : (slot_ms - rem);
    if (wait_ms > 0) {
        vTaskDelay(pdMS_TO_TICKS((uint32_t)wait_ms));
    }

    AudioIngest ingest = {};
    ingest.cfg = cfg;
    for (int c = 0; c < n_channels; ++c) ingest.rings[c] = &ch[c].ring;
    // Higher priority than this task. A USB read must never wait out a decode (about 2 s of the
    // core that runs it), so ingest is off the decode task's core: core 0, where the main loop and
    // the USB tasks run, while decode holds core 1 (main.cpp pins decode_audio there). Pinned, not
    // merely unpinned: ESP-IDF pins a task to the core it first uses the FPU on (docs, FreeRTOS
    // IDF, Floating Point Usage; vPortTaskPinToCore() in portable/riscv/port.c), and ingest
    // runs float code from its first read, so unpinned it would be pinned to whichever core
    // that first read fell on. docs/architecture/main_board.md, Tasks.
    if (xTaskCreatePinnedToCore(audio_ingest_task, "audio_ingest", 6144, &ingest, 5,
                                nullptr, 0) != pdPASS) {
        ESP_LOGE(tag, "audio ingest task create failed");
        for (int c = 0; c < n_channels; ++c) monitor_free(&ch[c].mon);
        return false;
    }
    ESP_LOGI(tag, "audio ingest %d channel(s), ring=%u samples in %s, fft frame in %s", n_channels,
             kIngestRingSamples, esp_ptr_external_ram(ch[0].ring.samples) ? "psram" : "internal",
             esp_ptr_external_ram(ch[0].mon.last_frame) ? "psram" : "internal");

    for (int c = 0; c < n_channels; ++c) ch[c].slot_idx = rtc_now_ms() / ch[c].slot_ms;

    if (cfg->reply_channel && cfg->channels[0].shared_units > 0) {
        for (int c = 0; c < n_channels; ++c) {
            s_order_period_ms[c].store((int32_t)ch[c].slot_ms);
            // Sharing a budget, a channel's decode starts where its mode's does alone, in every period.
            const int ft4 = cfg->channels[c].mode->protocol_id == FTX_PROTOCOL_FT4;
            s_order_trigger_ms[c].store(decode_trigger_blocks(ft4, 0, 0) * ch[c].block_ms);
        }
        s_order_channels.store(n_channels);
        s_order_ctx.store(cfg->ctx);
        s_order_reply.store(cfg->reply_channel, std::memory_order_release);
    }

    while (!cfg->should_stop(cfg->ctx)) {
        bool any = false;
        // Channels due together are handed to decode in this order, and decode takes them first come, first
        // served. Sharing a budget, the order turns by one each 15 s, so no channel is always the last decoded.
        const int first = cfg->channels[0].shared_units > 0 ? (int)((rtc_now_ms() / 15000) % n_channels) : 0;
        for (int k = 0; k < n_channels; ++k) {
            const int c = (first + k) % n_channels;
            any = channel_drain(&ch[c], s_drain_tmp, cfg->should_stop, cfg->ctx) || any;
        }
        if (!any) {
            // One tick, 10 ms at the P4's 100 Hz. pdMS_TO_TICKS(1) is 0 there: a
            // yield, which would spin this task and starve core 1's idle task.
            vTaskDelay(1);
        }
    }

    s_order_reply.store(nullptr, std::memory_order_release);
    ingest.stop = true;
    for (int i = 0; i < 50 && !ingest.done; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    // The decode task reads each channel's waterfalls, gains and monitor copies until it is done
    // with them; the next run would overwrite them. A decode is about 2 s.
    for (int c = 0; c < n_channels; ++c) {
        for (int w = 0; w < kWaterfalls; ++w) {
            while (ch[c].decoding[w].load(std::memory_order_acquire)) vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    for (int c = 0; c < n_channels; ++c) monitor_free(&ch[c].mon);
    return true;
}
