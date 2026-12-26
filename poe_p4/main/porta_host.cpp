#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <strings.h>

#include "adif.h"
#include "adif_logger.h"
#include "amp_band_prime.h"
#include "app_name.h"
#include "autoseq.h"
#include "decode_pipeline.h"
#include "decode_fields.h"
#include "decode_sync.h"
#include "debug_log.h"
#include "decode_tx_state.h"
#include "dial_history.h"
#include "station_channel.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "flash_table_update.h"
#include "hl2_proto.h"
#include "hl2_radio.h"
#include "hl2_transport.h"
#include "hl2_tx.h"
#include "porta.h"
#include "porta_out_queue.h"
#include "porta_proto.h"
#include "swr_trip.h"
#include "porta_host.h"
#include "qmx_iq_channel.h"
#include "qmx_transport.h"
#include "queue_event.h"
#include "qso_browse.h"
#include "radio_select.h"
#include "radio_control.h"
#include "rx_source.h"
#include "tx_ready.h"
#include "tx_timing.h"
#include "rtc_core.h"
#include "station.h"
#include "station_file.h"
#include "station_storage.h"
#include "qso_log_store.h"
#include "storage_service.h"
#include "swr_sweep.h"
#include "tx_scheduler.h"

#include <ctime>

// B67–B70: the station's settings + Connect/VFO + CAT TX + Operate reply/cancel/FT/tune.

static const char *TAG = "porta_host";

extern std::string g_call;

static StationSettings s_station;
static bool s_seeded = false;
static bool s_tune = false;
static std::atomic<uint32_t> s_amp_prime_end_ms{0};

extern AdifLoggerDedupe s_adif_logger_dedupe;

static std::string grid_ft8_4(const std::string &grid) {
    if (grid.size() <= 4) {
        return grid;
    }
    return grid.substr(0, 4);
}

static void sync_autoseq_station(void) {
    autoseq_set_station(s_station.call, grid_ft8_4(s_station.grid));
    autoseq_set_skip_tx1(s_station.skip_tx1);
    autoseq_set_tries(s_station.tries);
    autoseq_set_cq_tries(s_station.cq_tries);
    autoseq_set_cq_modifier(s_station.cq_mod);
}

// The station call: g_call for this loop, and a copy for the decode task,
// which never reads g_call (docs/architecture/main_board.md, P4).
static void set_station_call(void) {
    g_call = s_station.call;
    decode_pipeline_set_my_call(g_call);
}

// The settings of a station nothing has been saved for, and of a kind of radio never yet chosen.
static StationSettings station_defaults(void) {
    StationSettings s;
    station_settings_init(&s);
    station_parse("channels=FT8@3573\n", &s);
    s.offset_hz = 1500;
    s.cq_mod.clear();
    s.skip_tx1 = false;
    s.call = "YOURCALL";
    s.grid = "CM97";
    s.offset_src = 0;  // RANDOM
    s.radio = 2;       // QMX (also station_settings_init)
    s.gps_baud = 115200;
    s.comment1 = MICROFT8_APP_NAME " / /Radio";
    s.active_bands = "80 40 30 20 17 15 12 10";
    s.tries = AUTOSEQ_TRIES;
    s.cq_tries = AUTOSEQ_CQ_TRIES;
    return s;
}

static void station_seed_adv_defaults(void) {
    s_station = station_defaults();
    set_station_call();
    s_seeded = true;
    sync_autoseq_station();
}

static void ensure_seeded(void) {
    if (!s_seeded) {
        station_seed_adv_defaults();
    }
}

static void persist_station(void) { station_storage_save(s_station); }

static uint16_t radio_band_mask(int radio);

// The first `max` channels of the list in `st`, in its order, whether or not the radio places them. Returns how many.
static int listed_channels(const StationSettings &st, RxChannel *out, int max) {
    int n = 0;
    for (const StationChannel &c : st.channels) {
        if (n < max) {
            out[n++] = RxChannel{station_dial_hz(c.khz), c.ft4 ? RxMode::FT4 : RxMode::FT8};
        }
    }
    return n;
}

static int rx_plan_wanted(const StationSettings &st, const StationPlan &operating, RxChannel *out, int max);
static StationPlan station_current_plan(void);
static StationPlan band_plan(const StationSettings &st, int band);

// A list read from the file, or carried to another radio, on a band that radio does not have (one a channels write
// refuses, channels_refusal()) is cut to the bands it has, so receive does not stop on it; then to the channels
// the radio places, the first of them (porta_p4_rx_plan() decodes no more), so the list the page draws is the one
// decoded: an HL2's three bands carried to a QMX showed four slot bars with one channel heard (bench, 2026-12-20).
// Kept in RAM; the file takes it at the next write.
static void keep_radio_bands(const char *when) {
    const std::string was = station_channels_text(s_station);
    if (station_keep_radio_bands(&s_station, radio_band_mask(s_station.radio))) {
        ESP_LOGW(TAG, "%s: channels %s cut to %s, the bands this radio has", when, was.c_str(),
                 station_channels_text(s_station).c_str());
    }
    const rx_source_ops_t *source = rx_source_for_radio(s_station.radio);
    RxChannel wanted[RX_MAX_CHANNELS];
    const int n = listed_channels(s_station, wanted, RX_MAX_CHANNELS);
    RxPlacement placement;
    if (!source || n < 1) {
        return;
    }
    source->place(wanted, n, &placement);
    const std::string whole = station_channels_text(s_station);
    if (placement.refusal && placement.refused > 0 && station_keep_first_channels(&s_station, placement.refused)) {
        ESP_LOGW(TAG, "%s: channels %s cut to %s, what this radio places (%s)", when, whole.c_str(),
                 station_channels_text(s_station).c_str(), placement.refusal);
    }
}

static void load_station_from_storage(void) {
    station_seed_adv_defaults();
    station_storage_load(&s_station);
    keep_radio_bands("load");
    set_station_call();
    sync_autoseq_station();
    ESP_LOGI(TAG, "station call=%s grid=%s radio=%s", s_station.call.c_str(), s_station.grid.c_str(),
             station_radio_section(s_station.radio));
}

// Band `band`'s channels in `st`, each dial in Hz by the station's one conversion (station_dial_hz()), so a dial is the
// same Hz wherever it is read and the page's. Returns how many, at most `max`. No heap: the main loop works the plan out
// each pass.
static int band_channels(const StationSettings &st, int band, RxChannel *out, int max) {
    int n = 0;
    for (const StationChannel &c : st.channels) {
        if (c.band == band && n < max) {
            out[n++] = RxChannel{station_dial_hz(c.khz), c.ft4 ? RxMode::FT4 : RxMode::FT8};
        }
    }
    return n;
}

// The radio's band's plan: the radio's dial and the channels heard there (station_channel.h).
static StationPlan station_current_plan(void) {
    return band_plan(s_station, station_radio_band(s_station));
}

// Where the station puts the radio's dial (StationPlan): on a QMX, where it hears every channel, which may be on none.
static int station_freq_hz(void) {
    return (int)station_current_plan().radio_dial_hz;
}

// The dial band `band` is primed on with no transmission to name one: its first channel's, never the radio's own, which
// may be no channel's. A band not listened to, its standard FT8's.
static uint32_t band_channel_hz(int band) {
    RxChannel first{};
    return band_channels(s_station, band, &first, 1) ? first.dial_hz : station_dial_hz(kStationFt8DefaultKhz[band]);
}

// The channel Tune was pressed on (porta_host_tune()): its dial is the carrier's.
static RxChannel s_tune_channel{};

// The tone of Tune and the amplifier prime: the operator's own offset when the cursor sets it, else 1500 Hz.
static int tune_tone_hz(void) {
    return (s_station.offset_src == 1) ? s_station.offset_hz : 1500;  // 1=CURSOR
}

// The carrier Tune uses, on its channel's dial, whatever radio is chosen (radio_control_set_tune()).
static esp_err_t tune_carrier_on(void) {
    return radio_control_set_tune(true, (int)s_tune_channel.dial_hz, tune_tone_hz(), station_freq_hz());
}

// The dial the prime's pulse under way is on (request_amp_band_prime()).
static std::atomic<uint32_t> s_prime_dial_hz{0};

// The amplifier prime's pulse, on the dial of the channel it is for.
static esp_err_t prime_carrier_on(void) {
    return radio_control_set_prime(true, (int)s_prime_dial_hz.load(), tune_tone_hz(), station_freq_hz());
}

static esp_err_t tune_carrier_off(void) {
    return radio_control_set_tune(false, 0, 0, 0);
}

static const amp_band_prime_io_t k_amp_prime_io = {prime_carrier_on, tune_carrier_off};

// Why the radio refused the carrier just asked of it, in its own words when it has any (an HL2: a latch still
// set, a hot board, no filter here), else `otherwise`. While transmit is held the radio was never asked, so what
// it said last is about an earlier carrier.
static const char *tune_refusal(const char *otherwise) {
    radio_tx_status_t status = {};
    const bool said = !radio_control_tx_held() && radio_control_tx_status(&status) && status.refusal;
    return said ? status.refusal : otherwise;
}

static void amp_band_prime_event(const amp_band_prime_event_t *event, void * /*user*/) {
    s_amp_prime_end_ms.store((uint32_t)(esp_timer_get_time() / 1000));
    if (event->kind == AMP_BAND_PRIME_DONE) {
        ESP_LOGI(TAG, "amplifier band prime: %d ms Tune pulse complete",
                 AMP_BAND_PRIME_PULSE_MS);
        return;
    }
    const char *why = "cancelled";
    switch (event->abort_reason) {
        case AMP_BAND_PRIME_ABORT_CANCELLED:
            why = "cancelled";
            break;
        case AMP_BAND_PRIME_ABORT_RADIO:
            why = tune_refusal("the radio refused the carrier");
            break;
        case AMP_BAND_PRIME_ABORT_STALLED:
            why = "main loop stalled";
            break;
    }
    ESP_LOGW(TAG, "amplifier band prime aborted: %s", why);
}

// The band the amplifier was last put on: that of the last RF, a prime, a transmission or Tune, or a prime tried
// where the radio has no carrier. A transmission due on another band primes first (porta_p4_amp_prime_ahead(),
// porta_p4_amp_prime_before_tx()). AMP_BAND_PRIME_NONE at boot, and after a sweep, which leaves the amplifier on
// whichever band its last point sensed.
static std::atomic<int> s_primed_band{AMP_BAND_PRIME_NONE};

static int band_of_dial(uint32_t dial_hz) {
    return dial_hz ? station_band_of_khz(dial_hz / 1000.0) : -1;
}

static const char *band_name(int band) {
    return band >= 0 && band < kStationBandCount ? kStationBandNames[band] : "?";
}

// The lead the pulse is keyed with (tx_timing.h): the pulse is that much longer.
static int amp_prime_lead_ms(void) {
    const radio_control_capabilities_t *caps = radio_control_get_capabilities();
    return tune_start_to_rf_ms(porta_p4_station_tx_min_delay_ms(), caps->key_to_rf_ms, caps->handover_ms);
}

// A pulse on `dial_hz`, a channel's, so an RF-sensing amplifier is on its band before the transmission that wants it.
static void request_amp_band_prime(uint32_t dial_hz) {
    const int band = band_of_dial(dial_hz);
    if (!station_amp_prime_on_band_change(s_station)) {
        return;
    }
    if (band < 0) {
        ESP_LOGI(TAG, "amplifier band prime skipped: every band listened to is receive only");
        return;
    }
    if (!porta_p4_station_call_ok()) {
        ESP_LOGW(TAG, "amplifier band prime skipped: no callsign set");
        return;
    }
    if (s_tune || swr_sweep_busy() || amp_band_prime_busy()) {
        ESP_LOGW(TAG, "amplifier band prime skipped: another radio operation is active");
        return;
    }
    const int lead_ms = amp_prime_lead_ms();
    s_prime_dial_hz.store(dial_hz);
    switch (amp_band_prime_request_start(radio_control_has_tune() ? &k_amp_prime_io : nullptr, lead_ms,
                                         amp_band_prime_event, nullptr)) {
        case AMP_BAND_PRIME_START_OK:
            ESP_LOGI(TAG, "amplifier band prime queued on %s", band_name(band));
            s_primed_band.store(band);
            break;
        case AMP_BAND_PRIME_START_BUSY:
            ESP_LOGW(TAG, "amplifier band prime skipped: already busy");
            break;
        case AMP_BAND_PRIME_START_UNSUPPORTED:
            ESP_LOGW(TAG, "amplifier band prime skipped: radio has no Tune carrier");
            s_primed_band.store(band);  // tried: never asked again for this band
            break;
    }
}

