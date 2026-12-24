// Listen's own task: see listen_task.h.
#include "listen_task.h"

#include <atomic>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#include "listen_dsp.h"
#include "porta.h"

static const char* TAG = "listen";

// What is wanted is written by the main loop and read by the radio's task and Listen's, under a spinlock held for
// the copy alone, with a count of its changes. It was a sequence lock whose readers spun while a write was
// under way: the HL2's task outranks the main loop on the same core, so a read that began inside a write spun
// for ever with the writer never run again, and the main board hung (bench, 2026-12-22, seconds into the first
// swipe of the dial, which writes eight times a second).
static std::atomic<uint32_t> s_seq{0};  // bumped by each change of s_want, inside s_lock
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static porta_listen_t s_want;
static std::atomic<bool> s_streaming{false};  // a radio's stream is giving Listen's I/Q
static std::atomic<uint32_t> s_gen{0};        // bumped at each such stream's start
static std::atomic<const ListenSource*> s_source{nullptr};
static std::atomic<int> s_lna_db{0};
static std::atomic<uint32_t> s_lost{0};
static std::atomic<int64_t> s_clipped_us{0};  // when the ADC last clipped in the stream
static TaskHandle_t s_task = nullptr;

// The wire's sides are the DSP's, passed through as they come.
static_assert(PORTA_LISTEN_SIDE_UPPER == LISTEN_SIDE_UPPER && PORTA_LISTEN_SIDE_LOWER == LISTEN_SIDE_LOWER &&
              PORTA_LISTEN_SIDE_AM == LISTEN_SIDE_AM);

constexpr int kListenRowBins = 1024;
constexpr uint32_t kListenRowsPerSecond = 5;
constexpr int64_t kLogEveryUs = 15 * 1000 * 1000;

// Everything a stream works in, taken from PSRAM when the stream begins and given back when it ends: Listen and
// FT8 never run together, so neither holds memory while the other has the radio (maintainer, 2026-12-23).
struct ListenWork {
    listen_spectrum_t spectrum;
    listen_audio_t channel;
    float iq[2 * kListenReadFramesMax];
    uint8_t row[kListenRowBins];
    uint8_t ulaw[256];
    uint8_t audio_out[PORTA_LISTEN_AUDIO_BYTES_MAX];
    StaticStreamBuffer_t feed_struct;
};

// The ring a source asks for (ListenSource::feed_bytes): made and deleted by Listen's task, which is its one
// reader, and written by the radio's reader through listen_task_feed(). The lock is held for one write, and by
// the task while the ring comes or goes, so a write never meets a ring half made or already freed.
static SemaphoreHandle_t s_feed_lock = nullptr;
static StreamBufferHandle_t s_feed = nullptr;

