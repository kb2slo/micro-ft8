#include "dial_history.h"
#include "decode_pipeline.h"
#include "decode_limits.h"
#include "decode_core_busy.h"
#include "decode_fields.h"
#include "decode_sync.h"
#include "heard_grid.h"
#include "porta_proto.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"

#include "autoseq.h"
#include "callsign_hashtable.h"
#include "decode_sort.h"
#include "decode_tx_state.h"
#include "debug_log.h"
#include "protocol.h"
#include "rtc_core.h"

extern "C" {
#include "common/decode_psram.h"
#include "ft8/constants.h"
#include "ft8/decode.h"
#include "ft8/message.h"
#include "decode_core.h"
#include "decode_subtract.h"
#include "decode_workers.h"
#include "decode_budget.h"
}

#include "adif.h"

static const char* TAG = "DECODE";

// Bare forward declarations for the seams this pipeline needs but doesn't
// own: the main board's own file (poe_p4/main) defines each.
//
//   arm_from_autoseq: the TX-arming trigger.
//   porta_emit_decode: the sidekick link. Safe to call unconditionally --
//     no-op until porta_start() has run.
//
// Each is called from decode_pipeline_apply(), on the main loop.
void arm_from_autoseq();
void porta_emit_decode(uint32_t decode_id, const char* text, int snr, int offset_hz,
                       float dt_s, bool is_cq, bool is_to_me, bool is_recent_qso,
                       uint32_t slot_idx, uint8_t slot_len_ds, uint32_t dial_hz,
                       uint8_t worked);

AdifLoggerDedupe s_adif_logger_dedupe;

// What the log knows of a decode's sender (decode_pipeline_set_worked()); unset, nothing.
static uint8_t (*s_worked_fn)(const char* call) = nullptr;
void decode_pipeline_set_worked(uint8_t (*fn)(const char* call)) { s_worked_fn = fn; }

// autoseq refuses a recently logged call a new QSO for this long, and expires
// its parked entry after the same span; unequal, one outlives the other.
static_assert(AUTOSEQ_INACTIVE_EXPIRY_MS == kAdifLoggerDedupeWindowMs,
              "parked-entry expiry must match the recently-worked window");

// The window is per call, band and mode (adif_logger_dedupe_key()); the band is the channel's dial's.
bool decode_pipeline_recently_logged(const std::string& dxcall_norm, RxChannel channel) {
  const int64_t now_ms = rtc_now_ms();
  const std::string key = adif_logger_dedupe_key(dxcall_norm, adif_band_for_hz(channel.dial_hz),
                                                 channel.mode == RxMode::FT4 ? "FT4" : "FT8");
  return adif_logger_dedupe_is_duplicate(&s_adif_logger_dedupe, key, now_ms);
}

// Whether the station listens to a channel now (decode_pipeline_set_channel_listened()); null listens to all.
static bool (*s_channel_listened)(RxChannel channel) = nullptr;

void decode_pipeline_set_channel_listened(bool (*fn)(RxChannel channel)) {
  s_channel_listened = fn;
}

// ---- Heard grids (heard_grid.h). Main loop only, so not locked:
// decode_pipeline_apply() notes each decode, and autoseq reads the table when
// a QSO logs. Times are uptime, not rtc_now_ms(): the table empties on reboot
// anyway, so it never waits on the clock being set. ----
// When the station's last slot showed the clock on its slots (decode_sync_phase_good()), in uptime seconds,
// so a clock set does not move it; 0 for never. Written by the decode task, read on the main loop: 32 bits,
// one store on the P4.
static constexpr int32_t kPhaseGoodForS = 120;
static volatile int32_t s_phase_good_uptime_s = 0;

bool decode_pipeline_phase_good(void) {
  const int32_t at = s_phase_good_uptime_s;
  return at != 0 && (int32_t)(esp_timer_get_time() / 1000000) - at <= kPhaseGoodForS;
}

bool decode_pipeline_heard_grid(const std::string& dxcall_norm, std::string* grid_out) {
  return heard_grid_lookup(dxcall_norm.c_str(), esp_timer_get_time() / 1000, grid_out);
}

// ---- Recent decodes, keyed by the id handed out with EVENT DECODE (docs/architecture/webapp.md (Screens)) so Port A's QUEUE_REPLY can name one without re-parsing rendered text
// on the phone. A ring, not a map: bounded and allocation-free like
// everything else on this path. An id that has scrolled out of the ring
// resolves to nothing, which porta_host_queue_reply reports plainly rather
// than guessing. Main loop only, so not locked: decode_pipeline_apply()
// writes it and QUEUE_REPLY reads it. ----
constexpr int kDecodeIdRingLen = 64;
struct DecodeIdEntry {
  uint32_t id = 0;  // 0 = empty slot
  UiRxLine rx;
};
static DecodeIdEntry s_decode_ring[kDecodeIdRingLen];
static int s_decode_ring_next = 0;
static uint32_t s_next_decode_id = 1;  // 0 is "not a real decode"