// A band never keyed on (receive only) is never primed either: its transmission is refused at tx_start().
static bool amp_prime_wanted(int band) {
    return band >= 0 && !station_rx_only_band(s_station, band) &&
           amp_band_prime_needed(station_amp_prime_on_band_change(s_station), s_primed_band.load(), band);
}

void porta_p4_amp_prime_ahead(uint32_t dial_hz, int slot_ms) {
    const int band = band_of_dial(dial_hz);
    // Tune or a sweep keys the radio itself; asked each tick, the prime waits them out rather than log a refusal.
    if (s_tune || swr_sweep_busy() || !amp_prime_wanted(band) ||
        !amp_band_prime_quiet(slot_ms, amp_prime_lead_ms())) {
        return;
    }
    ESP_LOGI(TAG, "amplifier band prime ahead of the next TX on %s, in the slot's quiet end", band_name(band));
    request_amp_band_prime(dial_hz);
}

bool porta_p4_amp_prime_before_tx(uint32_t dial_hz) {
    const int band = band_of_dial(dial_hz);
    if (!amp_prime_wanted(band)) {
        return false;
    }
    ESP_LOGI(TAG, "amplifier band prime before the TX on %s: it comes late in its slot", band_name(band));
    request_amp_band_prime(dial_hz);
    return amp_band_prime_busy();
}

void porta_p4_amp_rf_on(uint32_t dial_hz) {
    const int band = band_of_dial(dial_hz);
    if (band >= 0) {
        s_primed_band.store(band);
    }
}

int porta_p4_amp_primed_band(void) {
    return s_primed_band.load();
}

// A sync sets the radio in several commands and the radio answers each with its state (AI2;), so
// the pushed states in between are not the radio's own doing. The push tick waits out a sync and
// kRadioPushQuietMs after it, then sends the state the radio settled on.
static std::atomic<int> s_syncing{0};
static std::atomic<uint32_t> s_sync_end_ms{0};
static constexpr uint32_t kRadioPushQuietMs = 150;
static constexpr uint32_t kRadioStateAskMs = 1000;  // between asks for a state the radio has not said

static uint32_t uptime_ms() {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

struct SyncGuard {
    SyncGuard() { s_syncing.fetch_add(1); }
    ~SyncGuard() {
        s_sync_end_ms.store(uptime_ms());
        s_syncing.fetch_sub(1);
    }
};

bool porta_host_listen_active(void);  // below: Listen has the radio

// nullptr = VFO updated (or already at target with CAT up). Non-null = why not.
static const char *sync_vfo(const char *reason) {
    SyncGuard guard;
    const int freq_hz = station_freq_hz();
    if (freq_hz <= 0) {
        return "no band frequency";
    }
    if (radio_select_hl2_feeds_decode()) {
        // The HL2 has no CAT: its receiver's NCO follows the dial (hl2_transport.h). Never under a transmission,
        // as for a QMX below: the dial picks the low-pass filter the transmitter is playing through.
        if (decode_tx_state_get_tx_active()) {
            ESP_LOGW(TAG, "VFO sync skipped (%s): TX active", reason ? reason : "");
            return "TX active";
        }
        hl2_transport_set_dial((uint32_t)freq_hz);
        return nullptr;
    }
    if (!radio_control_ready()) {
        ESP_LOGW(TAG, "VFO sync skipped (%s): CAT not ready (want %d Hz)",
                 reason ? reason : "", freq_hz);
        return "CAT not ready";
    }
    // Never retune under a transmission: a TX cancel lands on the scheduler's
    // next tick, so the app's cancel-then-change-band can still find one on air.
    if (decode_tx_state_get_tx_active()) {
        ESP_LOGW(TAG, "VFO sync skipped (%s): TX active", reason ? reason : "");
        return "TX active";
    }
    if (s_tune) {
        return "Tune active";
    }
    if (swr_sweep_busy()) {
        return "SWR sweep active";
    }
    if (porta_host_listen_active()) {
        return "Listen is on";
    }
    if (amp_band_prime_busy()) {
        return "amp band prime active";
    }
    radio_control_end_tx();  // RX mode first (idempotent)
    const esp_err_t err = radio_control_sync_frequency_mode(freq_hz);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "VFO sync failed (%s) freq=%d: %s", reason ? reason : "", freq_hz,
                 esp_err_to_name(err));
        return "CAT sync failed";
    }
    ESP_LOGI(TAG, "VFO sync ok (%s) freq=%d", reason ? reason : "", freq_hz);
    // What the radio says of itself, for the radio bar (docs/architecture/webapp.md, The radio bar); the reply
    // lands in the config snapshot. Not an error if the radio cannot say.
    (void)radio_control_query_state();
    // And its state whenever that changes, a knob turn above all; the read above and on panel open stay for firmware
    // that does not answer AI2;. At every sync, since the QMX forgets it when it is power cycled, a query at link-up
    // can go unanswered, and asking again changes nothing. There is no AI0; here: the P4 has no clean stop to send it.
    (void)radio_control_set_push(true);
    // Once per connection: the version does not change, and the parser keeps it until the radio goes.
    char fw[16];
    if (!radio_control_get_version(fw, sizeof(fw))) {
        (void)radio_control_query_version();
    }
    return nullptr;
}

static volatile bool s_decode_failed = false;

void porta_p4_set_decode_failed(bool failed) {
    s_decode_failed = failed;
}

void porta_p4_station_boot(void) {
    load_station_from_storage();
}

bool porta_p4_radio_identified(const char *identity) {
    if (!station_storage_identify(identity, &s_station, station_defaults())) {
        return false;
    }
    (void)sync_vfo("radio identified");
    return true;
}

const char *porta_p4_sync_vfo(const char *reason) {
    ensure_seeded();
    return sync_vfo(reason);
}

static bool log_adif_entry(const std::string &dxcall, const std::string &dxgrid, int rst_sent,
                           int rst_rcvd, RxChannel channel) {
    ensure_seeded();
    AdifStationSnapshot station;
    station.call = s_station.call;
    station.my_gridsquare = grid_ft8_4(s_station.grid);
    station.mode = channel.mode == RxMode::FT4 ? "FT4" : "FT8";
    // The QSO's own dial, its channel's, as WSJT-X logs it: FT4's beside FT8 is FT8's plus the band's FT4 offset.
    station.freq_mhz = adif_freq_mhz(channel.dial_hz);
    // And its own band: a QSO on another band the station listens to is logged there.
    station.band_name = adif_band_for_hz(channel.dial_hz);
    if (station.band_name.empty()) {
        const int idx = station_radio_band(s_station);
        station.band_name = (idx >= 0 && idx < kStationBandCount) ? kStationBandNames[idx] : "";
    }
    station.raw_comment = s_station.comment1;
    // The radio the station is set to, a QMX by its own name for itself, so a QMX+ logs as one (adif_radio_name()).
    {
        radio_config_t rc;
        station.radio_name = adif_radio_name(s_station.radio == kStationRadioHl2,
                                             radio_control_get_config(&rc) ? rc.model : "");
    }
    // No GPS on the P4 (docs/architecture/main_board.md) -- nothing to
    // override the configured grid with for "/Grid".
    station.grid_for_macro = s_station.grid;
    station.act_refs = s_station.act_refs;
    return adif_log_entry(dxcall, dxgrid, rst_sent, rst_rcvd, station, &s_adif_logger_dedupe);
}

StationDials porta_p4_station_dials(void) {
    ensure_seeded();
    StationDials d;
    d.plan = station_current_plan();
    d.reported_dial_hz = dial_history_at(rtc_now_ms());
    return d;
}

