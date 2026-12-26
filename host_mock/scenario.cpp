#include "scenario.h"

#include "autoseq.h"
#include "heard_grid.h"
#include "host_mocks.h"
#include "porta_proto.h"
#include "queue_event.h"

#include <cstdio>
#include <cstring>
#include <ctime>

static Scenario* s_current = nullptr;

static const uint32_t kEpochBase = 1700000000u;
static const uint32_t kDialHz = 14074000u;

static void push_raw(Scenario& s, const char* row)
{
    if (row && row[0]) {
        s.events.emplace_back(row);
        s.next_seq++;
    }
}

static void stamp(Scenario& s)
{
    if (s.wall_slots) {
        const uint32_t now = (uint32_t)time(nullptr);
        s.epoch_secs = now;
        s.slot_idx = now / 15u;
    }
}

static void emit_log_row(Scenario& s, const char* text)
{
    char row[1024];
    const size_t n = porta_event_json_log(row, sizeof(row), s.next_seq, s.epoch_secs, text);
    if (n > 0) {
        push_raw(s, row);
    }
}

static void emit_hud_row(Scenario& s, bool active)
{
    porta_tx_hud_event_t hud;
    memset(&hud, 0, sizeof(hud));
    hud.epoch_secs = s.epoch_secs;
    hud.active = active;
    hud.power_dw = -1;
    hud.swr_c = -1;
    hud.battery_pct = -1;
    hud.offset_hz = s.hud_hz;
    hud.mode = s.hud_channel.mode == RxMode::FT4 ? PORTA_QUEUE_MODE_FT4 : PORTA_QUEUE_MODE_FT8;
    hud.dial_hz = active ? s.hud_channel.dial_hz : 0;
    snprintf(hud.text, sizeof(hud.text), "%s", s.hud_text.c_str());
    char row[1024];
    const size_t n = porta_event_json_tx_hud(row, sizeof(row), s.next_seq, &hud);
    if (n > 0) {
        push_raw(s, row);
    }
}

static void emit_decode(Scenario& s, const UiRxLine& rx)
{
    porta_decode_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.epoch_secs = s.epoch_secs;
    snprintf(ev.text, sizeof(ev.text), "%s", rx.text.c_str());
    ev.snr = (int8_t)(rx.snr < -128 ? -128 : (rx.snr > 127 ? 127 : rx.snr));
    ev.offset_hz = (uint16_t)(rx.offset_hz < 0 ? 0 : (rx.offset_hz > 65535 ? 65535 : rx.offset_hz));
    ev.is_cq = rx.is_cq;
    ev.is_to_me = rx.is_to_me;
    ev.is_recent_qso = rx.is_recent_qso;
    ev.slot_idx = s.slot_idx;
    ev.slot_len_ds = 150;
    ev.dial_hz = s.dial_hz ? s.dial_hz : kDialHz;
    // What the log knows of the sender, as the main board's qso_log_store_worked() says it: every QSO the scenario
    // logs is today's, on its one band, so a sender in the log is a dupe.
    for (const SimLogEntry& q : s.log) {
        if (!rx.field2.empty() && q.call == rx.field2) ev.worked = PORTA_WORKED_DUPE | PORTA_WORKED_BAND | PORTA_WORKED_EVER;
    }
    ev.decode_id = s.decode_id_of ? s.decode_id_of(ev, rx.field2) : s.next_decode_id++;
    char row[1024];
    const size_t n = porta_event_json_decode(row, sizeof(row), s.next_seq, &ev);
    if (n > 0) {
        push_raw(s, row);
    }
    s.decodes[ev.decode_id] = rx;
}

// A made-up band on a channel the script does not play on: a few stations calling CQ each slot, so a second band
// has decodes to show. Not kept for a reply: the script's QSOs are on its own channel.
static const uint32_t kFillerDecodeIdBase = 0x40000000u;