// The mode a channel's decodes, and a QSO from one, run in.
static RxMode rx_mode_of(const ProtocolConfig* mode) {
  return mode->protocol_id == FTX_PROTOCOL_FT4 ? RxMode::FT4 : RxMode::FT8;
}

// Assigns the next id, remembers enough of `e` to reconstruct a UiRxLine for
// a later reply, and returns the id for porta_emit_decode() to carry.
static uint32_t remember_decode_for_reply(const RxDecodeEntry& e, RxChannel channel) {
  uint32_t id = s_next_decode_id++;
  if (s_next_decode_id == 0) {
    s_next_decode_id = 1;  // skip the sentinel on wrap
  }
  DecodeIdEntry& slot = s_decode_ring[s_decode_ring_next];
  s_decode_ring_next = (s_decode_ring_next + 1) % kDecodeIdRingLen;
  slot.id            = id;
  slot.rx.text        = e.text;
  slot.rx.field1      = e.field1;
  slot.rx.field2      = e.field2;
  slot.rx.field3      = e.field3;
  slot.rx.snr         = e.snr;
  slot.rx.offset_hz   = e.offset_hz;
  slot.rx.slot_id     = e.slot_id;
  slot.rx.is_cq       = e.is_cq;
  slot.rx.is_to_me    = e.is_to_me;
  slot.rx.is_recent_qso = e.is_recent_qso;
  slot.rx.channel = channel;
  return id;
}

bool find_decode_for_reply(uint32_t decode_id, UiRxLine* out) {
  if (decode_id == 0) return false;
  for (int i = 0; i < kDecodeIdRingLen; ++i) {
    if (s_decode_ring[i].id == decode_id) {
      *out = s_decode_ring[i].rx;
      return true;
    }
  }
  return false;
}

// ---- Static decode workspace (zero heap allocation) ----
// Use the shared RxDecodeEntry type from decode_types.h so we can hand it
// directly to porta_emit_decode without any conversion.
#define DEC_MAX       RX_MAX_DECODES       // 32
#define DEC_TEXT_MAX  RX_TEXT_MAX          // 64
#define DEC_FIELD_MAX RX_FIELD_MAX         // 20
typedef RxDecodeEntry DecodeMsg;

// ---- One channel's decode (docs/roadmap/several-channels.md, A channel): the slot's decode in progress
// (decode_core.h) and the list it builds. In PSRAM on the P4 (memory.md), one per channel; used only
// on the decode task, during decode_slot(). ----
struct DecodeChannel {
  decode_core_t core;
  DecodeMsg dec[DEC_MAX];
  bool standard[DEC_MAX];  // each dec[] entry's ft8_lib FTX_MESSAGE_TYPE_STANDARD, for heard_grid_note()
  int count;
};
static DECODE_PSRAM_BSS DecodeChannel s_channels[RX_MAX_CHANNELS];

// ---- The decode task's hand-off to the main loop (docs/architecture/main_board.md, P4).
// The main loop owns autoseq, the armed TX, the decode-id ring and the
// recently-worked and heard-grid tables, so the decode task touches none of
// them: it publishes each slot's decodes here, and decode_pipeline_apply()
// does the rest. One slot deep per channel, copied by value with no heap, under a mutex
// as porta's frame queue is. A result still waiting when the channel's next is
// published means the main loop went a whole slot without a pass; the older
// one is dropped, and the drop is logged. ----
struct DecodeSlotResult {
  int channel;
  const ProtocolConfig* mode;
  bool station;            // the station's channel: its decodes go to autoseq
  int32_t dial_offset_hz;  // the channel's dial against the radio's (ft8_audio_pipeline.h)
  int64_t slot_idx;
  int64_t published_us;  // esp_timer
  int count;
  DecodeMsg dec[DEC_MAX];
  bool standard[DEC_MAX];
};
// Each channel's copy, and the main loop's one in decode_pipeline_apply(), are static, in PSRAM on the
// P4, 4,680 bytes each (docs/architecture/memory.md lists them): the CPU copies them once a slot.
static DECODE_PSRAM_BSS DecodeSlotResult s_result[RX_MAX_CHANNELS];  // guarded by result_mutex()
static bool s_result_pending[RX_MAX_CHANNELS] = {};                  // guarded by result_mutex()

// A wait this long is 25 main-loop passes: the loop was stalled, not busy.
constexpr int64_t kLateApplyMs = 250;

static SemaphoreHandle_t result_mutex() {
  static StaticSemaphore_t buffer;
  static SemaphoreHandle_t mutex = xSemaphoreCreateMutexStatic(&buffer);
  return mutex;
}