// What the log knows of a decode's sender (docs/architecture/webapp.md, Worked and activation cues on decodes):
// on the band it was heard on (the station's, where the dial names none), today's UTC date for a dupe, its
// references at an activation.
static uint8_t station_worked(const char *call, uint32_t dial_hz) {
    ensure_seeded();
    const int idx = station_radio_band(s_station);
    const char *band = adif_band_for_hz(dial_hz);
    if (!band[0]) {
        band = (idx >= 0 && idx < kStationBandCount) ? kStationBandNames[idx] : "";
    }
    uint32_t today = 0;
    if (rtc_is_set()) {
        const time_t now = static_cast<time_t>(rtc_now_ms() / 1000);
        struct tm t {};
        gmtime_r(&now, &t);
        today = static_cast<uint32_t>((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
    }
    static_assert(kQsoWorkedDupe == PORTA_WORKED_DUPE && kQsoWorkedBand == PORTA_WORKED_BAND &&
                      kQsoWorkedEver == PORTA_WORKED_EVER,
                  "the log's marks are the wire's");
    return qso_log_store_worked(call, band, today, s_station.act_refs.c_str());
}

const char *porta_p4_station_rx_only_refusal(uint32_t dial_hz) {
    return station_rx_only_refusal(s_station, adif_band_for_hz(dial_hz));
}

// The channels of the receive plan in force (main.cpp), any band's, while the radio is on the station's dial.
// Not one on a receive-only band: a call to us there is decoded and shown, and starts no QSO.
static bool station_listens_now(RxChannel channel) {
    return station_on_dial(porta_p4_station_dials()) && rx_plan_channel_of(channel) >= 0 &&
           !porta_p4_station_rx_only_refusal(channel.dial_hz);
}

void porta_p4_adif_register(void) {
    autoseq_set_adif_callback(log_adif_entry);
    decode_pipeline_set_channel_listened(station_listens_now);
    decode_pipeline_set_worked(station_worked);
    // The heard ring's 4.4 MB is cleared here, at boot before decoding starts, not on the main loop at the
    // first slot's decodes (docs/architecture/decode.md, The heard ring).
    (void)decode_pipeline_heard();
    autoseq_set_recent_qso_callback(decode_pipeline_recently_logged);
    autoseq_set_heard_grid_callback(decode_pipeline_heard_grid);
    ESP_LOGI(TAG, "ADIF archive callback registered");
}

int porta_p4_station_freq_hz(void) {
    ensure_seeded();
    return station_freq_hz();
}

int porta_p4_station_offset_hz(void) {
    ensure_seeded();
    return s_station.offset_hz;
}

int porta_p4_station_radio(void) {
    ensure_seeded();
    return s_station.radio;
}

bool porta_p4_tune_active(void) {
    return s_tune;
}

StationPlan porta_p4_station_plan(void) {
    ensure_seeded();
    return station_current_plan();
}

// Band `band`'s plan in `st`, as if it were the radio's band.
static StationPlan band_plan(const StationSettings &st, int band) {
    RxChannel channels[RX_MAX_CHANNELS];
    const int n = band_channels(st, band, channels, RX_MAX_CHANNELS);
    const rx_source_ops_t *source = rx_source_for_radio(st.radio);
    return station_plan(channels, n, source ? source->place : nullptr);
}

// Every channel `st` wants: the radio's band's first, then each other band listened to, in band order. Returns how
// many there are, which may be more than the `max` written.
static int rx_plan_wanted(const StationSettings &st, const StationPlan &operating, RxChannel *out, int max) {
    int n = 0;
    const auto add = [&](const StationPlan &plan) {
        for (int i = 0; i < plan.n; ++i, ++n) {
            if (n < max) {
                out[n] = plan.channels[i];
            }
        }
    };
    add(operating);
    const int own = station_radio_band(st);
    for (int band = 0; n > 0 && band < kStationBandCount; ++band) {
        if (band != own && station_band_listened(st, band)) {
            add(band_plan(st, band));
        }
    }
    return n;
}

int porta_p4_rx_plan(RxChannel *out, int max) {
    ensure_seeded();
    int n = rx_plan_wanted(s_station, station_current_plan(), out, max);
    n = n > max ? max : n;
    // Only what the radio places: CONFIG refuses a band the radio cannot carry (below), so what is cut here is a
    // choice made for another radio, or before a band's channels changed.
    const rx_source_ops_t *source = rx_source_for_radio(s_station.radio);
    RxPlacement placement;
    if (source && n > 0) {
        source->place(out, n, &placement);
        if (placement.refusal && placement.refused > 0 && placement.refused < n) {
            n = placement.refused;
        }
    }
    return n;
}

bool porta_p4_station_amp_swr_guard(void) {
    ensure_seeded();
    return station_amp_swr_guard(s_station);
}

int porta_p4_station_tx_min_delay_ms(void) {
    ensure_seeded();
    return station_tx_min_delay_ms(s_station);
}

int porta_p4_station_hl2_power_mw(void) {
    ensure_seeded();
    return station_hl2_power_in_force(s_station, kHl2TxMaxMilliwatts);
}

bool porta_p4_station_call_ok(void) {
    ensure_seeded();
    return tx_call_ok(s_station.call.c_str());
}

int porta_p4_station_offset_src(void) {
    ensure_seeded();
    return s_station.offset_src;
}

// Once a second, push SLOT_STATE and
// active QUEUE_ENTRY rows so Operate stays current without a snapshot call.
void porta_p4_companion_status_tick(void) {
    ensure_seeded();

    static uint32_t s_last_ms = 0;
    static uint16_t s_last_active_ids[AUTOSEQ_MAX_QUEUE];
    static int s_last_active_count = 0;

    const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (now_ms - s_last_ms < 1000) {
        return;
    }
    s_last_ms = now_ms;

    // The armed TX's slot
    // parity and its resolved offset, 0 when nothing is armed. The app shows
    // that offset as "TX: … Hz" and places the passband cursor with it.
    int armed_offset_hz = 0;
    const bool armed = tx_scheduler_hud_snapshot(nullptr, &armed_offset_hz, nullptr);
    porta_emit_slot_state((uint8_t)(tx_scheduler_target_parity() & 1),
                          (uint16_t)(armed ? armed_offset_hz : 0),
                          tx_scheduler_armed_mode() == RxMode::FT4 ? PORTA_QUEUE_MODE_FT4 : PORTA_QUEUE_MODE_FT8);

    uint16_t current_ids[AUTOSEQ_MAX_QUEUE];
    const int n = autoseq_active_count();
    int filled = 0;
    for (int i = 0; i < n && filled < AUTOSEQ_MAX_QUEUE; ++i) {
        QsoContext ctx;
        if (!autoseq_get_active_context(i, &ctx)) {
            continue;
        }
        current_ids[filled++] = ctx.entry_id;
        const porta_queue_entry_event_t q = queue_entry_event(ctx);
        porta_emit_queue_entry(&q);
    }
    for (int i = 0; i < s_last_active_count; ++i) {
        bool still_here = false;
        for (int j = 0; j < filled; ++j) {
            if (current_ids[j] == s_last_active_ids[i]) {
                still_here = true;
                break;
            }
        }
        if (!still_here) {
            const porta_queue_entry_event_t q = queue_entry_gone_event(s_last_active_ids[i]);
            porta_emit_queue_entry(&q);
        }
    }
    memcpy(s_last_active_ids, current_ids, sizeof(uint16_t) * (size_t)filled);
    s_last_active_count = filled;
}

// Where the main board means the radio to be now: during a transmission that retuned it (radio.md, TX timing on a QMX), the
// dial it retuned to; otherwise the station's. The config poll's want_hz and every RADIO_STATE carry it.
static int want_dial_hz(void) {
    const int retuned = radio_control_tx_retuned_hz();
    return retuned ? retuned : station_freq_hz();
}

// The radio pushes its state when it changes (AI2;); send what it settled on as one RADIO_STATE
// event, so the page's chip follows a knob turn at once. Coalesced to at most one per 100 ms, and
// held back while a sync is setting the radio ourselves.
void porta_p4_radio_push_tick(void) {
    static uint32_t s_last_ms = 0;
    static uint32_t s_seen = 0;

    const uint32_t now_ms = uptime_ms();
    if (now_ms - s_last_ms < 100) {
        return;
    }
    s_last_ms = now_ms;
    // A transmission that retuned the radio (radio.md, TX timing on a QMX) is ours too: hold back while it lasts and for the quiet
    // window after, the radio's answer to the retune back included. Seen on this 100 ms tick, so the window
    // runs from within 100 ms of the retune's end.
    static uint32_t s_retuned_seen_ms = 0;
    static bool s_retune_seen = false;
    if (radio_control_tx_retuned_hz() != 0) {
        s_retuned_seen_ms = now_ms;
        s_retune_seen = true;
        return;
    }
    if (s_syncing.load() > 0 || amp_band_prime_busy() ||
        now_ms - s_sync_end_ms.load() < kRadioPushQuietMs ||
        now_ms - s_amp_prime_end_ms.load() < kRadioPushQuietMs ||
        (s_retune_seen && now_ms - s_retuned_seen_ms < kRadioPushQuietMs)) {
        return;
    }
    // Every transmission's end clears what the radio last said (qmx_end_tx()) and counts on its report of RX; to say it
    // again. That does not always come (bench, 2026-12-21: missing after 3 of 4 transmissions with no retune), and the
    // page then has no dial to show, so an unknown state is asked for, never under a carrier.
    static uint32_t s_asked_ms = 0;
    radio_state_t known;
    if (radio_control_ready() && !radio_control_get_state(&known) && !decode_tx_state_get_tx_active() && !s_tune &&
        !swr_sweep_busy() && now_ms - s_asked_ms >= kRadioStateAskMs) {
        s_asked_ms = now_ms;
        (void)radio_control_query_state();
        return;
    }
    const uint32_t changes = radio_control_state_changes();
    if (changes == s_seen) {
        return;
    }
    s_seen = changes;
    radio_state_t rs;
    if (!radio_control_get_state(&rs)) {
        return;  // a read of ours cleared it; its reply counts as a change and lands here again
    }
    // With the wanted dial of this same instant, never paired with an older one (webapp.md, The radio bar).
    porta_emit_radio_state((uint32_t)rs.freq_hz, rs.transmitting, (uint8_t)rs.mode, rs.split,
                           (uint32_t)want_dial_hz());
}

// Tune the P4 stopped on high SWR (swr_tune_over()): why, for the TX HUD, and until when it is shown.
static char s_tune_stop_reason[PORTA_TX_HUD_REASON_MAX + 1];
static uint32_t s_tune_stop_until_ms = 0;
static constexpr uint32_t kTuneStopShownMs = 5000;  // Tune has no slot to show it for the rest of, as a trip does

// Phone Operate panel TX HUD.
// B72: poll PC;/SW; so power/SWR are real (this board has no on-device
// banner, so the Port A tick owns the poll).
void porta_p4_tx_hud_tick(void) {
    static uint32_t s_last_ms = 0;
    static bool s_last_active = false;

    // A transmission the radio's SWR protection stopped stays on the banner for the rest of its slot.
    const char *abort_reason = tx_scheduler_hud_abort_reason();
    if (!abort_reason && !s_tune && s_tune_stop_reason[0] &&
        (int32_t)(s_tune_stop_until_ms - (uint32_t)(esp_timer_get_time() / 1000)) > 0) {
        abort_reason = s_tune_stop_reason;
    }
    const char *not_keyed = tx_scheduler_hud_not_keyed_reason();
    const bool active = tx_scheduler_hud_active() || s_tune || abort_reason || not_keyed;
    if (!active && !s_last_active) {
        return;
    }

    const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (active && (now_ms - s_last_ms < 500)) {
        return;
    }

    if (!active) {
        s_last_active = false;
        porta_emit_tx_hud(false, false, false, "", -1.f, -1.f, -1, 0, "", PORTA_QUEUE_MODE_FT8, 0);
        return;
    }

    s_last_ms = now_ms;
    s_last_active = true;

    // What is on the air and its channel, the transmission's or Tune's: every page names that channel, rather than
    // working it out from its queue (docs/architecture/webapp.md, The radio bar).
    const char *tx_text = "";
    int offset_hz = 0;
    RxChannel channel{};
    if (!tx_scheduler_hud_snapshot(&tx_text, &offset_hz, &channel) && s_tune) {
        tx_text = "TUNE";
        offset_hz = (s_station.offset_src == 1) ? s_station.offset_hz : 1500;
        channel = s_tune_channel;
    }
    const uint8_t mode = channel.mode == RxMode::FT4 ? PORTA_QUEUE_MODE_FT4 : PORTA_QUEUE_MODE_FT8;
    const uint32_t dial_hz = channel.dial_hz;

    if (not_keyed && !abort_reason && !tx_scheduler_hud_active() && !s_tune) {
        porta_emit_tx_not_keyed(tx_text, offset_hz, not_keyed, mode, dial_hz);
        return;
    }

    if (abort_reason && !tx_scheduler_hud_active() && !s_tune) {
        porta_emit_tx_hud(true, true, false, tx_text, -1.f, -1.f, -1, offset_hz, abort_reason, mode, dial_hz);
        return;
    }

    int64_t tune_since_ms = 0;
    if (!s_tune || (radio_control_keyed(&tune_since_ms) == RADIO_KEYED_TUNE &&
                    swr_tune_settled(esp_timer_get_time() / 1000 - tune_since_ms))) {
        radio_control_poll_tx_power_swr();
    }
    if (s_tune && tx_scheduler_swr_tripped()) {
        // The lock stays set: the next Tune press clears it (tx_scheduler_swr_operator_start()).
        s_tune = false;
        radio_control_set_tune(false, 0, 0, 0);
        tx_scheduler_swr_abort_note();
        ESP_LOGW(TAG, "tune: stopped by the radio's SWR protection");
        porta_emit_tx_hud(true, true, false, tx_text, -1.f, -1.f, -1, offset_hz,
                          tx_scheduler_hud_abort_reason(), mode, dial_hz);
        return;
    }
    float power_w = -1.f, swr = -1.f;
    (void)radio_control_get_tx_power_swr(&power_w, &swr);
    radio_tx_status_t status = {};
    if (s_tune && radio_control_tx_status(&status) && status.stopped) {
        // A radio that ends a carrier by itself (an HL2: its latches, a hot board, a lost stream; hl2.md, Safety).
        // A latch stays set: the next Tune press, CQ or reply clears it (tx_scheduler_swr_operator_start()).
        s_tune = false;
        radio_control_set_tune(false, 0, 0, 0);
        snprintf(s_tune_stop_reason, sizeof(s_tune_stop_reason), "%s", status.reason ? status.reason : "radio stopped TX");
        s_tune_stop_until_ms = now_ms + kTuneStopShownMs;
        ESP_LOGW(TAG, "tune: stopped by the radio (%s)", s_tune_stop_reason);
        debug_log_line(std::string("Tune stopped by the radio: ") + s_tune_stop_reason);
        porta_emit_tx_hud(true, true, false, tx_text, power_w, swr, -1, offset_hz, s_tune_stop_reason, mode,
                          dial_hz);
        return;
    }
    if (s_tune && swr_tune_over(swr)) {
        // The radio's protection did not stop Tune into a bad antenna (radio.md, SWR protection trips on a QMX).
        s_tune = false;
        radio_control_set_tune(false, 0, 0, 0);
        snprintf(s_tune_stop_reason, sizeof(s_tune_stop_reason), "Tune: SWR %.*f over %.1f", swr < 10.f ? 2 : 1,
                 (double)swr, (double)kSwrTuneLimit);
        s_tune_stop_until_ms = now_ms + kTuneStopShownMs;
        ESP_LOGW(TAG, "tune: stopped at SWR %.2f, over %.1f", (double)swr, (double)kSwrTuneLimit);
        debug_log_line(std::string("Tune stopped: ") + s_tune_stop_reason);
        porta_emit_tx_hud(true, true, false, tx_text, power_w, swr, -1, offset_hz, s_tune_stop_reason, mode,
                          dial_hz);
        return;
    }

    porta_emit_tx_hud(true, false, false, tx_text, power_w, swr, -1, offset_hz, "", mode, dial_hz);
}

// A backward step waiting for the next browser set to confirm it (clock_set_decide()); 0 for none.
static int64_t s_clock_held_step_ms = 0;

// A browser set is decided by clock_set_decide() (decode_sync.h; docs/architecture/time.md): it may have waited
// in a stalled sidekick and carry an old time. Every set it does not apply says so in the log.
const char *porta_host_set_clock(uint32_t epoch_secs, uint16_t millis) {
    if (epoch_secs < PORTA_CLOCK_FLOOR_SECS) {
        return "implausible time";
    }
    const int64_t now_ms = rtc_now_ms();
    const int64_t step_ms = (int64_t)epoch_secs * 1000 + millis - now_ms;
    int64_t apply_ms = 0;
    const bool phase_good = decode_pipeline_phase_good();
    char line[64];
    switch (clock_set_decide(rtc_is_set() ? 1 : 0, step_ms, phase_good ? 1 : 0, &s_clock_held_step_ms, &apply_ms)) {
        case CLOCK_SET_APPLY: {
            const int64_t new_ms = now_ms + apply_ms;
            rtc_seed_epoch((time_t)(new_ms / 1000), esp_timer_get_time() / 1000 - new_ms % 1000);
            rtc_sync_to_esp_rtc();
            ESP_LOGI(TAG, "clock set epoch=%lld (%+lld ms)", (long long)(new_ms / 1000), (long long)apply_ms);
            return nullptr;
        }
        case CLOCK_SET_IGNORE:
            return nullptr;
        case CLOCK_SET_DISREGARD:
            snprintf(line, sizeof(line), "CLOCK set %+lld ms disregarded: off the slots", (long long)step_ms);
            break;
        case CLOCK_SET_HOLD:
            snprintf(line, sizeof(line), "CLOCK set %+lld ms held for the next to confirm", (long long)step_ms);
            break;
        case CLOCK_SET_DROP:
            snprintf(line, sizeof(line), "CLOCK held step dropped: this set agrees with the clock");
            break;
    }
    ESP_LOGW(TAG, "%s", line);
    debug_log_line(line);
    return nullptr;
}

void porta_host_tx_cancel(void) {
    tx_scheduler_cancel();
    if (s_tune) {
        s_tune = false;
        (void)radio_control_set_tune(false, 0, 0, 0);
    }
    amp_band_prime_request_cancel();
    // A sweep is a transmission too: the one stop control ends it (docs/architecture/radio.md, The SWR sweep). The ticking
    // task does the de-key on its next tick, at most 10 ms away.
    swr_sweep_request_cancel();
}

// An update holds transmit off from the operator's tap to its end (docs/architecture/main_board.md, Firmware
// updates): the transmission on the air stops, the CQ and the queued QSOs end, as on a band change, and
// radio_control refuses to key until the hold is released. The hold first: a cancel alone holds transmission off
// only to the end of its slot. Released, the queue is ended again, so nothing autoseq took up meanwhile (a station
// calling us) keys by itself: the operator starts again.
const char *porta_host_listen(bool on, const porta_listen_t *want);  // below

void porta_host_update_hold(bool on) {
    if (on) {
        radio_control_hold_tx(true);
        porta_host_listen(false, nullptr);  // an update has Port A to itself
    }
    porta_host_tx_cancel();
    autoseq_clear();
    if (!on) {
        radio_control_hold_tx(false);
    }
}

// Before a restart the board starts itself (components/porta: into a new image, or back from one that never heard
// the sidekick), whatever was or was not held before: autoseq re-arms at once after a cancel, so a slot of ours
// starting before the restart keyed the radio and the board reset keyed (console log, 2026-11-11: "Fetch TX" and
// "TX ready" right after the cancel). Then the radio is switched off: a QMX left on through the restart may not
// enumerate again until it is switched off and on (main_board.md, Firmware updates), so the operator is asked only
// to switch it back on. A radio not connected, or one with no such command, is left as it is.
void porta_host_stop_for_restart(void) {
    radio_control_hold_tx(true);
    porta_host_tx_cancel();
    const esp_err_t off = radio_control_power_off();
    if (off == ESP_OK) {
        ESP_LOGW(TAG, "radio switched off for the restart (PS0;)");
    } else if (off != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "could not switch the radio off for the restart: %s", esp_err_to_name(off));
    }
}

// The partition table on flash waits for this image to be kept: the next start writes it
// (flash_table_update.cpp).
bool porta_host_restart_once_kept(void) { return flash_table_update_waiting(); }

// Sweep events go to the phone as they happen. Runs on the main loop's task (swr_sweep_tick).
static void sweep_event_to_porta(const swr_sweep_event_t *event, void * /*user*/) {
    uint8_t kind = PORTA_SWEEP_DONE;
    uint8_t reason = PORTA_SWEEP_REASON_CANCELLED;
    switch (event->kind) {
        case SWR_SWEEP_EVENT_POINT:
            kind = PORTA_SWEEP_POINT;
            break;
        case SWR_SWEEP_EVENT_BAND_SKIPPED:
            kind = PORTA_SWEEP_BAND_SKIPPED;
            break;
        case SWR_SWEEP_EVENT_DONE:
            kind = PORTA_SWEEP_DONE;
            break;
        case SWR_SWEEP_EVENT_ABORTED:
            kind = PORTA_SWEEP_ABORTED;
            break;
    }
    switch (event->abort_reason) {
        case SWR_SWEEP_ABORT_CANCELLED:
            reason = PORTA_SWEEP_REASON_CANCELLED;
            break;
        case SWR_SWEEP_ABORT_CAT_LOST:
            reason = PORTA_SWEEP_REASON_CAT_LOST;
            break;
        case SWR_SWEEP_ABORT_STALLED:
            reason = PORTA_SWEEP_REASON_STALLED;
            break;
    }
    porta_emit_sweep(kind, event->range_index, event->freq_hz, event->swr_hundredths, reason);
}

// ---- Listen (docs/architecture/listen.md) ------------------------------------------------------------------------
//
// Listen takes the radio from FT8: its receiver goes where the page asks and nothing is decoded or sent until it
// is given back. So it starts only with nothing to send, and it is given back when the page says so or has said
// nothing for PORTA_LISTEN_HOLD_MS (porta_p4_listen_tick()): a page that went away cannot keep the station off
// FT8. An HL2's receiver is placed by its own stream; a QMX's is its dial, set here by CAT, with the stream's
// centre the radio's LO, kQmxIqLoBelowDialHz below it, and put back on the station's dial when Listen ends.
static bool s_listen_held = false;            // Listen was started and not yet given back; main loop only
static uint32_t s_listen_heard_ms = 0;        // when the page last asked
static uint32_t s_listen_qmx_center_hz = 0;   // where Listen last put a QMX's LO; 0 when it has not
// A QMX told to tune somewhere it will not go answers nothing and stays where it was, or goes to another band
// (docs/architecture/radio.md, What a QMX tunes to). So what it is asked is checked against what its menus say
// it hears, and what it then says of its own dial against what it was asked: a waterfall is never labelled with
// a frequency the radio is not on.
static const uint32_t kListenDialCheckMs = 1500;  // a reply to IF; takes tens of milliseconds
static uint32_t s_listen_qmx_asked_ms = 0;        // when the dial was last asked for; 0: nothing to check
static uint32_t s_listen_qmx_refused_hz = 0;      // a centre the radio was asked for and did not take

bool porta_host_listen_active(void) {
    return hl2_transport_listen_on() || qmx_transport_listen_on();
}

static void listen_stop(void) {
    if (hl2_transport_listen_on()) {
        hl2_transport_listen(nullptr);
    }
    if (qmx_transport_listen_on()) {
        qmx_transport_listen(nullptr);
        s_listen_qmx_center_hz = 0;
        s_listen_qmx_asked_ms = 0;
        (void)sync_vfo("Listen off");  // the dial back where the station's channels are
    }
}

const char *porta_host_listen(bool on, const porta_listen_t *want) {
    ensure_seeded();
    if (!on) {
        if (porta_host_listen_active()) {
            listen_stop();
            debug_log_line("Listen off: back to the station's channels");
        }
        s_listen_qmx_refused_hz = 0;
        return nullptr;
    }
    const bool hl2 = s_station.radio == kStationRadioHl2;
    if (!hl2 && s_station.radio != kStationRadioQmx) {
        return "Listen needs a Hermes-Lite 2 or a QMX";
    }
    if (!porta_host_listen_active()) {
        // Starting: only from a station with nothing to send. Once on, nothing can be queued (components/porta).
        if (hl2 ? strcmp(hl2_transport_state_name(), "streaming") != 0 : !(qmx_audio_ready() && radio_control_ready())) {
            return "the radio is not streaming";
        }
        if (decode_tx_state_get_tx_active()) {
            return "transmitting";
        }
        if (s_tune) {
            return "Tune is on";
        }
        if (swr_sweep_busy() || amp_band_prime_busy()) {
            return "the radio is busy: sweeping or priming";
        }
        if (autoseq_cq_entry_id() != 0) {
            return "a CQ is queued";
        }
        if (autoseq_queue_size() > 0 || autoseq_has_active_qso()) {
            return "a QSO is queued";
        }
    }
    const uint32_t rate_hz = porta_listen_rate_hz(want->rate);
    if (hl2) {
        Hl2Register nco{};
        if (rate_hz == 0 || want->center_hz < rate_hz / 2 || !hl2_nco_register(0, want->center_hz, &nco)) {
            return "not a frequency this radio hears";
        }
        if (!hl2_transport_listen(want)) {
            return "Listen could not start";
        }
    } else {
        // The QMX's audio is 48 kHz and nothing else, and its dial is in hertz from 0 up.
        if (want->rate != PORTA_LISTEN_RATE_48K || want->center_hz < rate_hz / 2 || want->center_hz > 60000000u) {
            return "not a frequency this radio hears";
        }
        const uint32_t ask_hz = want->center_hz + (uint32_t)kQmxIqLoBelowDialHz;
        radio_config_t radio{};
        if (radio_control_get_config(&radio) &&
            !radio_config_hears(&radio, ask_hz, station_band_of_khz(ask_hz / 1000.0) >= 0)) {
            return "not a frequency this radio hears";
        }
        if (want->center_hz == s_listen_qmx_refused_hz) {
            return "the radio did not tune";  // asked once already; a page that keeps asking is not a reason to again
        }
        s_listen_qmx_refused_hz = 0;
        // The audio first: FT8's ingest must not decode a band the dial has left.
        if (!qmx_transport_listen(want)) {
            return "Listen could not start";
        }
        if (want->center_hz != s_listen_qmx_center_hz) {
            const int dial_hz = (int)want->center_hz + kQmxIqLoBelowDialHz;
            const esp_err_t err = radio_control_sync_frequency_mode(dial_hz);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Listen: dial %d Hz refused: %s", dial_hz, esp_err_to_name(err));
                if (s_listen_qmx_center_hz == 0) {
                    listen_stop();  // never placed: nothing to hear
                }
                return "the radio did not tune";
            }
            ESP_LOGI(TAG, "Listen: QMX dial %d Hz, its LO at %lu Hz", dial_hz, (unsigned long)want->center_hz);
            s_listen_qmx_center_hz = want->center_hz;
            (void)radio_control_query_state();  // forgets what the radio last said; its answer is read in the tick
            s_listen_qmx_asked_ms = (uint32_t)(esp_timer_get_time() / 1000) | 1u;
        }
    }
    if (!s_listen_held) {
        debug_log_line("Listen on: the station's channels are not heard meanwhile");
    }
    s_listen_held = true;
    s_listen_heard_ms = (uint32_t)(esp_timer_get_time() / 1000);
    return nullptr;
}