void scenario_emit_band_filler(Scenario& s, uint32_t dial_hz, uint32_t wall_slot)
{
    static const char* calls[] = {"K1ABC FN42", "W7XYZ CN87", "VE3QRP FN03", "JA1NUT PM95", "DL2KQ JO31", "G4FON IO91",
                                  "N5TXM EM12", "KH6OO BL11", "ZL2IFB RF80", "EA8TL IL18", "PY2XYZ GG66", "VK3ABP QF22"};
    const unsigned band = dial_hz / 1000000u;
    const int n = 3 + (int)((wall_slot + band) % 4);
    for (int k = 0; k < n; ++k) {
        porta_decode_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.epoch_secs = s.epoch_secs;
        // Numbered apart from the script's decodes, whose ids the live server takes from its heard ring.
        ev.decode_id = kFillerDecodeIdBase + s.next_decode_id++;
        snprintf(ev.text, sizeof(ev.text), "CQ %s", calls[(wall_slot * 5u + (unsigned)k * 7u + band) % 12u]);
        ev.snr = (int8_t)(-18 + (int)((wall_slot + (unsigned)k * 5u) % 24));
        ev.offset_hz = (uint16_t)(400 + ((wall_slot * 131u + (unsigned)k * 397u) % 2300u));
        ev.is_cq = true;
        ev.slot_idx = s.slot_idx;
        ev.slot_len_ds = 150;
        ev.dial_hz = dial_hz;
        char row[1024];
        if (porta_event_json_decode(row, sizeof(row), s.next_seq, &ev) > 0) {
            push_raw(s, row);
        }
    }
}

static std::string time_on_for(int period)
{
    const int secs = period * 15;
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", (secs / 3600) % 24, (secs % 3600) / 60);
    return buf;
}

static bool on_adif(const std::string& dxcall, const std::string& dxgrid,
                    int rst_sent, int rst_rcvd, RxChannel)
{
    if (!s_current) {
        return true;
    }
    char buf[160];
    snprintf(buf, sizeof(buf), "%s %s rst_sent=%+d rst_rcvd=%+d",
             dxcall.c_str(), dxgrid.c_str(), rst_sent, rst_rcvd);
    printf(">>> ADIF log: %s\n", buf);
    if (!s_current->period_log.empty()) {
        s_current->period_log += " | ";
    }
    s_current->period_log += buf;

    SimLogEntry row;
    row.time_on = time_on_for(s_current->period);
    row.call = dxcall;
    row.grid = dxgrid;
    row.rst_sent = rst_sent;
    row.rst_rcvd = rst_rcvd;
    row.station_call = s_current->station_call;
    row.my_grid = s_current->station_grid;
    s_current->log.push_back(row);
    emit_log_row(*s_current, buf);
    return true;
}

// As decode_pipeline_heard_grid() on the board, on the scenario's clock.
static bool on_heard_grid(const std::string& dxcall_norm, std::string* grid_out)
{
    return heard_grid_lookup(dxcall_norm.c_str(), mock_clock_get(), grid_out);
}

// The station's FT8 channel, the one a scenario's decodes are heard on and its CQ is called on.
static RxChannel scenario_channel(const Scenario& s)
{
    return RxChannel{s.dial_hz ? s.dial_hz : kDialHz, RxMode::FT8};
}

static void apply_period_slot(const Scenario& s, UiRxLine& rx, int slot_parity)
{
    if (rx.slot_id == 0 && slot_parity != 0) {
        rx.slot_id = slot_parity;
    }
    rx.channel = scenario_channel(s);
}

static void fail_period(Scenario& s, const char* what, const std::string& expect,
                        const std::string& got)
{
    fprintf(stderr, "period %d %s: expected [%s] got [%s]\n",
            s.period, what, expect.c_str(), got.c_str());
    s.failures++;
}

