#include <atomic>
#include <climits>
#include <cstdio>
#include <string>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "amp_band_prime.h"
#include "adif.h"
#include "app_name.h"
#include "autoseq.h"
#include "callsign_hashtable.h"
#include "decode_budget.h"
#include "decode_limits.h"
#include "decode_pipeline.h"
#include "debug_log.h"
#include "decode_tx_state.h"
#include "flash_table_update.h"
#include "ft8_audio_pipeline.h"
#include "ft8_block_activity.h"
#include "hl2_transport.h"
#include "porta.h"
#include "porta_host.h"
#include "protocol.h"
#include "qso_log_store.h"
#include "station.h"
#include "qmx_transport.h"
#include "radio_control.h"
#include "radio_identity.h"
#include "radio_select.h"
#include "rx_source.h"
#include "storage_service.h"
#include "swr_sweep.h"
#include "tx_scheduler.h"

// docs/architecture/main_board.md (P4 (M5Stack Unit PoE-P4, U213)): shared radio_control + decode; porta (B67) on Grove
// G53/G54. TX tone scheduling (B68) is still next.

static const char *TAG = "poe_p4";

const ProtocolConfig* g_protocol = &kProtocolFT8;

// Default until station.json loads; porta_host overwrites on CONFIG_SET.
std::string g_call = "YOURCALL";

static_assert(FT8_ACTIVITY_BATCH_MAX <= PORTA_ACTIVITY_LEVELS_MAX,
              "an activity batch must fit one ACTIVITY event");
static_assert(FT8_ACTIVITY_CELLS == PORTA_ACTIVITY_CELLS && FT8_ACTIVITY_MASK_BYTES == PORTA_ACTIVITY_MASK_BYTES,
              "the pipeline's frequency mask is the event's");

static_assert((int)FT8_SLOT_UNDECODED_TX == (int)PORTA_UNDECODED_TX &&
                  (int)FT8_SLOT_UNDECODED_BUSY == (int)PORTA_UNDECODED_BUSY &&
                  (int)FT8_SLOT_UNDECODED_PAUSED == (int)PORTA_UNDECODED_PAUSED,
              "why a slot was not decoded: the pipeline's values are the event's");

static void send_undecoded(void * /*ctx*/, int64_t slot_idx, int slot_ms, ft8_slot_undecoded_t why) {
    porta_emit_undecoded((uint32_t)slot_idx, (uint8_t)(slot_ms / 100), (uint8_t)why);
}

static void send_activity(void * /*ctx*/, int channel, int ft4, int64_t slot_idx, int block_ms, int first,
                          const uint8_t *levels, const uint8_t *masks, int n, int lo_hz, int hi_hz) {
    porta_emit_activity((uint8_t)channel, (uint8_t)(ft4 ? 1 : 0), (uint32_t)slot_idx, (uint8_t)block_ms, (uint8_t)first, levels,
                        masks, (uint8_t)n, (uint16_t)lo_hz, (uint16_t)hi_hz);
}

// Which channels the radio feeds (docs/architecture/decode.md, Channels): the operating band's plan as a list
// (porta_p4_rx_plan(); station_channel.h), each a dial and a mode. The main loop works it out each pass; the
// chosen radio's source places it (rx_source.h), and a run of the pipeline is built for one plan on one source
// and ends when either changes.
struct RxPlan {
    int n = 0;
    uint32_t radio_dial_hz = 0;  // where the station puts the radio's dial for them (StationPlan)
    int station = 0;             // the station's channel, by place (station_lead_channel())
    RxChannel channels[RX_MAX_CHANNELS];
};
static portMUX_TYPE s_rx_plan_mux = portMUX_INITIALIZER_UNLOCKED;
static RxPlan s_rx_plan;                         // written by the main loop, under s_rx_plan_mux
static std::atomic<uint32_t> s_rx_plan_gen{0};   // bumped at each change
static std::atomic<uint32_t> s_run_plan_gen{0};  // the plan the pipeline's run was built for
static std::atomic<const rx_source_ops_t *> s_run_source{nullptr};  // and its source
static std::atomic<int> s_run_station{0};        // and the station's channel in it