void porta_p4_listen_tick(void) {
    if (!s_listen_held) {
        return;
    }
    const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    const bool wrong_radio = (hl2_transport_listen_on() && s_station.radio != kStationRadioHl2) ||
                             (qmx_transport_listen_on() && (s_station.radio != kStationRadioQmx || !qmx_audio_ready()));
    if (!porta_host_listen_active()) {
        s_listen_held = false;  // stopped by the page, or by the transport itself
    } else if (now_ms - s_listen_heard_ms > PORTA_LISTEN_HOLD_MS || wrong_radio) {
        listen_stop();
        s_listen_held = false;
        debug_log_line(wrong_radio ? "Listen off: its radio is gone; back to the station's channels"
                                   : "Listen off: the page stopped asking; back to the station's channels");
    } else if (s_listen_qmx_asked_ms != 0 && now_ms - s_listen_qmx_asked_ms > kListenDialCheckMs) {
        s_listen_qmx_asked_ms = 0;
        const uint32_t asked_hz = s_listen_qmx_center_hz + (uint32_t)kQmxIqLoBelowDialHz;
        radio_state_t rs{};
        // A radio that has not answered is not judged: only one that says it is somewhere else.
        if (radio_control_get_state(&rs) && rs.freq_hz > 0 && (uint32_t)rs.freq_hz != asked_hz) {
            ESP_LOGW(TAG, "Listen: asked for a dial of %lu Hz, the radio is on %d Hz", (unsigned long)asked_hz, rs.freq_hz);
            s_listen_qmx_refused_hz = s_listen_qmx_center_hz;
            radio_control_reread_config();  // what was read of where it tunes no longer holds
            listen_stop();
            s_listen_held = false;
            debug_log_line("Listen off: the radio did not tune; back to the station's channels");
        }
    }
}