void listen_task_feed(const void* bytes, size_t n)
{
    // With no ring the stream has not begun or has ended, and nothing of it is lost.
    bool lost = false;
    if (s_feed_lock && xSemaphoreTake(s_feed_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        lost = s_feed && (xStreamBufferSpacesAvailable(s_feed) < n || xStreamBufferSend(s_feed, bytes, n, 0) != n);
        xSemaphoreGive(s_feed_lock);
    }
    if (lost) {
        listen_task_note_lost(1);
    }
}

size_t listen_task_feed_read(void* out, size_t max_bytes)
{
    if (!s_feed) {
        vTaskDelay(pdMS_TO_TICKS(100));
        return 0;
    }
    return xStreamBufferReceive(s_feed, out, max_bytes, pdMS_TO_TICKS(100));
}

size_t listen_task_feed_waiting(void)
{
    return s_feed ? xStreamBufferBytesAvailable(s_feed) : 0;
}

uint32_t listen_task_wanted(porta_listen_t* out)
{
    portENTER_CRITICAL(&s_lock);
    *out = s_want;
    const uint32_t seq = s_seq.load();
    portEXIT_CRITICAL(&s_lock);
    return seq;
}

uint32_t listen_task_seq(void)
{
    return s_seq.load(std::memory_order_relaxed);
}

void listen_task_want(const porta_listen_t* want)
{
    const porta_listen_t& w = s_want;  // the main loop is its one writer
    if (w.rate != want->rate || w.center_hz != want->center_hz || w.view_lo_hz != want->view_lo_hz ||
        w.view_hi_hz != want->view_hi_hz || w.carrier_hz != want->carrier_hz || w.side != want->side) {
        portENTER_CRITICAL(&s_lock);
        s_want = *want;
        s_seq.fetch_add(1);
        portEXIT_CRITICAL(&s_lock);
    }
}

void listen_task_stream_began(const ListenSource* source, int lna_db)
{
    s_lost.store(0);
    s_lna_db.store(lna_db);
    s_source.store(source);
    s_gen.fetch_add(1);
    s_streaming = true;
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

void listen_task_stream_ended(void)
{
    s_streaming = false;
}

void listen_task_note_lost(uint32_t packets)
{
    s_lost.fetch_add(packets, std::memory_order_relaxed);
}

void listen_task_note_clipped(int64_t at_us)
{
    s_clipped_us.store(at_us, std::memory_order_relaxed);
}

void listen_task_set_lna_db(int lna_db)
{
    s_lna_db.store(lna_db);
}

static int32_t listen_offset_hz(uint32_t hz, uint32_t center_hz)
{
    const int64_t d = static_cast<int64_t>(hz) - static_cast<int64_t>(center_hz);
    return d > INT32_MAX ? INT32_MAX : d < INT32_MIN ? INT32_MIN : static_cast<int32_t>(d);
}

// Listen's own task, on the core decode has (it has nothing to decode meanwhile): the ring's I/Q into rows and
// audio. It is the ring's one reader while Listen's stream is in it.
static void listen_task(void* /*arg*/)
{
    while (true) {
        if (!s_streaming.load()) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
            continue;
        }
        const uint32_t stream_gen = s_gen.load();
        const ListenSource* const source = s_source.load();
        if (!source) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        auto* const work = static_cast<ListenWork*>(heap_caps_calloc(1, sizeof(ListenWork), MALLOC_CAP_SPIRAM));
        uint8_t* const feed_storage =
            work && source->feed_bytes ? static_cast<uint8_t*>(heap_caps_malloc(source->feed_bytes + 1, MALLOC_CAP_SPIRAM))
                                       : nullptr;
        if (!work || (source->feed_bytes && !feed_storage)) {
            ESP_LOGE(TAG, "no memory for Listen's stream (%u bytes and a ring of %u)", (unsigned)sizeof(ListenWork),
                     (unsigned)source->feed_bytes);
            heap_caps_free(feed_storage);
            heap_caps_free(work);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (feed_storage) {
            xSemaphoreTake(s_feed_lock, portMAX_DELAY);
            s_feed = xStreamBufferCreateStatic(source->feed_bytes, 1, feed_storage, &work->feed_struct);
            xSemaphoreGive(s_feed_lock);
        }
        ESP_LOGI(TAG, "stream begins: %u bytes and a ring of %u taken, %u of PSRAM free",
                 (unsigned)sizeof(ListenWork), (unsigned)source->feed_bytes,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        listen_spectrum_t& spectrum = work->spectrum;
        listen_audio_t& channel = work->channel;
        float* const iq = work->iq;
        auto& row = work->row;
        auto& ulaw = work->ulaw;
        auto& audio_out = work->audio_out;
        porta_listen_t want{};
        uint32_t seq = listen_task_wanted(&want);
        const uint32_t rate_hz = porta_listen_rate_hz(want.rate);
        const uint8_t stream_rate = want.rate;
        listen_spectrum_init(&spectrum, rate_hz, source->negate_q, kListenRowsPerSecond);
        bool audio = false, audio_stale = true, center_moved = false;
        uint8_t gen = static_cast<uint8_t>(esp_timer_get_time() >> 10);  // unlike the last stream's
        uint16_t row_number = 0;
        uint32_t audio_sent = 0;
        size_t audio_held = 0;
        int64_t next_status = 0;
        uint32_t work_us = 0;
        int64_t work_since = esp_timer_get_time();
        const auto send_status = [&] {
            porta_listen_status_t st{};
            st.gen = gen;
            st.now = want;
            st.now.rate = stream_rate;
            st.bins = kListenRowBins;
            st.floor_db = static_cast<int16_t>(LISTEN_ROW_FLOOR_DB);
            const float level = audio ? listen_audio_level_db(&channel) : -200.0f;
            st.level_db = static_cast<int8_t>(level < -128.0f ? -128.0f : level > 0.0f ? 0.0f : level);
            st.lna_db = static_cast<int8_t>(s_lna_db.load());
            st.flags = static_cast<uint8_t>((audio ? PORTA_LISTEN_FLAG_AUDIO : 0) |
                                            (audio && listen_audio_locked(&channel) ? PORTA_LISTEN_FLAG_LOCKED : 0) |
                                            (audio && listen_audio_lean(&channel) > 0 ? PORTA_LISTEN_FLAG_UPPER : 0) |
                                            (audio && listen_audio_lean(&channel) < 0 ? PORTA_LISTEN_FLAG_LOWER : 0) |
                                            (esp_timer_get_time() - s_clipped_us.load() < 1500 * 1000
                                                 ? PORTA_LISTEN_FLAG_OVERLOAD
                                                 : 0));
            const uint32_t lost = s_lost.load();
            st.lost = static_cast<uint16_t>(lost > 0xFFFFu ? 0xFFFFu : lost);
            porta_emit_listen_status(&st);
            next_status = esp_timer_get_time() + 1000 * 1000;
        };
        while (s_streaming.load() && s_gen.load() == stream_gen) {
            const size_t frames = source->read(iq, kListenReadFramesMax);
            const int64_t began = esp_timer_get_time();
            if (s_seq.load() != seq) {
                porta_listen_t now{};
                seq = listen_task_wanted(&now);
                audio_stale = audio_stale || now.carrier_hz != want.carrier_hz || now.side != want.side ||
                              now.center_hz != want.center_hz;
                center_moved = center_moved || now.center_hz != want.center_hz;
                const bool view_moved = now.center_hz != want.center_hz || now.view_lo_hz != want.view_lo_hz ||
                                        now.view_hi_hz != want.view_hi_hz;
                want = now;  // a new rate is a new stream: the HL2's task ends this one
                if (view_moved) {
                    ++gen;
                    // A block gathered across a retune is of neither place.
                    listen_spectrum_release(&spectrum);
                }
                next_status = 0;
            }
            if (audio_stale) {
                audio_stale = false;
                // The same side somewhere else: near, a dial being turned, and the audio's level carries over.
                const int32_t carrier = listen_offset_hz(want.carrier_hz, want.center_hz);
                if (audio && want.carrier_hz != 0 && channel.side == want.side) {
                    audio = listen_audio_retune(&channel, carrier) ||
                            listen_audio_init(&channel, rate_hz, source->negate_q, carrier, want.side);
                    if (audio && center_moved) {
                        // The radio went somewhere else: the carrier's place in the stream says nothing of
                        // whether this is the signal that was heard, and the samples jumped on the way.
                        listen_audio_settle(&channel);
                    }
                } else {
                    if (audio_held > 0) {
                        // Another side is another rate: what is held of the last goes before the status says so.
                        porta_emit_listen_audio(audio_sent, audio_out, audio_held);
                        audio_sent += static_cast<uint32_t>(audio_held);
                        audio_held = 0;
                    }
                    audio = want.carrier_hz != 0 &&
                            listen_audio_init(&channel, rate_hz, source->negate_q, carrier, want.side);
                }
                center_moved = false;
                next_status = 0;
            }
            if (began >= next_status) {
                send_status();
            }
            if (frames == 0) {
                continue;
            }
            if (listen_spectrum_feed(&spectrum, iq, frames)) {
                if (listen_spectrum_row(&spectrum, listen_offset_hz(want.view_lo_hz, want.center_hz),
                                        listen_offset_hz(want.view_hi_hz, want.center_hz), row, kListenRowBins)) {
                    for (int at = 0; at < kListenRowBins; at += PORTA_LISTEN_ROW_BYTES_MAX) {
                        const int n = kListenRowBins - at < static_cast<int>(PORTA_LISTEN_ROW_BYTES_MAX)
                                          ? kListenRowBins - at
                                          : static_cast<int>(PORTA_LISTEN_ROW_BYTES_MAX);
                        porta_emit_listen_row(gen, row_number, static_cast<uint16_t>(at), row + at, static_cast<size_t>(n));
                    }
                    ++row_number;
                }
                listen_spectrum_release(&spectrum);
            }
            if (audio) {
                const int n = listen_audio_process(&channel, iq, frames, ulaw, sizeof ulaw);
                for (int i = 0; i < n; ++i) {
                    audio_out[audio_held++] = ulaw[i];
                    if (audio_held == sizeof audio_out) {
                        porta_emit_listen_audio(audio_sent, audio_out, audio_held);
                        audio_sent += static_cast<uint32_t>(audio_held);
                        audio_held = 0;
                    }
                }
            }
            const int64_t ended = esp_timer_get_time();
            work_us += static_cast<uint32_t>(ended - began);
            if (ended - work_since >= kLogEveryUs) {
                ESP_LOGI(TAG, "listen: %lu ms of DSP in %lu ms, %u rows, %lu audio samples, ring %u bytes waiting",
                         (unsigned long)(work_us / 1000), (unsigned long)((ended - work_since) / 1000),
                         (unsigned)row_number, (unsigned long)audio_sent,
                         (unsigned)(source->waiting ? source->waiting() : 0));
                work_us = 0;
                work_since = ended;
            }
        }
        if (feed_storage) {
            xSemaphoreTake(s_feed_lock, portMAX_DELAY);
            StreamBufferHandle_t feed = s_feed;
            s_feed = nullptr;
            xSemaphoreGive(s_feed_lock);
            vStreamBufferDelete(feed);
            heap_caps_free(feed_storage);
        }
        heap_caps_free(work);
        ESP_LOGI(TAG, "stream ended: %u of PSRAM free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    }
}


bool listen_task_start(void)
{
    if (s_task) {
        return true;
    }
    if (!s_feed_lock) {
        s_feed_lock = xSemaphoreCreateMutex();
    }
    if (!s_feed_lock) {
        return false;
    }
    // Core 1, decode's: Listen runs only while nothing is decoded.
    if (xTaskCreatePinnedToCore(listen_task, "listen", 6144, nullptr, 4, &s_task, 1) != pdPASS) {
        s_task = nullptr;
        ESP_LOGE(TAG, "could not create Listen's task");
        return false;
    }
    return true;
}