// Decode task.
static void publish_slot_result(const ft8_slot_t* slot, const DecodeChannel& dc) {
  const int c = slot->channel;
  int64_t dropped_slot = -1;
  xSemaphoreTake(result_mutex(), portMAX_DELAY);
  DecodeSlotResult* r = &s_result[c];
  if (s_result_pending[c]) dropped_slot = r->slot_idx;
  r->channel = c;
  r->mode = slot->mode;
  r->station = slot->station;
  r->dial_offset_hz = slot->dial_offset_hz;
  r->slot_idx = slot->slot_idx;
  r->published_us = esp_timer_get_time();
  r->count = dc.count;
  memcpy(r->dec, dc.dec, sizeof(dc.dec[0]) * (size_t)dc.count);
  memcpy(r->standard, dc.standard, sizeof(dc.standard[0]) * (size_t)dc.count);
  s_result_pending[c] = true;
  xSemaphoreGive(result_mutex());
  if (dropped_slot >= 0) {
    char buf[64];
    snprintf(buf, sizeof(buf), "DECODE slot %lld dropped, never applied", (long long)dropped_slot);
    ESP_LOGW(TAG, "%s", buf);
    debug_log_line(buf);
  }
}

// Main loop.
// Copies every field of DecodeSlotResult but the unused tails of its arrays: a field added there and not
// here reads an earlier slot's value on the main loop, or zero (an8x's station and dial offset read the
// heap's leftovers, 2026-11-07).
static bool take_slot_result(int c, DecodeSlotResult* out) {
  xSemaphoreTake(result_mutex(), portMAX_DELAY);
  const DecodeSlotResult* r = &s_result[c];
  const bool pending = s_result_pending[c];
  if (pending) {
    out->channel = r->channel;
    out->mode = r->mode;
    out->station = r->station;
    out->dial_offset_hz = r->dial_offset_hz;
    out->slot_idx = r->slot_idx;
    out->published_us = r->published_us;
    out->count = r->count;
    memcpy(out->dec, r->dec, sizeof(r->dec[0]) * (size_t)r->count);
    memcpy(out->standard, r->standard, sizeof(r->standard[0]) * (size_t)r->count);
    s_result_pending[c] = false;
  }
  xSemaphoreGive(result_mutex());
  return pending;
}

bool decode_pipeline_result_pending(bool ft4) {
  xSemaphoreTake(result_mutex(), portMAX_DELAY);
  bool pending = false;
  // The channel whose decodes gate this transmission: the one in its mode, the station's or FT4's beside it.
  for (int c = 0; c < RX_MAX_CHANNELS; ++c) {
    if (!s_result_pending[c]) continue;
    const DecodeSlotResult* r = &s_result[c];
    pending = pending || ((rx_mode_of(r->mode) == RxMode::FT4) == ft4);
  }
  xSemaphoreGive(result_mutex());
  return pending;
}

// ---- The station call, the decode task's one input from the main loop: a
// copy the main loop sets (decode_pipeline_set_my_call()) and each decode
// reads once, so the decode task never reads g_call while a Station change
// rewrites it. ----
static char s_my_call[DEC_FIELD_MAX] = "";  // guarded by my_call_mutex()

static SemaphoreHandle_t my_call_mutex() {
  static StaticSemaphore_t buffer;
  static SemaphoreHandle_t mutex = xSemaphoreCreateMutexStatic(&buffer);
  return mutex;
}

void decode_pipeline_set_my_call(const std::string& call) {
  xSemaphoreTake(my_call_mutex(), portMAX_DELAY);
  snprintf(s_my_call, sizeof(s_my_call), "%s", call.c_str());
  xSemaphoreGive(my_call_mutex());
}

// Plain-C normalize: strip <>, uppercase, write into out[out_sz].
static void dec_normalize_call(const char* src, char* out, int out_sz) {
  const char* p = src;
  if (*p == '<') ++p;
  int len = (int)strlen(p);
  if (len > 0 && p[len - 1] == '>') --len;
  if (len >= out_sz) len = out_sz - 1;
  for (int i = 0; i < len; ++i) out[i] = (char)toupper((unsigned char)p[i]);
  out[len] = '\0';
}

static int dec_sort_cmp(const void* a, const void* b) {
  const DecodeMsg* da = (const DecodeMsg*)a;
  const DecodeMsg* db = (const DecodeMsg*)b;
  const DecodeSortEntry ea = {da->is_to_me, da->is_recent_qso, da->is_cq, da->snr};
  const DecodeSortEntry eb = {db->is_to_me, db->is_recent_qso, db->is_cq, db->snr};
  return decode_sort_cmp(&ea, &eb);
}

// FreeRTOS run-time counter at the start of this decode, and each core's idle
// task counter then. The P4 is dual-core; core 1's idle task exists.
// portGET_RUN_TIME_COUNTER_VALUE is esp_timer microseconds, uint32.
static uint32_t s_rt_at_decode = 0;
static uint32_t s_idle_at_decode[2] = {0, 0};

static void sample_decode_cores(void) {
  s_rt_at_decode = (uint32_t)portGET_RUN_TIME_COUNTER_VALUE();
  s_idle_at_decode[0] = (uint32_t)ulTaskGetIdleRunTimeCounterForCore(0);
  s_idle_at_decode[1] = (uint32_t)ulTaskGetIdleRunTimeCounterForCore(1);
}