const char *porta_host_sweep_start(const porta_sweep_range_t *ranges, size_t count) {
    ensure_seeded();
    const radio_swr_io_t *io = radio_control_swr_io();
    if (!io) {
        return "this radio cannot sweep";
    }
    if (!porta_p4_station_call_ok()) {
        return "No callsign set";
    }
    if (!radio_control_ready()) {
        return "CAT not ready";
    }
    if (decode_tx_state_get_tx_active()) {
        return "transmitting";
    }
    if (autoseq_cq_entry_id() != 0) {
        return "a CQ is queued";
    }
    if (autoseq_queue_size() > 0 || autoseq_has_active_qso()) {
        return "a QSO is queued";
    }
    if (s_tune) {
        return "tune is on";
    }
    if (amp_band_prime_busy()) {
        return "amp band prime is running";
    }
    if (io->refusal) {
        if (const char *why = io->refusal()) {
            return why;
        }
    }
    const int restore_hz = station_freq_hz();
    if (restore_hz <= 0) {
        return "no band frequency";
    }
    swr_sweep_range_t plan[SWR_SWEEP_MAX_RANGES];
    if (count > SWR_SWEEP_MAX_RANGES) {
        return "too many ranges";
    }
    for (size_t i = 0; i < count; ++i) {
        // A sweep keys the radio at each point, so a range reaching into a receive-only band is refused whole.
        const uint32_t step_khz = ranges[i].step_khz ? ranges[i].step_khz : 1;
        for (uint32_t khz = ranges[i].lo_khz; khz <= ranges[i].hi_khz; khz += step_khz) {
            if (const char *why = porta_p4_station_rx_only_refusal(khz * 1000u)) {
                return why;
            }
        }
        plan[i].lo_khz = ranges[i].lo_khz;
        plan[i].hi_khz = ranges[i].hi_khz;
        plan[i].step_khz = ranges[i].step_khz;
    }
    switch (swr_sweep_request_start(plan, count, (uint32_t)restore_hz, io, sweep_event_to_porta, nullptr)) {
        case SWR_SWEEP_START_OK:
            s_primed_band.store(AMP_BAND_PRIME_NONE);  // the amplifier is on whichever band the last point sensed
            return nullptr;
        case SWR_SWEEP_START_BAD_RANGE:
            return "bad range";
        case SWR_SWEEP_START_TOO_MANY:
            return "too many points";
        case SWR_SWEEP_START_BUSY:
            return "a sweep is already running";
        case SWR_SWEEP_START_UNSUPPORTED:
            return "this radio cannot sweep";
    }
    return "sweep refused";
}

// The bands an HL2 transmits on: those the N2ADR board has a low-pass for (hl2_n2adr_transmit_filter(); hl2.md,
// Safety), 160 m to 10 m. A bit per band index.
static uint16_t hl2_band_mask(void) {
    uint16_t mask = 0;
    for (int band = 0; band < kStationBandCount; ++band) {
        const uint32_t hz = station_dial_hz(kStationFt8DefaultKhz[band]);
        if (hl2_n2adr_transmit_filter(hz, hz) != 0) {
            mask |= (uint16_t)(1u << band);
        }
    }
    return mask;
}

// The bands `radio` has, a bit per band index: an HL2's (hl2_band_mask()), a QMX's as it reported them at link-up
// (radio_bands); every band while neither is known.
static uint16_t radio_band_mask(int radio) {
    if (radio == kStationRadioHl2) {
        return hl2_band_mask();
    }
    radio_config_t cfg;
    uint16_t mask = 0;
    if (radio_control_get_config(&cfg)) {
        for (int i = 0; i < cfg.band_count && i < RADIO_CONFIG_BANDS_MAX; ++i) {
            char name[8];
            snprintf(name, sizeof name, "%dm", cfg.bands[i].band_m);
            for (int band = 0; band < kStationBandCount; ++band) {
                if (strcmp(name, kStationBandNames[band]) == 0) {
                    mask |= (uint16_t)(1u << band);
                }
            }
        }
    }
    return mask ? mask : (uint16_t)((1u << kStationBandCount) - 1);
}

// Why the station would not take `after`'s channels, beyond their shape (station_channels_refusal()): a band the radio
// does not have (station_radio_bands_refusal(), the one rule for every radio), more than it
// decodes at once, or a channel the source cannot place beside those before it: outside a QMX's window, or an HL2's
// receivers run out. Written into `buf`, or a constant; nullptr when it would.
static const char *channels_refusal(const StationSettings &after, char *buf, size_t cap) {
    if (const char *why = station_radio_bands_refusal(after, radio_band_mask(after.radio), buf, cap)) {
        return why;
    }
    const int n = (int)after.channels.size();
    if (n > RX_MAX_CHANNELS) {
        snprintf(buf, cap, "that is %d channels, and the station decodes %d at once", n, RX_MAX_CHANNELS);
        return buf;
    }
    const rx_source_ops_t *source = rx_source_for_radio(after.radio);
    RxChannel wanted[RX_MAX_CHANNELS];
    // The list itself, not its plan: a plan leaves out what the source cannot place (station_plan()).
    listed_channels(after, wanted, RX_MAX_CHANNELS);
    RxPlacement placement;
    if (source && n > 0) {
        source->place(wanted, n, &placement);
        if (placement.refusal) {
            const int at = placement.refused >= 0 && placement.refused < n ? placement.refused : 0;
            snprintf(buf, cap, "%.3f MHz: %s", wanted[at].dial_hz / 1e6, placement.refusal);
            return buf;
        }
    }
    return nullptr;
}

static bool channels_accepted(const StationSettings &after, void * /*ctx*/) {
    char buf[112];
    return channels_refusal(after, buf, sizeof buf) == nullptr;
}

size_t porta_host_config_snapshot(char *out, size_t out_cap, bool mask_secrets) {
    ensure_seeded();
    if (!out || out_cap < 2) {
        return 0;
    }

    std::string text = station_serialize(mask_secrets ? station_masked(s_station) : s_station);
    // What each band the radio has could take now of its standard channels beside the list in force, by the checks a
    // channels write runs (porta_host_config_set()): the page works none of it out itself.
    const uint16_t bands = radio_band_mask(s_station.radio);
    text += "band_room=" + station_band_room_text(s_station, bands, channels_accepted, nullptr) + "\n";
    // And what each could take as the only band listened to, by the same checks: what a band change carries across.
    text += "band_alone=" + station_band_alone_text(s_station, bands, channels_accepted, nullptr) + "\n";
    // The channel Tune is on, as `channels` writes it; empty while Tune is off. Every page marks that channel.
    text += "tune_channel=" +
            (s_tune ? station_channel_token(s_tune_channel.mode == RxMode::FT4, s_tune_channel.dial_hz / 1000.0)
                    : std::string()) +
            "\n";

    const int idx = station_radio_band(s_station);
    const char *band_name =
        (idx >= 0 && idx < kStationBandCount) ? kStationBandNames[idx] : "?";
    // Where the station puts the radio's dial, which may be no channel's.
    const int freq_khz = (station_freq_hz() + 500) / 1000;

    char live[320];
    snprintf(live, sizeof(live),
             "streaming=%d\ncat_ready=%d\ntune=%d\nswr_sweep=%d\nband_name=%s\nfreq_khz=%d\n"
             "audio_rx=%d\nclock_set=%d\ndecode_failed=%d\nhl2=%s\nhl2_overload=%d\nlisten=%d\n",
             radio_select_audio_ready() ? 1 : 0, radio_control_ready() ? 1 : 0, s_tune ? 1 : 0,
             swr_sweep_busy() ? 1 : 0,  // a sweep keys the radio: the radio bar shows it on every tab
             band_name,
             freq_khz, radio_select_audio_ready() ? 1 : 0, rtc_is_set() ? 1 : 0, s_decode_failed ? 1 : 0,
             hl2_transport_state_name(), hl2_transport_overloaded() ? 1 : 0,
             porta_host_listen_active() ? 1 : 0);  // Listen has the radio: every page can say why nothing decodes
    text += live;

    // The most this build asks an HL2 for, in a build that transmits on one: Settings offers the power levels up
    // to it, and none without it (docs/architecture/hl2.md, Transmit).
    if (kHl2TransmitBuilt) {
        // And what the last transmission read when it read low, for the radio bar; 0 when it did not.
        char cap[64];
        snprintf(cap, sizeof(cap), "hl2_tx_max_mw=%d\nhl2_tx_low_mw=%d\n", kHl2TxMaxMilliwatts, hl2_radio_tx_low_mw());
        text += cap;
    }
    // How warm the HL2 is, for the radio bar, while its stream reports it, and in a build that transmits the
    // temperature over which it will not (hl2_tx.h): whole degrees, the reading rounded.
    if (const float temp_c = hl2_transport_temperature_c(); temp_c > 0.0f) {
        char temp[48];
        int n = snprintf(temp, sizeof(temp), "hl2_temp_c=%d\n", (int)lroundf(temp_c));
        if (kHl2TransmitBuilt) {
            snprintf(temp + n, sizeof(temp) - n, "hl2_temp_max_c=%d\n", (int)kHl2TxMaxTemperatureC);
        }
        text += temp;
    }

    // The HL2's gateware, as its discovery reply gave it, while it is the radio (docs/architecture/hl2.md, Gateware).
    unsigned gw_major = 0, gw_minor = 0;
    if (strcmp(hl2_transport_state_name(), "off") != 0 && hl2_transport_gateware(&gw_major, &gw_minor)) {
        char gw[24];
        snprintf(gw, sizeof(gw), "hl2_gw=%u.%u\n", gw_major, gw_minor);
        text += gw;
    }

    // What the radio last said of itself (IF;), against what micro-FT8 means it to be: both in
    // Hz, so the page can tell a knob turned from a band changed. Absent until a reply arrives.
    text += std::string("radio_id=") + station_storage_section(s_station) + "\n";
    char fw[16];
    if (radio_control_get_version(fw, sizeof(fw))) {
        text += std::string("radio_fw=") + fw + "\n";
        static char s_logged_fw[16] = "";
        if (strcmp(s_logged_fw, fw) != 0) {
            snprintf(s_logged_fw, sizeof(s_logged_fw), "%s", fw);
            ESP_LOGI(TAG, "radio firmware %s", fw);
        }
    }
    // The radio's own band and PTT settings, read at link-up, for Settings > Amplifier's check, and
    // the settings Radio & bands shows. Absent until the read has finished on this radio.
    radio_config_t radio_cfg;
    if (radio_control_get_config(&radio_cfg)) {
        char cbuf[640];
        radio_config_format(&radio_cfg, cbuf, sizeof(cbuf));
        text += cbuf;
    } else if (s_station.radio == kStationRadioHl2) {
        // An HL2 reports nothing of itself: its bands are those it has a low-pass for, so 6 m and 2 m are not offered.
        std::string bands;
        const uint16_t mask = hl2_band_mask();
        for (int band = 0; band < kStationBandCount; ++band) {
            if (mask >> band & 1u) {
                const std::string name = kStationBandNames[band];
                bands += (bands.empty() ? "" : " ") + name.substr(0, name.size() - 1);
            }
        }
        text += "radio_bands=" + bands + "\n";
    }
    char write_status[96];
    if (radio_control_config_write_status(RADIO_WRITE_PTT, write_status, sizeof(write_status))) {
        text += std::string("radio_ptt_write=") + write_status + "\n";
    }
    if (radio_control_config_write_status(RADIO_WRITE_SETTING, write_status, sizeof(write_status))) {
        text += std::string("radio_setting_write=") + write_status + "\n";
    }
    radio_state_t rs;
    if (radio_control_get_state(&rs)) {
        char rbuf[96];
        snprintf(rbuf, sizeof(rbuf), "radio_hz=%d\nradio_tx=%d\nradio_mode=%d\nradio_split=%d\nwant_hz=%d\n",
                 rs.freq_hz, rs.transmitting ? 1 : 0, rs.mode, rs.split ? 1 : 0,
                 want_dial_hz());
        text += rbuf;
    }

    // GET-only like the other live lines. Absent while firmware does not own storage, which the
    // app shows as unknown rather than as zero.
    size_t st_total = 0, st_used = 0;
    if (storage_service_info(&st_total, &st_used)) {
        char sbuf[64];
        snprintf(sbuf, sizeof(sbuf), "storage_total_kb=%u\nstorage_used_kb=%u\n",
                 (unsigned)(st_total / 1024), (unsigned)((st_used + 1023) / 1024));
        text += sbuf;
    }

    if (text.size() + 1 > out_cap) {
        return 0;
    }
    memcpy(out, text.c_str(), text.size() + 1);
    return text.size();
}