void scenario_begin(Scenario& s, const TestData& data)
{
    s = Scenario();
    s.data = data;
    s.my_tx_parity = data.config.tx_on_even ? 0 : 1;
    s.station_call = data.config.my_callsign;
    s.station_grid = data.config.my_grid;
    s.dial_hz = kDialHz;
    s_current = &s;

    autoseq_init();
    heard_grid_clear();
    autoseq_set_station(s.station_call, s.station_grid);
    autoseq_set_adif_callback(on_adif);
    autoseq_set_heard_grid_callback(on_heard_grid);
    autoseq_set_tries(data.config.tries);
    autoseq_set_cq_tries(data.config.cq_tries > 0 ? data.config.cq_tries : data.config.tries);
    autoseq_set_skip_tx1(data.config.skip_tx1);

    autoseq_set_cq_modifier(data.config.cq_mod);

    printf("Station: %s / %s\n", s.station_call.c_str(), s.station_grid.c_str());
    printf("TX_ON_EVEN: %s\n", data.config.tx_on_even ? "true" : "false");
    if (!data.config.cq_mod.empty()) {
        printf("CQ_MOD: %s\n", data.config.cq_mod.c_str());
    }
    printf("Periods: %d\n\n", (int)data.periods.size());
}

void scenario_emit_status(Scenario& s)
{
    stamp(s);
    porta_slot_state_event_t slot;
    memset(&slot, 0, sizeof(slot));
    slot.epoch_secs = s.epoch_secs;
    slot.slot_parity = s.last_parity;
    slot.resolved_offset_hz = s.last_offset;
    char row[1024];
    size_t n = porta_event_json_slot(row, sizeof(row), s.next_seq, &slot);
    if (n > 0) {
        push_raw(s, row);
    }

    std::vector<QsoContext> ctxs;
    autoseq_get_active_contexts(ctxs);
    std::vector<uint16_t> ids;
    for (const QsoContext& ctx : ctxs) {
        if (ctx.state == AutoseqState::IDLE || ctx.entry_id == 0) {
            continue;
        }
        ids.push_back(ctx.entry_id);
        porta_queue_entry_event_t q = queue_entry_event(ctx);
        q.epoch_secs = s.epoch_secs;
        n = porta_event_json_queue(row, sizeof(row), s.next_seq, &q);
        if (n > 0) {
            push_raw(s, row);
        }
    }
    for (uint16_t id : s.last_ids) {
        bool still = false;
        for (uint16_t cur : ids) {
            if (cur == id) {
                still = true;
                break;
            }
        }
        if (still) {
            continue;
        }
        porta_queue_entry_event_t q = queue_entry_gone_event(id);
        q.epoch_secs = s.epoch_secs;
        n = porta_event_json_queue(row, sizeof(row), s.next_seq, &q);
        if (n > 0) {
            push_raw(s, row);
        }
    }
    s.last_ids = ids;
}

void scenario_emit_hud(Scenario& s)
{
    if (!s.hud_active) {
        return;
    }
    stamp(s);
    emit_hud_row(s, true);
}

void scenario_tune_hud(Scenario& s, RxChannel channel)
{
    s.hud_text = "TUNE";
    s.hud_hz = 1500;
    s.hud_channel = channel;
    s.hud_active = true;
    stamp(s);
    emit_hud_row(s, true);
}

void scenario_clear_hud(Scenario& s)
{
    if (!s.hud_active) {
        return;
    }
    stamp(s);
    emit_hud_row(s, false);
    s.hud_active = false;
}

void scenario_emit_usb(Scenario& s, bool present)
{
    stamp(s);
    if (!s.wall_slots && s.epoch_secs == 0) {
        s.epoch_secs = kEpochBase;
    }
    porta_usb_status_event_t usb;
    memset(&usb, 0, sizeof(usb));
    usb.epoch_secs = s.epoch_secs;
    usb.present = present;
    usb.kind = 0;
    usb.vid = 0x0483;
    usb.pid = 0xA34C;
    char row[256];
    const size_t n = porta_event_json_usb(row, sizeof(row), s.next_seq, &usb);
    if (n > 0) {
        push_raw(s, row);
    }
}

bool scenario_call_cq(Scenario& s)
{
    s_current = &s;
    stamp(s);
    // The next period to run is the slot it can still key.
    const bool ok = autoseq_call_cq(scenario_channel(s), autoseq_cq_parity(scenario_channel(s), s.period & 1, true));
    scenario_emit_status(s);
    return ok;
}