static void rx_plan_tick(void) {
    RxPlan plan;
    plan.n = porta_p4_rx_plan(plan.channels, RX_MAX_CHANNELS);
    const StationPlan band_plan = porta_p4_station_plan();
    plan.radio_dial_hz = band_plan.radio_dial_hz;
    // The radio's band's channels come first in the plan, so a place among them is its place there.
    plan.station = station_lead_channel(band_plan.channels, band_plan.n, station_standard_ft8_dial);
    // A run is placed by each channel's mode and its dial's distance from the radio's, so a plan on one band
    // that moved whole (a band change with FT8 alone, or to a band where FT4 sits as far from FT8) keeps its
    // run: the radio follows the dial, and the slot in flight is not cut short. Channels on two bands are
    // placed by their dials themselves.
    bool same = plan.n == s_rx_plan.n && plan.station == s_rx_plan.station;
    bool moved = false;
    const char *band = plan.n > 0 ? adif_band_for_hz(plan.channels[0].dial_hz) : nullptr;
    const char *band_was = same && plan.n > 0 ? adif_band_for_hz(s_rx_plan.channels[0].dial_hz) : nullptr;
    for (int c = 0; same && c < plan.n; ++c) {
        const RxChannel &now = plan.channels[c], &was = s_rx_plan.channels[c];
        if (now == was) {
            continue;
        }
        moved = true;
        same = now.mode == was.mode &&
               (int64_t)now.dial_hz - (int64_t)plan.radio_dial_hz ==
                   (int64_t)was.dial_hz - (int64_t)s_rx_plan.radio_dial_hz &&
               band[0] && band_was && adif_band_for_hz(now.dial_hz) == band && adif_band_for_hz(was.dial_hz) == band_was;
    }
    if (same && s_rx_plan_gen.load() != 0) {
        if (moved) {
            portENTER_CRITICAL(&s_rx_plan_mux);
            s_rx_plan = plan;
            portEXIT_CRITICAL(&s_rx_plan_mux);
        }
        return;
    }
    portENTER_CRITICAL(&s_rx_plan_mux);
    s_rx_plan = plan;
    s_rx_plan_gen.fetch_add(1);
    portEXIT_CRITICAL(&s_rx_plan_mux);
}

// The channel a reply waits on, as its place in the plan, or -1: the one the station's next transmission goes
// out on, whose decode decides what that transmission is (a reply to our CQ, the partner's next message).
// Channels sharing a decode budget give it the first turn (ft8_audio_pipeline.h, reply_channel). Autoseq is the
// main loop's, so the loop works it out each pass and the decode task reads the answer.
static std::atomic<int> s_reply_channel{-1};

static void reply_channel_tick(void) {
    int reply = -1;
    AutoseqTxEntry pending;
    if (autoseq_fetch_pending_tx(pending)) {
        reply = rx_plan_channel_of(pending.channel);
    }
    s_reply_channel.store(reply, std::memory_order_relaxed);
}

// The plan's channels for the transmit trigger (tx_scheduler.h): main loop only, as the plan's writer is.
int rx_plan_channel_of(const RxChannel &channel) {
    for (int c = 0; c < s_rx_plan.n; ++c) {
        if (s_rx_plan.channels[c] == channel) {
            return c;
        }
    }
    return -1;
}

int rx_plan_station_channel(void) {
    return s_run_station.load(std::memory_order_relaxed);
}

int rx_plan_periods_ms(int *out, int max) {
    const int n = s_rx_plan.n < max ? s_rx_plan.n : max;
    for (int c = 0; c < n; ++c) {
        out[c] = s_rx_plan.channels[c].mode == RxMode::FT4 ? 7500 : 15000;
    }
    return n;
}

static int reply_channel(void * /*ctx*/) {
    return s_reply_channel.load(std::memory_order_relaxed);
}

// A radio's samples feed decode only while it is the active radio (radio_select.h); choosing another radio ends
// the pipeline run, as a QMX unplugged does, and the task starts one on the radio now chosen. So does a change
// of channels: FT4 turned on or off, or a band where its channel sits elsewhere.
static bool decode_should_stop(void *ctx) {
    const rx_source_ops_t *source = s_run_source.load();
    return !source || source->should_stop(ctx) || rx_source_active() != source ||
           s_rx_plan_gen.load() != s_run_plan_gen.load();
}

// Every channel decodes at t2/f2.
constexpr int kRxTimeOsr = 2;
constexpr int kRxFreqOsr = 2;