// `after` moves the radio's own dial: another band, or another dial or set of modes on its band.
static bool radio_plan_moves(const StationSettings &after) {
    const StationPlan now = station_current_plan();
    const StationPlan then = band_plan(after, station_radio_band(after));
    return !(then == now);
}

// `st` keeps `channel`: one it listens to, on a band that is not receive only.
static bool station_keeps(const StationSettings &st, RxChannel channel) {
    RxChannel wanted[RX_MAX_CHANNELS];
    const int n = std::min(rx_plan_wanted(st, band_plan(st, station_radio_band(st)), wanted, RX_MAX_CHANNELS), RX_MAX_CHANNELS);
    if (station_rx_only_refusal(st, adif_band_for_hz(channel.dial_hz))) {
        return false;
    }
    for (int i = 0; i < n; ++i) {
        if (wanted[i] == channel) {
            return true;
        }
    }
    return false;
}

// After a channels or rx_only_bands write: a transmission on a channel no longer listened to, or on a band made
// receive only, stops as a queue cancel of the entry on the air stops it (porta_host_queue_cancel()): the entry
// ends and the radio is unkeyed now (docs/architecture/autoseq.md, The slot cycle). Tune on such a channel goes
// off, and an amplifier prime on a band made receive only is cancelled. The entries queued there and not on the
// air end at channel_gone_tick() (tx_scheduler.cpp); entries on channels that stay are not touched. An amplifier
// prime in flight on a band the station no longer transmits on (made receive only, or no longer listened to) is
// cancelled.
static void cut_what_is_ended(void) {
    RxChannel on_air;
    if (tx_scheduler_on_air_channel(&on_air) && !station_keeps(s_station, on_air)) {
        const uint16_t entry_id = autoseq_transmitting_entry_id();
        if (entry_id != 0) {
            autoseq_drop_by_entry_id(entry_id);
        }
        tx_scheduler_cancel();
        char line[96];
        snprintf(line, sizeof line, "TX on %.3f MHz stopped: the channel is no longer transmitted on",
                 on_air.dial_hz / 1e6);
        ESP_LOGW(TAG, "%s", line);
        debug_log_line(line);
    }
    if (s_tune && !station_keeps(s_station, s_tune_channel)) {
        s_tune = false;
        (void)tune_carrier_off();
        ESP_LOGW(TAG, "tune: stopped, its channel is no longer transmitted on");
        debug_log_line("Tune stopped: its channel is no longer transmitted on");
    }
    const int primed = s_primed_band.load();
    if (amp_band_prime_busy() && primed >= 0 && primed < kStationBandCount &&
        (station_rx_only_band(s_station, primed) || !station_band_listened(s_station, primed))) {
        amp_band_prime_request_cancel();
    }
}

const char *porta_host_config_set(const char *key, const char *value) {
    ensure_seeded();
    if (!key || !value) {
        return "malformed";
    }
    if (!station_key_known(key)) {
        return "unknown key";
    }
    if (strlen(key) > 32 || strlen(value) > 200) {
        return "too long";
    }
    if (strcmp(key, "tries") == 0) {
        // Refused here rather than clamped by autoseq, so Settings > Station never
        // shows a count the engine is not using (docs/architecture/autoseq.md, Tries).
        const int tries = atoi(value);
        if (tries < 1 || tries > AUTOSEQ_TRIES_MAX_QSO) {
            return "tries is 1 to 20";
        }
    }
    if (strcmp(key, "cq_tries") == 0) {
        const int tries = atoi(value);
        if (tries < 1 || tries > AUTOSEQ_TRIES_MAX_CQ) {
            return "cq_tries is 1 to 99";
        }
    }

    if (strcmp(key, "cq_mod") == 0) {
        // Refused, not dropped as station_parse() would: anything else is not a
        // standard message, and Settings > Station must not show a modifier the
        // CQ is not sending (docs/architecture/autoseq.md, The CQ's modifier).
        std::string mod = value;
        const size_t a = mod.find_first_not_of(" \t");
        const size_t b = mod.find_last_not_of(" \t");
        mod = a == std::string::npos ? "" : mod.substr(a, b - a + 1);
        for (auto &c : mod) c = (char)toupper((unsigned char)c);
        if (!station_cq_mod_ok(mod)) {
            return "CQ modifier is 1 to 4 letters, or 3 digits";
        }
    }

    // The web app's own settings: refused, not dropped as station_parse() would, so Settings never
    // shows a value the station did not keep.
    if (const char *why = station_pref_refusal(key, value)) {
        return why;
    }

    if (strcmp(key, "tx_min_delay_ms") == 0) {
        // Refused, not clamped, like tries: the field must not show a delay the
        // scheduler is not using.
        char *end = nullptr;
        const long ms = strtol(value, &end, 10);
        if (end == value || *end != '\0' || ms < 0 || ms > kStationTxMinDelayMaxMs) {
            return "min TX delay is 0 to 500 ms";
        }
    }

    if (strcmp(key, "hl2_power_mw") == 0) {
        // Refused, not dropped or brought down: Settings must not show a power the HL2 is not asked for.
        if (const char *why = station_hl2_power_refusal(value, s_station.radio, kHl2TxMaxMilliwatts)) {
            return why;
        }
    }

    // The channels listened to (station.h, station_channels_text()): a list accepted whole or refused whole, and on a
    // refusal nothing is changed.
    static char s_why[112];
    const bool channels_key = strcmp(key, "channels") == 0;
    const bool rx_only_key = strcmp(key, "rx_only_bands") == 0;
    const std::string line = std::string(key) + "=" + value + "\n";
    bool moves_radio = false;
    StationSettings after_channels = s_station;
    if (channels_key) {
        if (const char *why = station_channels_refusal(value, s_why, sizeof s_why)) {
            return why;
        }
        StationSettings after = s_station;
        station_parse(line, &after);
        if (const char *why = channels_refusal(after, s_why, sizeof s_why)) {
            return why;
        }
        moves_radio = radio_plan_moves(after);
        after_channels = after;
    }

    if (moves_radio) {
        // Tune on a channel the write ends stops with it (cut_what_is_ended()), as the page's confirm says; Tune on
        // a channel the write keeps would be moved under the operator, so that is refused.
        if (s_tune && station_keeps(after_channels, s_tune_channel)) {
            return "Tune is on";
        }
        if (swr_sweep_busy()) {
            return "SWR sweep is running";
        }
        if (porta_host_listen_active()) {
            return "Listen is on";
        }
        if (amp_band_prime_busy()) {
            return "amp band prime is running";
        }
    }

    if (strcmp(key, "radio") == 0) {
        // The radio that is keyed must be the one that un-keys (radio_select.h).
        if (s_tune) {
            return "Tune is on";
        }
        if (swr_sweep_busy()) {
            return "SWR sweep is running";
        }
        if (porta_host_listen_active()) {
            return "Listen is on";
        }
        if (amp_band_prime_busy()) {
            return "amp band prime is running";
        }
        if (decode_tx_state_get_tx_active()) {
            return "a transmission is on";
        }
    }

    const int tx_band_was = station_tx_band(s_station);
    const int radio_was = s_station.radio;
    const bool act_refs_was_empty = s_station.act_refs.empty();
    station_parse(line, &s_station);
    set_station_call();

    // Activation start (act_refs empty -> non-empty) picks the CQ's modifier
    // for the operator -- SOTA if any SOTA reference is present (a mixed
    // activation defaults to SOTA), else POTA (architecture/logging.md, "The
    // CQ's modifier follows the activation"). Only this one transition derives it: a
    // later add/remove must never clobber a manual switch made through the
    // Settings > Station's own Type control.
    if (strcmp(key, "act_refs") == 0 && act_refs_was_empty && !s_station.act_refs.empty()) {
        s_station.cq_mod = act_refs_prefer_sota(s_station.act_refs) ? "SOTA" : "POTA";
    }

    if (strcmp(key, "call") == 0 || strcmp(key, "grid") == 0 || strcmp(key, "skiptx1") == 0 ||
        strcmp(key, "tries") == 0 || strcmp(key, "cq_tries") == 0 || strcmp(key, "cq_mod") == 0 ||
        strcmp(key, "act_refs") == 0) {
        sync_autoseq_station();
    }

    if (s_station.radio != radio_was) {
        // Each radio has its own bands and amplifier settings (main_board.md, The settings file).
        station_storage_switch_radio(radio_was, &s_station, station_defaults());
        keep_radio_bands("radio changed");
    }

    persist_station();

    if (s_station.radio != radio_was) {
        radio_select_apply(s_station.radio);
    }

    // What is on the air on a channel this write ended, or on a band it made receive only, stops now, whatever the
    // page did first.
    if (channels_key || rx_only_key) {
        cut_what_is_ended();
    }

    if (channels_key || strcmp(key, "active_bands") == 0) {
        const char *why = sync_vfo("porta config");
        // A write that moved the radio's own dial needs the VFO to have moved to mean what it says. Another band's
        // channels stay silent on a sync miss.
        if (why && moves_radio) {
            ESP_LOGI(TAG, "config %s=%s (saved, VFO not moved: %s)", key, value, why);
            const bool tx_active = strcmp(why, "TX active") == 0;
            if (tx_active) {
                // Set once the transmission is over (main.cpp's VFO sync, as at a radio's connect), so the radio is
                // not left off the station's dial for want of a second write.
                decode_tx_state_set_cdc_initial_sync_pending(true);
            }
            if (tx_active || strcmp(why, "CAT not ready") == 0) {
                return station_vfo_refusal(tx_active);
            }
            return why;
        }
    }

    // With one band to transmit on, the amplifier is primed on it as soon as it changes, not at its first
    // transmission. With more, each transmission's own band is primed ahead of it (porta_p4_amp_prime_ahead()).
    const int tx_band = station_tx_band(s_station);
    if ((channels_key || rx_only_key) && station_tx_band_count(s_station) == 1 && tx_band != tx_band_was &&
        amp_prime_wanted(tx_band)) {
        request_amp_band_prime(band_channel_hz(tx_band));
    }

    // The console is not the place for the QRZ key either (station_key_secret()).
    ESP_LOGI(TAG, "config %s=%s", key,
             station_key_secret(key) ? station_mask_secret(value).c_str() : value);
    return nullptr;
}

const char *porta_host_connect(void) {
    // P4 brings USB host up at boot (qmx_transport_start); Connect is "push
    // the current station band to the QMX VFO", not "start the host stack".
    const char *why = sync_vfo("connect");
    if (why) {
        return why;
    }
    return nullptr;
}

// The channel Tune on `dial_hz` is for, or why there is none: one the station listens to at that dial; for 0, the first
// channel of the list on a band that may key, else the list's first, which is then refused with its band's reason.
static const char *tune_channel_for(uint32_t dial_hz, RxChannel *out) {
    RxChannel wanted[RX_MAX_CHANNELS];
    const int n = std::min(rx_plan_wanted(s_station, station_current_plan(), wanted, RX_MAX_CHANNELS), RX_MAX_CHANNELS);
    int found = -1;
    for (int i = 0; i < n && found < 0; ++i) {
        const bool keys = porta_p4_station_rx_only_refusal(wanted[i].dial_hz) == nullptr;
        if (dial_hz == 0 ? keys : wanted[i].dial_hz == dial_hz) {
            found = i;
        }
    }
    if (found < 0 && dial_hz == 0 && n > 0) {
        found = 0;
    }
    if (found < 0) {
        return "not a channel the station listens to";
    }
    if (const char *why = porta_p4_station_rx_only_refusal(wanted[found].dial_hz)) {
        return why;
    }
    *out = wanted[found];
    return nullptr;
}