// One line per receive slot, on the console (docs/architecture/decode.md, Slot lines), written after the
// slot is marked done, since a line is milliseconds at 115200. dec is esp_timer, sampled before the
// write: a clock step in this function must not land in the duration. left is the soft clock's time
// until the boundary. y is the sync step this slot, 0 if none: a line per message at 115200 was once
// inside the decode's timer. b is each core's busy percent over this decode (core 0, then core 1). A
// line over 64 characters is written without y, so the line keeps one shape for the tools that parse it.
static void log_slot_summary(const ft8_slot_t* slot, const decode_core_t* core, int num_candidates,
                             int msg_count, int tome, int sync_ms, int64_t decode_t0_us) {
  const int64_t dec_ms = (esp_timer_get_time() - decode_t0_us) / 1000;
  const int64_t slot_ms = slot->mode->slot_time_ms;
  const int64_t slot_idx = slot->slot_idx;
  int64_t left_ms = 0;
  if (slot_idx >= 0 && slot_ms > 0) left_ms = (slot_idx + 1) * slot_ms - rtc_now_ms();
  const uint32_t elapsed = (uint32_t)portGET_RUN_TIME_COUNTER_VALUE() - s_rt_at_decode;
  const int busy0 = decode_core_busy_pct(
      (uint32_t)ulTaskGetIdleRunTimeCounterForCore(0) - s_idle_at_decode[0], elapsed);
  const int busy1 = decode_core_busy_pct(
      (uint32_t)ulTaskGetIdleRunTimeCounterForCore(1) - s_idle_at_decode[1], elapsed);
  // The work counted: units, searches run, and '!' when the budget cut the slot short.
  const char* cut = core->cut ? "!" : "";
  // "SLOT" for the station's channel, which tools/ parse from the console (tools/p4_console.py);
  // "SLOT/FT4" for one that only listens, "SLOT/FT8-80m" for one on another band. Not Port A: a line a slot took the sidekick's event ring
  // from decodes (docs/architecture/decode.md, Slot lines).
  char suffix[16] = "";
  if (!slot->station) {
    snprintf(suffix, sizeof(suffix), slot->band_label ? "/%s-%s" : "/%s", slot->mode->name,
             slot->band_label ? slot->band_label : "");
  }
  const int searches = core->pass + 1;
  // 128 covers a full int64 print. The y field is left out past 64 characters, as when this was a
  // Port A log line (64 at most), so the line keeps one shape for the tools that parse it.
  char buf[128];
  int n = snprintf(buf, sizeof(buf),
                   "SLOT%s %lld c%d m%d t%d dec%lld left%lld y%d u%dp%d%s b%d/%d", suffix,
                   (long long)slot_idx, num_candidates, msg_count, tome,
                   (long long)dec_ms, (long long)left_ms, sync_ms, core->spent, searches, cut, busy0, busy1);
  if (n > 64) {
    snprintf(buf, sizeof(buf),
             "SLOT%s %lld c%d m%d t%d dec%lld left%lld u%dp%d%s b%d/%d", suffix,
             (long long)slot_idx, num_candidates, msg_count, tome,
             (long long)dec_ms, (long long)left_ms, core->spent, searches, cut, busy0, busy1);
  }
  ESP_LOGI(TAG, "%s", buf);
}

// What decode_slot() does with each new message, in candidate order (decode_workers.h): the DXpedition
// rewrite, the list's text dedupe, and the entry's fields. Returns 0 once the list is full.
struct NewMessageContext {
  DecodeChannel* dc;
  const char* mycall_up;
  int slot_id;
};