bool scenario_set_entry_tries(Scenario& s, uint16_t entry_id, int tries)
{
    s_current = &s;
    const bool ok = autoseq_set_entry_tries(entry_id, tries) == AutoseqTriesResult::Ok;
    stamp(s);
    scenario_emit_status(s);
    return ok;
}

bool scenario_set_cq_parity(Scenario& s, uint16_t entry_id, int parity)
{
    s_current = &s;
    const bool ok = autoseq_set_cq_parity(entry_id, parity) == AutoseqParityResult::Ok;
    stamp(s);
    scenario_emit_status(s);
    return ok;
}

void scenario_set_station(Scenario& s, const std::string& call, const std::string& grid)
{
    s_current = &s;
    s.station_call = call;
    s.station_grid = grid;
    autoseq_set_station(call, grid);
}

void scenario_set_cq_modifier(Scenario& s, const std::string& modifier)
{
    s_current = &s;
    autoseq_set_cq_modifier(modifier);
}

void scenario_set_tries(Scenario& s, int tries)
{
    s_current = &s;
    autoseq_set_tries(tries);
}

void scenario_set_cq_tries(Scenario& s, int tries)
{
    s_current = &s;
    autoseq_set_cq_tries(tries);
}

const char* scenario_reply(Scenario& s, uint32_t decode_id)
{
    s_current = &s;
    auto it = s.decodes.find(decode_id);
    if (it == s.decodes.end()) {
        return "unknown decode";
    }
    const AutoseqTouchResult touch = autoseq_on_touch(it->second);
    stamp(s);
    scenario_emit_status(s);
    if (touch == AutoseqTouchResult::IgnoredInProgress) {
        return "QSO in progress";
    }
    if (touch == AutoseqTouchResult::NoRoom) {
        return "TX queue full";
    }
    return nullptr;
}

bool scenario_cancel_entry(Scenario& s, uint16_t entry_id)
{
    s_current = &s;
    const bool ok = autoseq_drop_by_entry_id(entry_id);
    stamp(s);
    scenario_emit_status(s);
    return ok;
}

void scenario_cancel_tx(Scenario& s)
{
    s_current = &s;
    // The TX is not counted and the entry stays queued, as on the P4.
    autoseq_on_tx_cancelled();
    stamp(s);
    if (s.hud_active) {
        emit_hud_row(s, false);
        s.hud_active = false;
    }
    scenario_emit_status(s);
}

// What the queue sends in period p, as the board would: fetch, transmit,
// tick. Returns the text sent, empty for none.
static std::string period_tx(Scenario& s, int p, int slot_parity, int64_t period_base_ms)
{
    AutoseqTxEntry pending;
    bool has_tx = autoseq_fetch_pending_tx(pending);
    // A period is a slot for the CQ, which waits for its own parity. QSO
    // entries go out in the period that decoded what they answer: each
    // period stands for that decode and the reply slot after it.
    if (has_tx && pending.entry_id == autoseq_cq_entry_id() &&
        (pending.slot_id & 1) != slot_parity) {
        has_tx = false;
    }

    std::string actual_tx;
    if (has_tx) {
        actual_tx = pending.text;
        printf("[Period %d] TX: %s  (slot=%d offset=%dHz)\n",
               p, pending.text.c_str(), pending.slot_id, pending.offset_hz);
        autoseq_on_tx_starting();
        autoseq_mark_sent(p);
        const int ms_to_boundary = 15000 - (int)(mock_clock_get() - period_base_ms);
        autoseq_tick(p, slot_parity, ms_to_boundary);
        s.hud_text = pending.text;
        s.hud_hz = (uint16_t)(pending.offset_hz < 0 ? 0 : pending.offset_hz);
        s.hud_channel = pending.channel;
        s.hud_active = true;
        s.last_offset = s.hud_hz;
        emit_hud_row(s, true);
        if (s.on_tx) s.on_tx(pending.text, s.slot_idx, s.hud_hz);
    } else {
        printf("[Period %d] (no TX)\n", p);
        s.last_offset = 0;
    }

    return actual_tx;
}