// Tune on a channel the station listens to (`dial_hz` its dial; 0 the first that may key, tune_channel_for()): the
// carrier goes out on that channel's dial, whichever radio, and the radio is back on its own after. Refused before
// anything is touched while Tune is on another channel (the operator stops it first; on its own channel it answers ok
// and does nothing) and while a transmission is on the air or handed to the radio to key: on an HL2 taking Tune's
// dial would move the transmit NCO under it (take_tx_dial(), hl2_radio.cpp).
const char *porta_host_tune(bool on, uint32_t dial_hz) {
    if (porta_link_test_active()) {
        return "link test";
    }
    ensure_seeded();
    RxChannel channel{};
    const char *no_channel = on ? tune_channel_for(dial_hz, &channel) : nullptr;
    if (on && s_tune) {
        return !no_channel && channel == s_tune_channel ? nullptr : "Tune is on: stop it first";
    }
    if (on && decode_tx_state_get_tx_active()) {
        return "a transmission is on";
    }
    if (on && swr_sweep_busy()) {
        return "a sweep is running";
    }
    if (on && amp_band_prime_busy()) {
        return "amp band prime is running";
    }
    if (on && !porta_p4_station_call_ok()) {
        return "No callsign set";
    }
    if (on && !radio_control_ready()) {
        return "CAT not ready";
    }
    if (on && !radio_control_has_tune()) {
        return "This radio has no Tune";  // an HL2 on firmware that does not transmit: never set for no carrier
    }
    if (no_channel) {
        return no_channel;
    }
    if (on) {
        s_tune_channel = channel;
    }
    if (on) {
        tx_scheduler_swr_operator_start(true);
        s_tune_stop_reason[0] = '\0';  // a new Tune is not the one stopped
    }
    s_tune = on;
    if (radio_control_ready()) {
        if (on) {
            radio_control_reset_tx_power_swr();
        }
        if ((on ? tune_carrier_on() : tune_carrier_off()) != ESP_OK) {
            // A carrier that did not start is not left showing as on: taken off again, whatever state the
            // radio was left in, and the radio's own reason given when it has one.
            const char *why = on ? tune_refusal("CAT tune failed") : "CAT tune failed";
            if (on) {
                s_tune = false;
                (void)tune_carrier_off();
            }
            return why;
        }
        if (on) {
            porta_p4_amp_rf_on(s_tune_channel.dial_hz);  // the amplifier senses Tune's band
        }
        ESP_LOGI(TAG, "tune: %s", s_tune ? "TX" : "RX");
    } else {
        ESP_LOGI(TAG, "tune: off (no radio)");
    }
    return nullptr;
}

// Settings > Amplifier's Set it (architecture/radio.md, Setting the PTT outputs). The write lands in
// the radio's EEPROM, so only when nothing keys the radio; its progress is radio_ptt_write.
const char *porta_host_radio_set_ptt(uint8_t keying) {
    if (porta_link_test_active()) {
        return "link test";
    }
    if (!radio_control_ready()) {
        return "CAT not ready";
    }
    if (decode_tx_state_get_tx_active() || s_tune || swr_sweep_busy() || amp_band_prime_busy()) {
        return "the radio is busy: transmitting, tuning or sweeping";
    }
    return radio_control_set_ptt_outputs(static_cast<radio_ptt_keying_t>(keying));
}

// Settings > Radio & bands' radio settings (architecture/radio.md, The radio's settings in Radio &
// bands): written to the radio, never stored here, so only when nothing keys the radio; its progress
// is radio_setting_write.
const char *porta_host_radio_set_setting(const char *key, const char *value) {
    const radio_setting_t setting = radio_setting_from_key(key);
    if (setting == RADIO_SETTING_COUNT) {
        return "unknown setting";
    }
    if (porta_link_test_active()) {
        return "link test";
    }
    if (!radio_control_ready()) {
        return "CAT not ready";
    }
    if (decode_tx_state_get_tx_active() || s_tune || swr_sweep_busy() || amp_band_prime_busy()) {
        return "the radio is busy: transmitting, tuning or sweeping";
    }
    return radio_control_set_setting(setting, value);
}

const char *porta_host_radio_read(void) {
    if (porta_link_test_active()) {
        return "link test";
    }
    if (!radio_control_ready()) {
        return "CAT not ready";
    }
    // The query is a CAT command between tones' neighbours; never during a transmission.
    if (decode_tx_state_get_tx_active() || s_tune) {
        return "TX active";
    }
    if (radio_control_query_state() != ESP_OK) {
        return "the radio cannot report its state";
    }
    return nullptr;
}

// Call CQ and a reply are refused unless the radio is ready (tx_ready.h): a
// queue entry with no radio is skipped slot after slot without using a try, so
// it would key by itself when a radio was plugged in, however much later.
// Then the radio must be on the station's dial: one moved by hand belongs to no channel (station_channel.h).
static const char *tx_refusal(void) {
    if (const char *why = tx_ready_refusal(porta_p4_station_call_ok(), radio_control_ready(),
                                           radio_select_audio_ready(), s_decode_failed)) {
        return why;
    }
    static char s_off_dial[40];
    return station_off_dial_refusal(porta_p4_station_dials(), s_off_dial, sizeof s_off_dial);
}

const char *porta_host_cq_call(uint32_t dial_hz, uint8_t mode) {
    if (porta_link_test_active()) {
        return "link test";
    }
    ensure_seeded();
    if (const char *why = tx_refusal()) {
        return why;
    }
    if (const char *why = tx_scheduler_swr_hold_refusal()) {
        return why;
    }
    // Any channel of the receive plan, on whichever band: the page offers every channel on a band that is not
    // receive only.
    const RxMode rx_mode = mode == PORTA_QUEUE_MODE_FT4 ? RxMode::FT4 : RxMode::FT8;
    const RxChannel channel{dial_hz, rx_mode};
    if (!station_on_dial(porta_p4_station_dials()) || rx_plan_channel_of(channel) < 0) {
        // FT8's is listened to whenever the radio is on the station's dial; else a page behind a band change.
        return station_channel(porta_p4_station_dials(), rx_mode, nullptr) ? "not a channel the station listens to"
                                                                             : "FT4 is not decoded";
    }
    if (const char *why = porta_p4_station_rx_only_refusal(channel.dial_hz)) {
        return why;
    }
    if (autoseq_cq_entry_id() != 0) {
        return "a CQ is already queued";
    }
    if (!tx_scheduler_call_cq(channel)) {
        return "TX queue full";
    }
    return nullptr;
}

const char *porta_host_queue_tries(uint16_t entry_id, uint8_t tries) {
    switch (autoseq_set_entry_tries(entry_id, tries)) {
        case AutoseqTriesResult::Ok:
            tx_scheduler_rearm();
            return nullptr;
        case AutoseqTriesResult::UnknownEntry:
            return "unknown entry";
        case AutoseqTriesResult::OutOfRange:
            return "tries out of range";
    }
    return "tries refused";
}

const char *porta_host_queue_parity(uint16_t entry_id, uint8_t parity) {
    if (parity > 1) {
        return "parity is 0 or 1";
    }
    switch (autoseq_set_cq_parity(entry_id, parity)) {
        case AutoseqParityResult::Ok:
            tx_scheduler_rearm();
            return nullptr;
        case AutoseqParityResult::UnknownEntry:
            return "unknown entry";
        case AutoseqParityResult::NotCq:
            return "only a CQ's parity can change";
    }
    return "parity refused";
}

void porta_host_link_test(bool active, bool tune) {
    if (!active) {
        if (s_tune) {
            porta_host_tune(false, 0);
        }
        return;
    }
    porta_host_tx_cancel();
    autoseq_clear();
    if (tune) {
        porta_host_tune(true, 0);
    }
}

static const char *apply_reply_touch(const UiRxLine &msg) {
    const AutoseqTouchResult touch =
        autoseq_on_touch(msg, decode_tx_state_get_tx_active());
    if (touch == AutoseqTouchResult::IgnoredInProgress) {
        return "QSO in progress";
    }
    if (touch == AutoseqTouchResult::NoRoom) {
        return "TX queue full";
    }
    AutoseqTxEntry pending{};
    if (!decode_tx_state_get_tx_active() && autoseq_fetch_pending_tx(pending)) {
        arm_pending_tx(pending);
    }
    return nullptr;
}

const char *porta_host_queue_cancel(uint16_t entry_id) {
    // Cancelling the QSO on the air stops the transmission too, not only its
    // later ones (operator decision, 2026-09-26).
    const bool on_air = decode_tx_state_get_tx_active() &&
                        autoseq_transmitting_entry_id() == entry_id;
    if (!autoseq_drop_by_entry_id(entry_id)) {
        return "unknown entry";
    }
    if (on_air) {
        tx_scheduler_cancel();
    }
    ESP_LOGI(TAG, "queue cancel entry_id=%u", (unsigned)entry_id);
    return nullptr;
}

const char *porta_host_queue_reply(uint32_t decode_id) {
    if (porta_link_test_active()) {
        return "link test";
    }
    if (const char *why = tx_refusal()) {
        return why;
    }
    if (const char *why = tx_scheduler_swr_hold_refusal()) {
        return why;
    }
    UiRxLine msg;
    if (!find_decode_for_reply(decode_id, &msg)) {
        return "unknown decode";
    }
    // The ring holds hours of decodes and the card calls from any of them (webapp.md, the callsign card: Call),
    // so the channel one was heard on may have left the receive plan since. A QSO goes out on its entry's
    // channel: refused here, as a CQ on such a channel is, whatever the page checked.
    if (rx_plan_channel_of(msg.channel) < 0) {
        return "not a channel the station listens to";
    }
    if (const char *why = porta_p4_station_rx_only_refusal(msg.channel.dial_hz)) {
        return why;
    }
    tx_scheduler_swr_operator_start(false);
    const char *why = apply_reply_touch(msg);
    if (why) {
        ESP_LOGI(TAG, "queue reply decode_id=%lu: %s", (unsigned long)decode_id, why);
        return why;
    }
    ESP_LOGI(TAG, "queue reply decode_id=%lu ok", (unsigned long)decode_id);
    return nullptr;
}

namespace {

std::string today_qso_file_name() {
    time_t now = static_cast<time_t>(rtc_now_ms() / 1000);
    struct tm t {};
    localtime_r(&now, &t);
    char name[20];
    std::snprintf(name, sizeof(name), "%04d%02d%02d.adi", (t.tm_year + 1900) % 10000,
                  (t.tm_mon + 1) % 100, t.tm_mday % 100);
    return name;
}

bool p4_reject_active_log_mutation(const char *basename) {
    if (!basename || basename[0] == '\0') {
        return false;
    }
    // Refuse while transmitting, decoding or streaming audio: qmx_audio_ready()
    // feeds the same "streaming"/"audio_rx" config fields as
    // porta_host_config_snapshot() above.
    if (!decode_tx_state_get_tx_active() && !decode_tx_state_get_decode_in_progress() &&
        !qmx_audio_ready()) {
        return false;
    }
    return today_qso_file_name() == basename;
}

}  // namespace

// An empty name is every QSO; otherwise one day's, refused for today's while transmitting, decoding or streaming.
const char *porta_host_file_delete(const char *filename) {
    if (!filename || filename[0] == '\0') {
        return qso_log_store_clear();
    }
    if (p4_reject_active_log_mutation(filename)) {
        return "active log locked";
    }
    return qso_log_store_delete_day(qso_log_day_of(filename));
}

// The host half of the sidekick's factory reset. No restart: a P4 reset can leave the QMX
// unenumerated until it is replugged (row qdcm), and everything a reset has to change is the
// Station settings, which are reseeded in place. The radio is left where it is; the next band or
// frequency write moves it. Refuses before changing anything it can: transmitting, or no storage.
const char *porta_host_factory_reset(uint8_t flags) {
    if (decode_tx_state_get_tx_active()) {
        return "transmitting";
    }
    if (!storage_service_firmware_available()) {
        return "storage unavailable";
    }
    if (flags & PORTA_FACTORY_RESET_LOGS) {
        if (const char *why = qso_log_store_clear()) {
            return why;
        }
    }
    if (!station_storage_clear()) {
        return "settings delete failed";
    }
    // Nothing queued under the old callsign or frequency should go out.
    porta_host_tx_cancel();
    autoseq_clear();
    station_seed_adv_defaults();
    ESP_LOGW(TAG, "factory reset: Station settings back to defaults%s",
             (flags & PORTA_FACTORY_RESET_LOGS) ? ", QSO logs deleted" : "");
    return nullptr;
}

namespace {

std::vector<QsoBrowseBand> s_porta_read_bands;

void fill_browse_bands(void) {
    ensure_seeded();
    s_porta_read_bands.clear();
    s_porta_read_bands.reserve(kStationBandCount);
    for (int i = 0; i < kStationBandCount; ++i) {
        float khz = kStationFt8DefaultKhz[i];
        for (const StationChannel &c : station_band_channels(s_station, i)) {
            if (!c.ft4) {
                khz = c.khz;
                break;
            }
        }
        s_porta_read_bands.push_back({kStationBandNames[i], khz});
    }
}

}  // namespace