static int on_new_message(void* context, const decode_core_message_t* message) {
  NewMessageContext& c = *static_cast<NewMessageContext*>(context);
  DecodeChannel& dc = *c.dc;
  const char* mycall_up = c.mycall_up;
  const int slot_id = c.slot_id;
  const char* text = message->text;
  const int snr_q = message->snr;
  const float freq_hz = message->freq_hz;
  const float time_s = message->time_s;

  char final_text[DEC_TEXT_MAX];
  snprintf(final_text, sizeof(final_text), "%s", text);
  if (decode_dxpedition_rewrite(text, mycall_up, final_text, sizeof(final_text))) {
    ESP_LOGI(TAG, "DXpedition raw match: %s", text);
  }

  // UI text dedup (linear scan — 32 entries max, no hash map needed)
  int dup_idx = -1;
  for (int j = 0; j < dc.count; ++j) {
    if (strcmp(dc.dec[j].text, final_text) == 0) { dup_idx = j; break; }
  }
  if (dup_idx >= 0) {
    if (snr_q > dc.dec[dup_idx].snr) {
      dc.dec[dup_idx].snr = snr_q;
      dc.dec[dup_idx].offset_hz = (int)lrintf(freq_hz);
      dc.dec[dup_idx].slot_id = slot_id;
    }
    return dc.count < DEC_MAX;
  }

  ESP_LOGD(TAG, "Decoded[%d] t=%.2fs f=%.1fHz snr=%d : %s",
           dc.count, time_s, freq_hz, snr_q, final_text);

  // Fill static entry
  DecodeMsg* d = &dc.dec[dc.count];
  // final_text is always NUL-terminated above; a same-size copy keeps -O2's stringop-truncation check quiet (B89).
  static_assert(sizeof(d->text) == sizeof(final_text), "RX list text and decode text buffers must match");
  memcpy(d->text, final_text, sizeof(d->text));
  d->snr = snr_q;
  d->offset_hz = (int)lrintf(freq_hz);
  d->slot_id = slot_id;
  d->time_s = time_s;

  decode_fields_fill(d);
  dc.standard[dc.count] = message->standard != 0;

  d->is_cq = (strncmp(d->text, "CQ ", 3) == 0 || strcmp(d->text, "CQ") == 0);

  char f1_norm[DEC_FIELD_MAX];
  dec_normalize_call(d->field1, f1_norm, DEC_FIELD_MAX);
  d->is_to_me = (mycall_up[0] != '\0' && strcmp(f1_norm, mycall_up) == 0);

  // The recently-worked table is the main loop's: decode_pipeline_apply() sets this.
  d->is_recent_qso = false;

  dc.count++;
  return dc.count < DEC_MAX;
}

// The second worker: decodes the next candidate ahead on core 0 while this task commits on core 1
// (docs/architecture/main_board.md, Tasks). Priority 1, the main loop's, so it takes only what the main
// loop, USB, ingest and Port A leave. Started on first use; NULL, and decode is serial, if it cannot.
static decode_helper_t* decode_helper() {
  static decode_helper_t* helper = nullptr;
  static bool tried = false;
  if (!tried) {
    tried = true;
    helper = decode_helper_start(0, 1);
    if (!helper) {
      ESP_LOGE(TAG, "decode helper could not start: decoding on one core");
      debug_log_line("DECODE helper could not start: one core");
    }
  }
  return helper;
}

// A slot is published: an FT4 one, the station's or beside it, marks its period for FT4's gate; the station's
// marks it applied for the TX gate, then clears the in-progress flag, in that order (decode_tx_state.h). Any other
// channel's slots touch neither, a channel on another band among them (ft8_audio_pipeline.cpp, clear_tx_slot()).
static void mark_station_slot_done(const ft8_slot_t* slot) {
  if (slot->band_label) {
    return;
  }
  if (rx_mode_of(slot->mode) == RxMode::FT4 && slot->slot_idx > decode_tx_state_get_ft4_applied_period_idx()) {
    decode_tx_state_set_ft4_applied_period_idx(slot->slot_idx);
  }
  if (!slot->station) {
    return;
  }
  if (slot->slot_idx > decode_tx_state_get_decode_applied_slot_idx()) {
    decode_tx_state_set_decode_applied_slot_idx(slot->slot_idx);
  }
  decode_tx_state_set_decode_in_progress(false);
}

