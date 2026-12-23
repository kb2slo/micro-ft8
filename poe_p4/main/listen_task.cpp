// Listen's own task: see listen_task.h.
#include "listen_task.h"

#include <atomic>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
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

constexpr int kListenRowBins = 1024;
constexpr uint32_t kListenRowsPerSecond = 5;
constexpr int64_t kLogEveryUs = 15 * 1000 * 1000;
static EXT_RAM_BSS_ATTR listen_spectrum_t s_spectrum;
static EXT_RAM_BSS_ATTR listen_audio_t s_audio;
static EXT_RAM_BSS_ATTR float s_frames[2 * kListenReadFramesMax];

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
        w.view_hi_hz != want->view_hi_hz || w.carrier_hz != want->carrier_hz || w.lower != want->lower) {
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
    static uint8_t row[kListenRowBins];
    static uint8_t ulaw[256];
    static uint8_t audio_out[PORTA_LISTEN_AUDIO_BYTES_MAX];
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
        porta_listen_t want{};
        uint32_t seq = listen_task_wanted(&want);
        const uint32_t rate_hz = porta_listen_rate_hz(want.rate);
        const uint8_t stream_rate = want.rate;
        listen_spectrum_init(&s_spectrum, rate_hz, source->negate_q, kListenRowsPerSecond);
        bool audio = false, audio_stale = true;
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
            const float level = audio ? listen_audio_level_db(&s_audio) : -200.0f;
            st.level_db = static_cast<int8_t>(level < -128.0f ? -128.0f : level > 0.0f ? 0.0f : level);
            st.lna_db = static_cast<int8_t>(s_lna_db.load());
            st.flags = static_cast<uint8_t>((audio ? PORTA_LISTEN_FLAG_AUDIO : 0) |
                                            (esp_timer_get_time() - s_clipped_us.load() < 1500 * 1000
                                                 ? PORTA_LISTEN_FLAG_OVERLOAD
                                                 : 0));
            const uint32_t lost = s_lost.load();
            st.lost = static_cast<uint16_t>(lost > 0xFFFFu ? 0xFFFFu : lost);
            porta_emit_listen_status(&st);
            next_status = esp_timer_get_time() + 1000 * 1000;
        };
        while (s_streaming.load() && s_gen.load() == stream_gen) {
            const size_t frames = source->read(s_frames, kListenReadFramesMax);
            const int64_t began = esp_timer_get_time();
            if (s_seq.load() != seq) {
                porta_listen_t now{};
                seq = listen_task_wanted(&now);
                audio_stale = audio_stale || now.carrier_hz != want.carrier_hz || now.lower != want.lower ||
                              now.center_hz != want.center_hz;
                const bool view_moved = now.center_hz != want.center_hz || now.view_lo_hz != want.view_lo_hz ||
                                        now.view_hi_hz != want.view_hi_hz;
                want = now;  // a new rate is a new stream: the HL2's task ends this one
                if (view_moved) {
                    ++gen;
                    // A block gathered across a retune is of neither place.
                    listen_spectrum_release(&s_spectrum);
                }
                next_status = 0;
            }
            if (audio_stale) {
                audio_stale = false;
                // The same sideband somewhere else is a dial being turned: the audio's level carries over.
                const int32_t carrier = listen_offset_hz(want.carrier_hz, want.center_hz);
                if (audio && want.carrier_hz != 0 && s_audio.lower == (want.lower != 0)) {
                    audio = listen_audio_retune(&s_audio, carrier) ||
                            listen_audio_init(&s_audio, rate_hz, source->negate_q, carrier, want.lower != 0);
                } else {
                    audio = want.carrier_hz != 0 &&
                            listen_audio_init(&s_audio, rate_hz, source->negate_q, carrier, want.lower != 0);
                }
                next_status = 0;
            }
            if (began >= next_status) {
                send_status();
            }
            if (frames == 0) {
                continue;
            }
            if (listen_spectrum_feed(&s_spectrum, s_frames, frames)) {
                if (listen_spectrum_row(&s_spectrum, listen_offset_hz(want.view_lo_hz, want.center_hz),
                                        listen_offset_hz(want.view_hi_hz, want.center_hz), row, kListenRowBins)) {
                    for (int at = 0; at < kListenRowBins; at += PORTA_LISTEN_ROW_BYTES_MAX) {
                        const int n = kListenRowBins - at < static_cast<int>(PORTA_LISTEN_ROW_BYTES_MAX)
                                          ? kListenRowBins - at
                                          : static_cast<int>(PORTA_LISTEN_ROW_BYTES_MAX);
                        porta_emit_listen_row(gen, row_number, static_cast<uint16_t>(at), row + at, static_cast<size_t>(n));
                    }
                    ++row_number;
                }
                listen_spectrum_release(&s_spectrum);
            }
            if (audio) {
                const int n = listen_audio_process(&s_audio, s_frames, frames, ulaw, sizeof ulaw);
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
    }
}


bool listen_task_start(void)
{
    if (s_task) {
        return true;
    }
    // Core 1, decode's: Listen runs only while nothing is decoded.
    if (xTaskCreatePinnedToCore(listen_task, "listen", 6144, nullptr, 4, &s_task, 1) != pdPASS) {
        s_task = nullptr;
        ESP_LOGE(TAG, "could not create Listen's task");
        return false;
    }
    return true;
}