namespace {

// Each record goes through the same pager the daily files did, so its row is what the QSOs tab has always
// read (docs/architecture/logging.md, The four-place field chain), with the record's ID and date.
size_t emit_records(const std::vector<QsoLogRecord> &records) {
    QsoBrowsePager pager;
    fill_browse_bands();
    size_t sent = 0;
    for (const QsoLogRecord &r : records) {
        qso_browse_pager_reset(&pager, 0, 1);
        qso_browse_pager_feed(&pager, r.fields + "<eor>", s_porta_read_bands.data(),
                              static_cast<int>(s_porta_read_bands.size()));
        if (pager.entries.empty()) continue;
        const QsoLogEntry &e = pager.entries[0];
        porta_qso_entry_row_t row = {};
        row.id = r.id;
        row.date = r.date;
        row.flags = r.imported ? PORTA_ROW_IMPORTED : 0;
        std::snprintf(row.time_on, sizeof(row.time_on), "%s", e.time_on.c_str());
        std::snprintf(row.band, sizeof(row.band), "%s", e.band.c_str());
        std::snprintf(row.call, sizeof(row.call), "%s", e.call.c_str());
        row.rst_sent = (int8_t)(e.has_rst_sent ? e.rst_sent : -99);
        row.rst_rcvd = (int8_t)(e.has_rst_rcvd ? e.rst_rcvd : -99);
        std::snprintf(row.grid, sizeof(row.grid), "%s", e.grid.c_str());
        std::snprintf(row.freq, sizeof(row.freq), "%s", e.freq.c_str());
        std::snprintf(row.my_grid, sizeof(row.my_grid), "%s", e.my_grid.c_str());
        std::snprintf(row.comment, sizeof(row.comment), "%s", e.comment.c_str());
        std::snprintf(row.mode, sizeof(row.mode), "%s", e.mode.c_str());
        std::snprintf(row.station_callsign, sizeof(row.station_callsign), "%s",
                      e.station_callsign.c_str());
        std::snprintf(row.my_pota_ref, sizeof(row.my_pota_ref), "%s", e.my_pota_ref.c_str());
        std::snprintf(row.my_sota_ref, sizeof(row.my_sota_ref), "%s", e.my_sota_ref.c_str());
        porta_emit_file_entry(row);
        ++sent;
    }
    return sent;
}

}  // namespace

constexpr size_t kLogPageRows = 32;
static_assert(kLogPageRows + 2 + 8 <= PORTA_OUT_QUEUE_LEN, "a page, its TOTAL and ACK, and room for events, fit the queue");

// A page of our own records newest first by date, time and ID, sent at once with how many match, then ACKed
// (docs/architecture/logging.md, The store on the main board).
const char *porta_host_log_page(const porta_log_page_req_t &req) {
    if (!qso_log_store_ready()) {
        return "log unavailable";
    }
    const int64_t start_us = esp_timer_get_time();
    // Imported records too, unless asked for this station's own: the QSOs list, its summary and the card
    // show them; the downloads and the QRZ sync ask for our own alone (docs/architecture/logging.md).
    QsoStoreFilter filter;
    filter.unsent = (req.flags & PORTA_LOG_PAGE_UNSENT) != 0;
    filter.whose = (filter.unsent || (req.flags & PORTA_LOG_PAGE_OWN)) ? QsoStoreWhose::OWN : QsoStoreWhose::ANY;
    if (req.flags & PORTA_LOG_PAGE_DATE) {
        if (req.date == 0) {
            return "malformed";
        }
        filter.date = req.date;
    }
    if (req.flags & PORTA_LOG_PAGE_CALL) {
        filter.call = req.call;
    }
    QsoStoreCursor before;
    before.date = req.before_date;
    before.time = req.before_time;
    before.id = req.before_id;
    // At most kLogPageRows rows: the reply goes out through the Port A queue (PORTA_OUT_QUEUE_LEN frames,
    // events sent alongside it included), which drops its oldest frames when full, and those would be the
    // page's newest rows, lost with no sign. A page cut here ends at its oldest row, so the next page, asked
    // from it, loses nothing (row ujtv).
    const size_t take = std::min<size_t>(req.take, kLogPageRows);
    std::vector<QsoLogRecord> records;
    QsoStoreSummary sum;
    const size_t matched = qso_log_store_page(filter, before, take, &records, &sum);
    const size_t sent = emit_records(records);
    porta_log_summary_t wire = {};
    wire.total = static_cast<uint32_t>(sum.count);
    wire.first_date = sum.first_date;
    wire.last_date = sum.last_date;
    wire.days = static_cast<uint16_t>(std::min<size_t>(sum.days, UINT16_MAX));
    wire.pairs_total = static_cast<uint8_t>(std::min<size_t>(sum.pairs_total, UINT8_MAX));
    wire.pair_count = static_cast<uint8_t>(std::min<size_t>(sum.pair_count, PORTA_LOG_SUMMARY_PAIRS));
    for (size_t i = 0; i < wire.pair_count; ++i) {
        std::snprintf(wire.pairs[i].band, sizeof(wire.pairs[i].band), "%s", qso_log_store_band_name(sum.pairs[i].band));
        std::snprintf(wire.pairs[i].mode, sizeof(wire.pairs[i].mode), "%s", qso_log_store_mode_name(sum.pairs[i].mode));
        wire.pairs[i].count = static_cast<uint16_t>(std::min<uint32_t>(sum.pairs[i].count, UINT16_MAX));
    }
    porta_emit_file_summary(wire);
    porta_emit_ack(PORTA_MSG_LOG_PAGE);
    ESP_LOGI(TAG, "LOG_PAGE flags=%u entries=%u of %u take=%u in %lld us", (unsigned)req.flags, (unsigned)sent,
             (unsigned)matched, (unsigned)take, (long long)(esp_timer_get_time() - start_us));
    return nullptr;
}

// The heard ring's band index for a dial: kStationBandNames' index, kStationBandCount for none
// (heard_ring_summary()'s band_of).
static uint8_t heard_band_of(uint32_t dial_hz) {
    const char *name = adif_band_for_hz(dial_hz);
    for (int i = 0; name && i < kStationBandCount; ++i) {
        if (strcasecmp(kStationBandNames[i], name) == 0) {
            return static_cast<uint8_t>(i);
        }
    }
    return static_cast<uint8_t>(kStationBandCount);
}

constexpr size_t kHeardPageRows = 24;
static_assert(kHeardPageRows + kHeardSummaryGroups + 2 + 8 <= PORTA_OUT_QUEUE_LEN,
              "a heard page, its groups, summary and ACK, and room for events, fit the queue");
static_assert(PORTA_HEARD_TEXT_MAX == kHeardTextChars && PORTA_HEARD_HOURS == kHeardHours &&
                  PORTA_HEARD_NO_SNR == kHeardNoSnr && PORTA_HEARD_CQ == kHeardCq &&
                  PORTA_HEARD_GROUPS_MAX == kHeardSummaryGroups && PORTA_HEARD_TX == kHeardTx &&
                  PORTA_HEARD_TX_STOPPED == kHeardTxStopped && PORTA_HEARD_TX_NOT_KEYED == kHeardTxNotKeyed,
              "the wire's heard rows are the ring's");

// A page of the heard ring newest first, of one sender or of every decode, with what the filter adds up to,
// then ACKed (docs/architecture/decode.md, The heard ring). The ring is the main loop's, as this is.
const char *porta_host_station_file(void) {
    ensure_seeded();
    const std::string text = station_storage_text_masked(s_station);
    if (text.empty()) {
        return "no settings";
    }
    porta_emit_station_text(text.data(), text.size());
    porta_emit_ack(PORTA_MSG_STATION_FILE);
    return nullptr;
}

const char *porta_host_heard_page(const porta_heard_page_req_t &req) {
    const HeardRing *ring = decode_pipeline_heard();
    const int64_t start_us = esp_timer_get_time();
    const char *call = (req.flags & PORTA_HEARD_PAGE_CALL) ? req.call : "";
    // At most kHeardPageRows, for the queue (porta_host_log_page()'s note): a page cut here ends at its oldest
    // row, and the next, asked from it, loses nothing.
    const size_t take = std::min<size_t>(req.take, kHeardPageRows);
    const HeardRecord *rows[kHeardPageRows];
    const HeardPage page = heard_ring_page(ring, call, req.before, rows, take);
    for (size_t i = 0; i < page.count; ++i) {
        const HeardRecord &r = *rows[i];
        porta_heard_row_t wire = {};
        wire.seq = r.seq;
        wire.slot_idx = r.slot_idx;
        wire.dial_hz = r.dial_hz;
        wire.offset_hz = r.offset_hz;
        wire.dt_centis = r.dt_centis;
        wire.snr = r.snr;
        wire.slot_len_ds = r.slot_len_ds;
        wire.flags = r.flags & (PORTA_HEARD_CQ | PORTA_HEARD_TX | PORTA_HEARD_TX_STOPPED | PORTA_HEARD_TX_NOT_KEYED);
        std::snprintf(wire.text, sizeof(wire.text), "%s", r.text);
        // What the log knows of the sender now, as a live decode carries it (station_worked()): the sender is
        // field2, split from the text as the decoder splits it (decode_fields_fill()).
        RxDecodeEntry split = {};
        std::snprintf(split.text, sizeof(split.text), "%s", r.text);
        decode_fields_fill(&split);
        wire.worked = (split.field2[0] && !(r.flags & kHeardTx)) ? station_worked(split.field2, r.dial_hz) : 0;
        porta_emit_heard_row(wire);
    }
    const HeardSummary sum = heard_ring_summary(ring, call, heard_band_of);
    for (size_t g = 0; g < sum.groups; ++g) {
        const HeardGroupSummary &src = sum.group[g];
        porta_heard_group_t wire = {};
        std::snprintf(wire.band, sizeof(wire.band), "%s", src.band < kStationBandCount ? kStationBandNames[src.band] : "");
        wire.slot_len_ds = src.slot_len_ds;
        wire.count = src.count;
        wire.first_secs = src.first_secs;
        wire.last_secs = src.last_secs;
        wire.snr_now = src.snr_now;
        wire.snr_median = src.snr_median;
        wire.snr_best = src.snr_best;
        std::memcpy(wire.hourly, src.hourly, sizeof(wire.hourly));
        porta_emit_heard_group(wire);
    }
    porta_heard_summary_t wire = {};
    wire.count = sum.count;
    wire.since_secs = sum.since_secs;
    wire.hour_end = sum.hour_end;
    wire.flags = static_cast<uint8_t>((sum.wrapped ? PORTA_HEARD_WRAPPED : 0) |
                                      (sum.more_groups ? PORTA_HEARD_MORE_GROUPS : 0) |
                                      (page.more ? PORTA_HEARD_MORE : 0) | (page.lost ? PORTA_HEARD_LOST : 0));
    porta_emit_heard_summary(wire);
    porta_emit_ack(PORTA_MSG_HEARD_PAGE);
    ESP_LOGI(TAG, "HEARD_PAGE flags=%u rows=%u of %u groups=%u in %lld us", (unsigned)req.flags, (unsigned)page.count,
             (unsigned)sum.count, (unsigned)sum.groups, (long long)(esp_timer_get_time() - start_us));
    return nullptr;
}

// A record from the operator's QRZ logbook, or a slice of it (qso_log_store_import()).
const char *porta_host_log_import(const char *fields, size_t len) {
    switch (qso_log_store_import(std::string(fields, len))) {
        case QsoStoreStatus::OK:
        case QsoStoreStatus::UNCHANGED:
            return nullptr;
        case QsoStoreStatus::BAD_FIELDS:
            return "bad fields";
        case QsoStoreStatus::TOO_LONG:
            return "too long";
        case QsoStoreStatus::FULL:
            return "log full";
        case QsoStoreStatus::WRITE_FAILED:
            return qso_log_store_ready() ? "write failed" : "log unavailable";
        default:
            return "refused";
    }
}

// Fields set on a record, as the store's patch takes them: any field, from any paired browser.
const char *porta_host_log_set(uint32_t id, const char *fields, size_t len) {
    switch (qso_log_store_set(id, std::string(fields, len))) {
        case QsoStoreStatus::OK:
        case QsoStoreStatus::UNCHANGED:
            ESP_LOGI(TAG, "LOG_SET %lu: %.*s", (unsigned long)id, (int)len, fields);
            return nullptr;
        case QsoStoreStatus::NOT_FOUND:
            return "no record";
        case QsoStoreStatus::BAD_FIELDS:
            return "bad fields";
        case QsoStoreStatus::TOO_LONG:
            return "too long";
        case QsoStoreStatus::FULL:
            return "log full";
        case QsoStoreStatus::WRITE_FAILED:
            return qso_log_store_ready() ? "write failed" : "log unavailable";
        default:
            return "refused";
    }
}