void decode_slot(const ft8_slot_t* slot) {
  monitor_t* mon = slot->monitor;
  DecodeChannel& dc = s_channels[slot->channel];
  const int64_t decode_t0_us = esp_timer_get_time();
  sample_decode_cores();
  const int max_cand = DECODE_MAX_CANDIDATES;

  // ---- heap instrumentation ----
  size_t heap_entry = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  size_t heap_entry_largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  UBaseType_t stack_hw_entry = uxTaskGetStackHighWaterMark(NULL);
  ESP_LOGD(TAG, "DECODE_HEAP ENTER: free=%u largest=%u alltime_min=%u stack_hw=%u",
           (unsigned)heap_entry, (unsigned)heap_entry_largest,
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
           (unsigned)stack_hw_entry);

  dc.count = 0;

  // ---- slot index + once-per-slot hashtable maintenance ----
  const int64_t slot_idx = slot->slot_idx;
  int slot_id = (int)(slot_idx & 1);

  // Aged once each 15 s, by the station's slots: FT8's, or every other one of FT4's when it listens to FT4
  // alone, so a hashed call lives as long in either.
  static int64_t s_last_aged_slot = -1;
  const int64_t aged_slot = slot_idx * slot->mode->slot_time_ms / kProtocolFT8.slot_time_ms;
  if (slot->station && aged_slot != s_last_aged_slot) {
    s_last_aged_slot = aged_slot;
    hashtable_age_all();
  }

  // ---- the slot's decode (decode_core.h): two searches, each decode lowering its tones so the
  // second reads what that uncovered; half the estimated SNR, including the neighbouring time
  // subdivision (decode.md) ----
  // The slot's budget and search cost, by its mode and what shares its window (decode_budget.h).
  const int ft4 = slot->mode->protocol_id == FTX_PROTOCOL_FT4;
  const decode_core_config_t kCoreConfig = {
      .max_candidates = max_cand,
      .min_score = 5,
      .ldpc_iterations = 25,
      .passes = DECODE_SUBTRACT_PASSES,
      .subtract_neighbors = DECODE_SUBTRACT_NEIGHBORS,
      .subtract_fraction = DECODE_SUBTRACT_FRACTION,
      .hash_if = &hash_if,
      .budget_units = slot->budget_units > 0
                          ? slot->budget_units
                          : decode_budget_units(ft4, slot->slot_idx, slot->beside_other ? 1 : 0),
      .cost_search = decode_cost_search(ft4),
      .cost_candidate = DECODE_COST_CANDIDATE,
  };
  decode_core_t& core = dc.core;
  if (!decode_core_begin(&core, mon, slot->block_gain, &kCoreConfig)) {
    ESP_LOGW(TAG, "SNR not prepared: waterfall %d bins x freq_osr %d; SNRs read the floor",
             mon->wf.num_bins, mon->wf.freq_osr);
  }
  // ---- mycall uppercase (stack, not heap) ----
  char mycall_up[DEC_FIELD_MAX];
  xSemaphoreTake(my_call_mutex(), portMAX_DELAY);
  memcpy(mycall_up, s_my_call, sizeof(mycall_up));
  xSemaphoreGive(my_call_mutex());
  for (char* p = mycall_up; *p; ++p) *p = (char)toupper((unsigned char)*p);

  int num_candidates = 0;
  do {
    const int found = decode_core_search(&core);
    if (core.pass == 0) {
      num_candidates = found;
      ESP_LOGD(TAG, "Candidates found: %d", num_candidates);
    }
    if (core.pass == 0 && found <= 0) {
      ESP_LOGD(TAG, "No candidates found; keeping RX list");
      // No candidates means we processed the slot's audio but found nothing —
      // still counts as "applied" for the TX-trigger guard. Still handed over,
      // empty, so the main loop arms after it and a quiet band cannot stall
      // the CQ. Published before the marker, as below.
      publish_slot_result(slot, dc);
      mark_station_slot_done(slot);
      log_slot_summary(slot, &core, 0, 0, 0, 0, decode_t0_us);
      return;
    }

    // Candidates in order, the next one ahead on core 0's helper (decode_workers.h).
    NewMessageContext new_context = { &dc, mycall_up, slot_id };
    int wasted = 0;
    decode_drive_search(&core, found, decode_helper(), on_new_message, &new_context, &wasted);
  } while (dc.count < DEC_MAX && decode_core_next_pass(&core));

  ESP_LOGD(TAG, "Decoded %d unique messages", dc.count);

  // ---- Auto sync soft RTC from decode timing ----
  int sync_ms = 0;
  {
    float times_s[DEC_MAX];
    for (int i = 0; i < dc.count; ++i) times_s[i] = dc.dec[i].time_s;
    // The station's channel in FT8 steps the clock; one source, so two modes cannot step it twice a slot. Listening
    // to FT4 alone, decodes do not step it: decode_sync's slot snapping is FT8's 15 s (docs/architecture/time.md).
    const bool steers = slot->station && rx_mode_of(slot->mode) == RxMode::FT8;
    const int delta_ms = steers ? decode_sync_step_ms(times_s, dc.count, slot->capture_clean ? 1 : 0) : 0;
    if (steers && decode_sync_phase_good(times_s, dc.count, slot->capture_clean ? 1 : 0)) {
      s_phase_good_uptime_s = (int32_t)(esp_timer_get_time() / 1000000);
    }
    if (delta_ms != 0) {
      rtc_apply_decode_sync(delta_ms);
      sync_ms = delta_ms;
    }
  }

  // ---- Hand the slot to the main loop (decode_pipeline_apply()) ----
  publish_slot_result(slot, dc);

  // ---- heap instrumentation (exit) ----
  {
    size_t heap_exit = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t heap_exit_largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    UBaseType_t stack_hw_exit = uxTaskGetStackHighWaterMark(NULL);
    ESP_LOGD(TAG, "DECODE_HEAP EXIT: free=%u largest=%u alltime_min=%u stack_hw=%u (delta_free=%d)",
             (unsigned)heap_exit, (unsigned)heap_exit_largest,
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
             (unsigned)stack_hw_exit,
             (int)heap_exit - (int)heap_entry);
  }

  int tome = 0;
  for (int i = 0; i < dc.count; ++i) if (dc.dec[i].is_to_me) tome++;

  // Publish, then mark this slot's decode applied, then clear the in-progress
  // flag, in that order. The TX trigger on core 0 reads in_progress and the
  // marker, then decode_pipeline_result_pending(): once it sees the marker, the
  // slot's result is already waiting for decode_pipeline_apply(), and the
  // trigger holds until the main loop has applied it.
  mark_station_slot_done(slot);
  // After the mark, as on the path above: a console line is milliseconds at 115200, and the TX trigger
  // waits on the mark. dec still stops where the slot's work did, since nothing between costs time.
  log_slot_summary(slot, &core, num_candidates, dc.count, tome, sync_ms, decode_t0_us);
}