bool scenario_idle_step(Scenario& s)
{
    s_current = &s;
    if (s.wall_slots) {
        stamp(s);
    } else {
        s.epoch_secs = kEpochBase + (uint32_t)s.period * 15u;
        s.slot_idx = (uint32_t)s.period + 1u;
    }
    if (s.hud_active) {
        emit_hud_row(s, false);
        s.hud_active = false;
    }
    const int p = s.period;
    const int slot_parity = p & 1;
    const int64_t period_base_ms = (int64_t)p * 15000;
    mock_clock_set(period_base_ms);
    period_tx(s, p, slot_parity, period_base_ms);
    s.last_parity = (uint8_t)slot_parity;
    scenario_emit_status(s);
    s.period++;
    return true;
}

bool scenario_step(Scenario& s)
{
    if (s.period >= (int)s.data.periods.size()) {
        return false;
    }
    s_current = &s;
    s.period_log.clear();

    if (s.wall_slots) {
        stamp(s);
    } else {
        s.epoch_secs = kEpochBase + (uint32_t)s.period * 15u;
        s.slot_idx = (uint32_t)s.period + 1u;
    }

    if (s.hud_active) {
        emit_hud_row(s, false);
        s.hud_active = false;
    }

    const int p = s.period;
    const int slot_parity = p & 1;
    const int64_t period_base_ms = (int64_t)p * 15000;
    mock_clock_set(period_base_ms);
    printf("\n========== Period %d ==========\n", p);

    TestPeriod& tp = s.data.periods[p];
    if (tp.has_cq_call) {
        const int parity = tp.cq_call.parity >= 0 ? tp.cq_call.parity : s.my_tx_parity;
        const bool ok = autoseq_call_cq(scenario_channel(s), parity);
        if (ok && tp.cq_call.tries > 0) {
            autoseq_set_entry_tries(autoseq_cq_entry_id(), tp.cq_call.tries);
        }
        printf("[Period %d @ %.1fs] Call CQ: parity %d, %d tries (queued=%d)\n",
               p, tp.cq_call.time_offset, parity, tp.cq_call.tries, ok ? 1 : 0);
    }
    if (tp.has_cq_drop) {
        const bool ok = autoseq_drop_by_entry_id(autoseq_cq_entry_id());
        printf("[Period %d @ %.1fs] Drop CQ (dropped=%d)\n", p, tp.cq_drop.time_offset, ok ? 1 : 0);
    }

    std::vector<UiRxLine> to_me;
    for (const UiRxLine& src : tp.messages) {
        UiRxLine rx = src;
        apply_period_slot(s, rx, slot_parity);
        printf("[Period %d] RX: %s %s %s  snr=%d slot=%d\n",
               p, rx.field1.c_str(), rx.field2.c_str(), rx.field3.c_str(),
               rx.snr, rx.slot_id);
        emit_decode(s, rx);
        heard_grid_note(rx.field2.c_str(), rx.field3.c_str(), true, mock_clock_get());
        if (rx.is_to_me) {
            to_me.push_back(rx);
        }
    }
    if (!to_me.empty()) {
        autoseq_on_decodes(to_me);
    }

    if (tp.has_touch_event) {
        const int idx = tp.touch_event.message_index;
        if (idx >= 0 && idx < (int)tp.messages.size()) {
            UiRxLine rx = tp.messages[idx];
            apply_period_slot(s, rx, slot_parity);
            printf("[Period %d @ %.1fs] Touch: message %d (%s)\n",
                   p, tp.touch_event.time_offset, idx, rx.text.c_str());
            autoseq_on_touch(rx);
        }
    }

    const std::string actual_tx = period_tx(s, p, slot_parity, period_base_ms);

    s.last_parity = (uint8_t)slot_parity;
    scenario_emit_status(s);

    std::vector<std::string> states;
    autoseq_get_qso_states(states);
    if (!states.empty()) {
        printf("[Period %d] Queue (%d):", p, (int)states.size());
        for (const auto& st : states) {
            printf("  [%s]", st.c_str());
        }
        printf("\n");
    }

    if (s.check_expect) {
        if (!tp.has_expect_tx) {
            fprintf(stderr, "period %d: missing expect.tx\n", p);
            s.failures++;
        } else if (tp.expect_tx != actual_tx) {
            fail_period(s, "TX", tp.expect_tx, actual_tx);
        }
        const std::string expect_log = tp.has_expect_log ? tp.expect_log : "";
        if (expect_log != s.period_log) {
            fail_period(s, "log", expect_log, s.period_log);
        }
    }

    s.period++;
    return true;
}

