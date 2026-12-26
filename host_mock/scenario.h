#pragma once

#include "decode_types.h"
#include "json_parser.h"
#include "porta_proto.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

// One logged QSO, from the ADIF callback. The live server turns these into
// /api/log/entries rows.
struct SimLogEntry {
    std::string time_on;
    std::string call;
    std::string grid;
    int rst_sent = 0;
    int rst_rcvd = 0;
    std::string station_call;
    std::string my_grid;
};

// The period stepper host_test and sim_station share. One scenario at a time:
// the ADIF callback is a process-wide hook.
struct Scenario {
    TestData data;
    int period = 0;
    int my_tx_parity = 0;
    bool check_expect = true;
    bool wall_slots = false;    // live: stamp si from the wall clock
    uint32_t dial_hz = 14074000;
    uint32_t next_seq = 1;
    uint32_t next_decode_id = 1;
    uint32_t epoch_secs = 0;
    uint32_t slot_idx = 0;
    uint8_t last_parity = 0;
    uint16_t last_offset = 0;
    bool hud_active = false;
    std::string hud_text;
    uint16_t hud_hz = 0;
    RxChannel hud_channel;  // the channel of what is on the air, as the main board's TX HUD names it
    std::string station_call;
    std::string station_grid;
    std::string period_log;
    std::vector<std::string> events;   // JSON objects, no leading comma
    std::map<uint32_t, UiRxLine> decodes;
    std::vector<uint16_t> last_ids;
    std::vector<SimLogEntry> log;
    int failures = 0;
    // Each decode as it is emitted, with its sender (field2): the live server keeps a heard ring of them, as
    // the main board does, and answers the decode's id, its record's seq there, so a heard row names a decode a
    // reply can name (decode_pipeline's find_decode_for_reply()). Unset in host_test, which counts its own.
    std::function<uint32_t(const porta_decode_event_t&, const std::string& sender)> decode_id_of;
    // Each transmission as it goes out, sent whole: the live server keeps it in the ring too, as the main board does.
    std::function<void(const std::string& text, uint32_t slot_idx, uint16_t offset_hz)> on_tx;
};

void scenario_begin(Scenario& s, const TestData& data);

// One JSON period. False when the script is finished.
bool scenario_step(Scenario& s);

// A period with nothing scripted: the queue sends what it has, so a CQ called
// after the script still goes out and counts its tries.
bool scenario_idle_step(Scenario& s);

// Slot state plus the active queue, and an IDLE row for any entry that left.
// The live server calls this about once a second so the page's queue does
// not go stale between periods.
void scenario_emit_status(Scenario& s);

// Repeat the active TX HUD. The page hides it after three seconds of silence.
void scenario_emit_hud(Scenario& s);
void scenario_clear_hud(Scenario& s);
// Tune's carrier on `channel`, as the main board's TX HUD shows it ("TUNE"), until scenario_clear_hud().
void scenario_tune_hud(Scenario& s, RxChannel channel);

void scenario_emit_usb(Scenario& s, bool present);
// Band activity (ACTIVITY) for the FT8 blocks that ended in (from_ms, now_ms], wall-clock ms: a
// made-up band of one to seven stations that wake at 0.5 s and go quiet once their signals end, so
// the slot bar's strip and count draw.
// A slot's made-up decodes on a channel the script does not play on (scenario.cpp).
void scenario_emit_band_filler(Scenario& s, uint32_t dial_hz, uint32_t wall_slot);
void scenario_emit_activity(Scenario& s, int64_t from_ms, int64_t now_ms, int channel = 0, int mode = 0);

// One SWR sweep event row (the same JSON the sidekick serves; docs/architecture/radio.md, The SWR sweep).
void scenario_emit_sweep(Scenario& s, uint8_t kind, uint8_t range_index, uint32_t freq_hz, int swr_c,
                         uint8_t reason);

// Call CQ on the slot it can still key (autoseq_cq_parity()), with the
// station default's tries. False if a CQ is already queued.
bool scenario_call_cq(Scenario& s);
bool scenario_set_entry_tries(Scenario& s, uint16_t entry_id, int tries);
bool scenario_set_cq_parity(Scenario& s, uint16_t entry_id, int parity);
void scenario_set_station(Scenario& s, const std::string& call, const std::string& grid);
void scenario_set_cq_modifier(Scenario& s, const std::string& modifier);
void scenario_set_tries(Scenario& s, int tries);
void scenario_set_cq_tries(Scenario& s, int tries);
// A tap on decode `decode_id`: nullptr when queued, else why not, in the main board's words (porta_host.cpp,
// apply_reply_touch()): an unknown decode, a live QSO with that station, or a full queue.
const char* scenario_reply(Scenario& s, uint32_t decode_id);
bool scenario_cancel_entry(Scenario& s, uint16_t entry_id);
void scenario_cancel_tx(Scenario& s);