// ---- The heard ring: every decode since boot (heard_ring.h; docs/architecture/memory.md). Static in
// PSRAM, its one owner the main loop, which adds each decode as it goes to the sidekick and answers every
// read of it, so it takes no lock. 65,536 records of 64 bytes, about 9 h of a busy FT8 band. ----
static constexpr size_t kHeardRecords = 65536;
static constexpr size_t kHeardCalls = 16384;
static DECODE_PSRAM_BSS HeardRecord s_heard_records[kHeardRecords];
static DECODE_PSRAM_BSS HeardCallSlot s_heard_calls[kHeardCalls];
static DECODE_PSRAM_BSS uint16_t s_heard_scratch[kHeardRecords];

// A slot index the ring may keep: 0 for one counted on an unset clock, or before it was set, by the rule DECODE
// is sent with (porta_proto_dated_slot_idx()), or a restart before the browser set the clock reads as 1970.
static uint32_t heard_dated_slot(int64_t slot_idx, uint8_t slot_len_ds) {
  const uint32_t epoch = rtc_is_set() ? (uint32_t)(rtc_now_ms() / 1000) : 0;
  return porta_proto_dated_slot_idx(epoch, slot_idx, slot_len_ds);
}

static HeardRing* heard_ring() {
  static HeardRing ring{};
  static bool ready = false;
  if (!ready) {
    ready = heard_ring_init(&ring, {s_heard_records, kHeardRecords, s_heard_calls, kHeardCalls, s_heard_scratch});
    if (!ready) ESP_LOGE(TAG, "heard ring: buffers refused");
  }
  return &ring;
}

const HeardRing* decode_pipeline_heard(void) { return heard_ring(); }

void decode_pipeline_heard_tx(const char* text, int64_t slot_idx, uint8_t slot_len_ds, uint32_t dial_hz,
                              int offset_hz, uint8_t outcome) {
  HeardDecode h{};
  h.text = text;
  h.sender = "";
  h.slot_idx = heard_dated_slot(slot_idx, slot_len_ds);
  h.dial_hz = dial_hz;
  h.offset_hz = (uint16_t)(offset_hz < 0 ? 0 : (offset_hz > 65535 ? 65535 : offset_hz));
  h.slot_len_ds = slot_len_ds;
  h.tx = (uint8_t)(kHeardTx | (outcome & (kHeardTxStopped | kHeardTxNotKeyed)));
  heard_ring_add(heard_ring(), h);
}