void scenario_emit_sweep(Scenario& s, uint8_t kind, uint8_t range_index, uint32_t freq_hz, int swr_c,
                         uint8_t reason)
{
    stamp(s);
    if (!s.wall_slots && s.epoch_secs == 0) {
        s.epoch_secs = kEpochBase;
    }
    porta_sweep_event_t e;
    memset(&e, 0, sizeof(e));
    e.epoch_secs = s.epoch_secs;
    e.kind = kind;
    e.range_index = range_index;
    e.freq_hz = freq_hz;
    e.swr_c = (int16_t)swr_c;
    e.reason = reason;
    char row[160];
    const size_t n = porta_event_json_sweep(row, sizeof(row), s.next_seq, &e);
    if (n > 0) {
        push_raw(s, row);
    }
}

void scenario_emit_activity(Scenario& s, int64_t from_ms, int64_t now_ms, int channel, int mode)
{
    // Each channel listened to sends its own (decode.md, Band activity), a different made-up band each.
    const int64_t slot_ms = mode == 1 ? 7500 : 15000, block_ms = 160;
    porta_activity_event_t a;
    memset(&a, 0, sizeof(a));
    a.channel = (uint8_t)channel;
    a.mode = (uint8_t)mode;
    a.block_ms = (uint8_t)block_ms;
    a.lo_hz = 200;
    a.hi_hz = 2900;
    auto flush = [&]() {
        if (a.n == 0) {
            return;
        }
        a.epoch_secs = (uint32_t)(now_ms / 1000);
        char row[1024];
        if (porta_event_json_activity(row, sizeof(row), s.next_seq, &a) > 0) {
            push_raw(s, row);
        }
        a.n = 0;
    };
    for (int64_t end = (from_ms / block_ms + 1) * block_ms; end <= now_ms; end += block_ms) {
        const uint32_t slot = (uint32_t)(end / slot_ms);
        const int pos = (int)(((end % slot_ms) - block_ms / 2) / block_ms);
        if (pos < 0) {
            continue;
        }
        if (a.n > 0 && (slot != a.slot_idx || pos != a.first + a.n || a.n == 7)) {
            flush();
        }
        if (a.n == 0) {
            a.slot_idx = slot;
            a.first = (uint8_t)pos;
        }
        // A made-up band: quieter and busier slots in turn, stations at cells that move each slot.
        // Under the page's CLOCK_CUE_MIN_SIGNALS (8), since the script decodes only a few a slot
        // and more heard than that would read as a clock off.
        const double t = pos * block_ms / 1000.0;
        const bool on = t >= 0.5 && t <= (mode == 1 ? 5.5 : 13.2);
        const int stations = (int)((slot + (uint32_t)channel * 3u) % 4) * 2 + 1;
        uint8_t* mask = a.mask[a.n];
        memset(mask, 0, PORTA_ACTIVITY_MASK_BYTES);
        if (on) {
            for (int k = 0; k < stations; ++k) {
                const int cell = (int)((slot * 37u + (uint32_t)k * 53u + (uint32_t)channel * 29u) % PORTA_ACTIVITY_CELLS);
                mask[cell / 8] |= (uint8_t)(1u << (cell % 8));
                if (k % 3 == 0 && cell + 1 < (int)PORTA_ACTIVITY_CELLS) {
                    mask[(cell + 1) / 8] |= (uint8_t)(1u << ((cell + 1) % 8));  // a loud one spreads
                }
            }
        }
        a.level[a.n++] = (uint8_t)(on ? stations : 0);
    }
    flush();
}