static void decode_audio_task(void * /*arg*/) {
    ft8_audio_pipeline_config_t cfg = {
        .tag = TAG,
        .ctx = nullptr,
        .read = nullptr,
        .should_stop = decode_should_stop,
        .on_block_processed = nullptr,
        .on_activity = send_activity,
        .on_undecoded = send_undecoded,
        .take_frontend_us = nullptr,
        .reply_channel = reply_channel,
        .n_channels = 0,
        .channels = {},
    };
    // QMX CAT/UAC comes back only after a radio power cycle (QMX quirk);
    // keep this task alive so a replug restarts decode without resetting P4.
    while (true) {
        while (true) {
            const rx_source_ops_t *source = rx_source_active();
            if (!source || !source->ready() || s_rx_plan_gen.load() == 0) {  // 0: no plan worked out yet
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
            RxPlan plan;
            portENTER_CRITICAL(&s_rx_plan_mux);
            plan = s_rx_plan;
            const uint32_t gen = s_rx_plan_gen.load();
            portEXIT_CRITICAL(&s_rx_plan_mux);
            if (plan.n == 0) {
                // No band frequency set: FT8 wherever the radio is tuned, its dial unknown.
                plan.n = 1;
                plan.channels[0] = RxChannel{0, RxMode::FT8};
            }
            // The settings refuse a plan the source cannot place (porta_host.cpp), so a refusal here is a plan
            // made for another radio in the pass before it is remade: the channels ahead of the refused one.
            RxPlacement placement;
            source->place(plan.channels, plan.n, &placement);
            if (placement.refusal && placement.refused > 0) {
                ESP_LOGW(TAG, "channel %d not placed on the %s: %s", placement.refused, source->name,
                         placement.refusal);
                plan.n = placement.refused;
                source->place(plan.channels, plan.n, &placement);
            }
            if (placement.refusal) {
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
            // Channels on more than one stream, or two of a mode, share a decode budget evenly, and one that would
            // get too little is refused (decode_plan_shares(); docs/architecture/decode.md, The work budget). One
            // channel, and FT8 with FT4 on one stream, keep their mode's own budget.
            int shared_units[RX_MAX_CHANNELS] = {};
            bool streams_differ = false;
            for (int c = 1; c < plan.n; ++c) {
                streams_differ = streams_differ || placement.placed[c].stream != placement.placed[0].stream;
            }
            int ft4[RX_MAX_CHANNELS] = {};
            for (int c = 0; c < plan.n; ++c) {
                ft4[c] = plan.channels[c].mode == RxMode::FT4 ? 1 : 0;
            }
            if (decode_plan_shared(ft4, plan.n, streams_differ ? 1 : 0)) {
                const int admitted = decode_plan_shares(ft4, plan.n, DECODE_SHARED_UNITS, shared_units);
                if (admitted < plan.n) {
                    ESP_LOGW(TAG, "%d of %d channels decoded: the rest would get too little of the shared budget",
                             admitted, plan.n);
                    debug_log_line("DECODE channels refused: too little of the shared budget for all");
                    if (admitted == 0) {
                        vTaskDelay(pdMS_TO_TICKS(1000));
                        continue;
                    }
                    plan.n = admitted;
                    source->place(plan.channels, plan.n, &placement);
                }
            }
            const int station = plan.station < plan.n ? plan.station : 0;  // 0: it was one of those cut above
            for (int c = 0; c < plan.n; ++c) {
                cfg.channels[c] = {
                    .channel = c,
                    .mode = plan.channels[c].mode == RxMode::FT4 ? &kProtocolFT4 : &kProtocolFT8,
                    .time_osr = kRxTimeOsr,
                    .freq_osr = kRxFreqOsr,
                    .dial_offset_hz = (int32_t)((int64_t)plan.channels[c].dial_hz - (int64_t)placement.radio_dial_hz),
                    .station = c == station,
                    // A channel on another stream than the station's is on another band (rx_placement.h).
                    .band_label = placement.placed[c].stream != placement.placed[station].stream
                                      ? adif_band_for_hz(plan.channels[c].dial_hz)
                                      : nullptr,
                    .shared_units = shared_units[c],
                };
                if (shared_units[c] > 0) {
                    ESP_LOGI(TAG, "channel %d: %s at %lu Hz, %d units a period of the shared budget", c,
                             cfg.channels[c].mode->name, (unsigned long)plan.channels[c].dial_hz, shared_units[c]);
                }
                if (cfg.channels[c].band_label) {
                    ESP_LOGI(TAG, "%s on %s too, at %lu Hz", cfg.channels[c].mode->name, cfg.channels[c].band_label,
                             (unsigned long)plan.channels[c].dial_hz);
                } else if (c != station) {
                    ESP_LOGI(TAG, "%s beside %s, its dial %+ld Hz from the radio's", cfg.channels[c].mode->name,
                             plan.channels[station].mode == RxMode::FT4 ? kProtocolFT4.name : kProtocolFT8.name,
                             (long)cfg.channels[c].dial_offset_hz);
                }
            }
            cfg.n_channels = plan.n;
            cfg.read = source->read;
            cfg.take_frontend_us = source->take_frontend_us;
            // The station's mode: its channel's, FT4's when the band listens to FT4 alone.
            g_protocol = cfg.channels[station].mode;
            s_run_station.store(station, std::memory_order_relaxed);
            source->set_placement(&placement);
            s_run_plan_gen.store(gen);
            s_run_source.store(source);
            ESP_LOGI(TAG, "%s streaming; starting decode pipeline in %s", source->name, g_protocol->name);
            break;
        }
        porta_p4_set_decode_failed(false);
        if (!ft8_audio_pipeline_run(&cfg)) {
            // Could not start (RAM, a task), so nothing will decode until it can. Say so once, on
            // the phone as well as here, and wait before trying again rather than every 60 ms.
            ESP_LOGE(TAG, "decode pipeline could not start: the radio is up but nothing will decode");
            debug_log_line("DECODE pipeline could not start: no RAM or task; retrying every 10 s");
            porta_p4_set_decode_failed(true);
            vTaskDelay(pdMS_TO_TICKS(10000));
            continue;
        }
        ESP_LOGW(TAG, "decode_audio_task: pipeline exited (the radio's stream stopped or another was chosen)");
    }
}

extern "C" void app_main(void) {
    ESP_LOGI(TAG, MICROFT8_APP_NAME " PoE-P4 (Phase 3: porta/companion) booted");

    // Before storage mounts and before another task can write flash (flash_table_update.cpp).
    flash_table_update_at_boot();

    const esp_err_t storage_err = storage_service_init();
    if (storage_err != ESP_OK) {
        ESP_LOGE(TAG, "storage_service_init failed: %s", esp_err_to_name(storage_err));
    }
    // Before decoding starts, so the journal's load does not share the P4 with it (docs/architecture/logging.md).
    qso_log_store_start();

    hashtable_init();
    autoseq_init();
    porta_p4_station_boot();
    porta_p4_adif_register();

    // Settings > Radio, applied again live on every change (radio_select.h).
    radio_select_apply(porta_p4_station_radio());
    porta_start();

    xTaskCreatePinnedToCore(decode_audio_task, "decode_audio", 8192, nullptr, 4, nullptr, 1);

    int ticks = 0;
    while (true) {
        porta_tick();
        porta_p4_companion_status_tick();
        porta_p4_tx_hud_tick();
        radio_control_dial_tick();
        porta_p4_radio_push_tick();
        porta_p4_listen_tick();
        // The decode task hands each slot here: this loop alone touches autoseq
        // and the armed TX (docs/architecture/main_board.md, P4).
        decode_pipeline_apply();
        rx_plan_tick();
        reply_channel_tick();
        tx_scheduler_tick();
        amp_band_prime_tick(esp_timer_get_time() / 1000);
        // A sweep request accepted just before a TX started waits for it to end; one already
        // running is always ticked, so it can de-key.
        if (!decode_tx_state_get_tx_active() || swr_sweep_active()) {
            swr_sweep_tick(esp_timer_get_time() / 1000);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        // IQ mode at each CAT link-up, read back (architecture/radio.md, The QMX's receive output).
        const bool rx_busy = decode_tx_state_get_tx_active() || porta_p4_tune_active() ||
                             amp_band_prime_busy() || swr_sweep_busy();
        switch (radio_control_rx_path_tick(rx_busy)) {
            case RADIO_RX_PATH_MISMATCH:
                debug_log_line("Q9 reads audio, not IQ: nothing will decode");
                break;
            case RADIO_RX_PATH_NO_REPLY:
                debug_log_line("Q9 unanswered: the QMX firmware may lack IQ mode; nothing will decode");
                break;
            case RADIO_RX_PATH_NONE:
            case RADIO_RX_PATH_MATCHED:
                break;
        }
        radio_identity_tick(rx_busy);
        // Set by qmx_transport on every CAT open, and by a channels write that moved the radio's dial while a
        // transmission was on (porta_host_config_set()); retried until it lands. Held until the radio has said
        // who it is, so the dial is set from its own section and never another radio's band.
        if (decode_tx_state_get_cdc_initial_sync_pending() && radio_control_ready() && radio_identity_settled() &&
            !decode_tx_state_get_tx_active() && !porta_p4_tune_active() && !amp_band_prime_busy() &&
            !swr_sweep_busy() &&
            porta_p4_sync_vfo("QMX connect") == nullptr) {
            decode_tx_state_set_cdc_initial_sync_pending(false);
        }
        if (++ticks >= 500) {  // ~5 s at 10 ms
            ticks = 0;
            ESP_LOGI(TAG, "alive call=%s", g_call.c_str());
        }
    }
}