// One channel's slot, on the main loop.
static void apply_slot_result(DecodeSlotResult& r) {
  const int64_t wait_ms = (esp_timer_get_time() - r.published_us) / 1000;
  if (wait_ms >= kLateApplyMs) {
    char buf[64];
    snprintf(buf, sizeof(buf), "DECODE slot %lld applied %lld ms late", (long long)r.slot_idx,
             (long long)wait_ms);
    ESP_LOGW(TAG, "%s", buf);
    debug_log_line(buf);
  }

  // ---- Heard grids and the recently-worked flag, both the main loop's tables ----
  const int64_t now_ms = rtc_now_ms();
  const int64_t uptime_ms = esp_timer_get_time() / 1000;
  for (int i = 0; i < r.count; ++i) {
    DecodeMsg* d = &r.dec[i];
    heard_grid_note(d->field2, d->field3, r.standard[i], uptime_ms);
    char dxnorm[DEC_FIELD_MAX];
    dec_normalize_call(d->field2, dxnorm, DEC_FIELD_MAX);
    // Recently worked in this channel's band and mode (adif_logger_dedupe_key()).
    d->is_recent_qso = (dxnorm[0] != '\0') &&
                       adif_logger_dedupe_is_duplicate(
                           &s_adif_logger_dedupe,
                           adif_logger_dedupe_key(std::string(dxnorm),
                                                  adif_band_for_hz(dial_history_at(now_ms) + (uint32_t)r.dial_offset_hz),
                                                  r.mode->name),
                           now_ms);
  }

  // ---- Sort in-place: to_me, fresh CQ, other fresh, recent QSOs ----
  // After the loop above: r.standard[] follows the unsorted order.
  qsort(r.dec, r.count, sizeof(DecodeMsg), dec_sort_cmp);

  // ---- Autoseq: build small to_me vector at boundary (only to_me entries) ----
  // Each decode addressed to us goes to autoseq on its channel, the dial it was heard on and its mode, while
  // the station listens to that channel (docs/architecture/autoseq.md, The queue): not while the radio is off
  // the station's dial. Not while transmitting, as ever.
  const RxMode rx_mode = rx_mode_of(r.mode);
  const RxChannel rx_channel{dial_history_at(now_ms) + (uint32_t)r.dial_offset_hz, rx_mode};
  const bool listened = s_channel_listened ? s_channel_listened(rx_channel) : true;
  if (listened && !decode_tx_state_get_was_txing()) {
    std::vector<UiRxLine> to_me_auto;
    for (int i = 0; i < r.count; ++i) {
      if (!r.dec[i].is_to_me) break;  // sorted, so once we pass to_me we're done
      // A recently worked call is not dropped here: autoseq refuses it a new
      // QSO itself (decode_pipeline_recently_logged), and a QSO still in the
      // queue needs the station's closing 73 -- which arrives after our RR73
      // has already logged it.
      UiRxLine rx;
      rx.text = r.dec[i].text;
      rx.field1 = r.dec[i].field1;
      rx.field2 = r.dec[i].field2;
      rx.field3 = r.dec[i].field3;
      rx.snr = r.dec[i].snr;
      rx.offset_hz = r.dec[i].offset_hz;
      rx.slot_id = r.dec[i].slot_id;
      rx.is_cq = r.dec[i].is_cq;
      rx.is_to_me = true;
      rx.channel = rx_channel;
      to_me_auto.push_back(std::move(rx));
    }

    if (!to_me_auto.empty()) {
      autoseq_on_decodes(to_me_auto);
    }

    arm_from_autoseq();
  }

  // ---- Hand the sorted list to the sidekick link ----
  if (r.count > 0) {
    // Each decode carries the slot its audio was recorded in, and the dial frequency
    // at the middle of its own signal (Port A v2). A signal only decodes if
    // most of it was received on one frequency, so when the operator retunes
    // partway through the slot, this labels each decode with the frequency
    // it was actually heard on, and none has to be dropped. time_s counts
    // from the start of the recording, which begins on the slot boundary.
    const int64_t emit_slot_idx = r.slot_idx;
    const int64_t emit_slot_ms = r.mode->slot_time_ms;
    const int64_t half_signal_ms =
        (int64_t)(r.mode->total_symbols * r.mode->symbol_period * 500.0f);
    HeardRing* heard = heard_ring();
    int64_t heard_us = 0;
    for (int i = 0; i < r.count; ++i) {
      const RxDecodeEntry& e = r.dec[i];
      uint32_t decode_id = remember_decode_for_reply(e, rx_channel);
      const int64_t mid_ms =
          emit_slot_idx * emit_slot_ms + (int64_t)(e.time_s * 1000.0f) + half_signal_ms;
      const uint32_t dial_hz = dial_history_at(mid_ms) + (uint32_t)r.dial_offset_hz;
      porta_emit_decode(decode_id, e.text, e.snr, e.offset_hz, e.time_s,
                        e.is_cq, e.is_to_me, e.is_recent_qso,
                        (uint32_t)emit_slot_idx, (uint8_t)(emit_slot_ms / 100),
                        dial_hz,
                        s_worked_fn ? s_worked_fn(e.field2) : 0);
      // What the sidekick was sent, kept (docs/architecture/decode.md, The heard ring): DT and SNR as porta_emit_decode() puts them on DECODE.
      const int64_t t0 = esp_timer_get_time();
      HeardDecode h{};
      h.text = e.text;
      h.sender = e.field2;
      h.slot_idx = heard_dated_slot(emit_slot_idx, (uint8_t)(emit_slot_ms / 100));
      h.dial_hz = dial_hz;
      h.offset_hz = (uint16_t)(e.offset_hz < 0 ? 0 : (e.offset_hz > 65535 ? 65535 : e.offset_hz));
      const long centis = (long)(e.time_s * 100.0f);
      h.dt_centis = (int16_t)(centis < -32768 ? -32768 : (centis > 32767 ? 32767 : centis));
      h.snr = (int8_t)(e.snr < -128 ? -128 : (e.snr > 127 ? 127 : e.snr));
      h.slot_len_ds = (uint8_t)(emit_slot_ms / 100);
      h.is_cq = e.is_cq;
      heard_ring_add(heard, h);
      heard_us += esp_timer_get_time() - t0;
    }
    // The ring's cost on the main loop, on the console beside SLOT and BDRY (docs/architecture/decode.md,
    // Slot lines); not a Port A log, which would take the sidekick's ring from decodes.
    ESP_LOGI(TAG, "HEARD%s %lld n%d us%lld", rx_mode_of(r.mode) == RxMode::FT4 ? "/FT4" : "", (long long)emit_slot_idx,
             r.count, (long long)heard_us);
  } else {
    ESP_LOGD(TAG, "No messages decoded; keeping RX list");
  }
}

void decode_pipeline_apply(void) {
  // The main loop's copy, one for every channel; too big for its stack.
  static DECODE_PSRAM_BSS DecodeSlotResult result;
  for (int c = 0; c < RX_MAX_CHANNELS; ++c) {
    if (take_slot_result(c, &result)) apply_slot_result(result);
  }
}
