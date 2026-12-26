/*
 * sim_station — live scenario server.
 *
 * Plays a host_mock JSON scenario on a slot clock and serves the Operate
 * and Log routes the web app already polls. USB, CAT, and audio are not
 * simulated: cat_ready and audio_rx are simply reported up so the page
 * renders, and one USB-present event names a QMX.
 *
 *   ./sim_station [--scale N] [--port N] scenario.json
 *
 * --scale divides the 15 s period. 1 is real time. The page's own clock
 * is not replaced: slot indexes come from the wall clock. At --scale 1 a
 * period starts on the wall clock's 15 s grid, so a period is that slot.
 */

#include "scenario.h"
#include "qmx_menu_write.h"
#include "radio_control.h"
#include "sim_listen.h"

#include "autoseq.h"
#include "porta_proto.h"
#include "station.h"
#include "station_file.h"
#include "swr_sweep.h"
#include "heard_ring.h"
#include "hl2_rx_frontend.h"
#include "qmx_iq_channel.h"
#include "rx_placement.h"
#include "station_channel.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

static const char* kToken = "sim-station-token";

static std::map<std::string, std::string> g_cfg;
// The simulated QMX's own RX outside band setting, as shipped: OFF (docs/architecture/radio.md, What a QMX tunes to).
static bool g_qmx_rx_outside = false;

// The simulated QMX's band table: a QMX 60-15m's ranges, as one answered on 2026-12-23.
static const uint32_t kSimQmxEdgeHz[] = {4000000, 6000000, 7500000, 10500000, 14500000, 20000000, 24000000};
static const int kSimQmxBands = 6;

// Whether the simulated QMX tunes to a stream's centre, by the main board's own rule (radio_config_hears()).
static bool sim_qmx_hears(uint32_t center_hz)
{
    radio_config_t c = {};
    c.band_count = kSimQmxBands;
    for (int i = 0; i < kSimQmxBands; ++i) {
        c.bands[i].min_hz = kSimQmxEdgeHz[i];
        c.bands[i].max_hz = kSimQmxEdgeHz[i + 1];
    }
    c.rx_outside_bands = g_qmx_rx_outside ? 1 : 0;
    const uint32_t dial_hz = center_hz + 12000;  // kQmxIqLoBelowDialHz
    return radio_config_hears(&c, dial_hz, station_band_of_khz(dial_hz / 1000.0) >= 0);
}
static std::string g_log_file;
// Fields set on a QSO by PATCH /api/log/entries, by its ID (its place in the log, from 1), as the QSO
// store's patch keeps them: the newest value of each field wins.
static std::map<uint32_t, std::map<std::string, std::string>> g_log_marks;
static Scenario g_scenario;

static std::string json_escape(const std::string& in)
{
    std::string out;
    for (unsigned char c : in) {
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back((char)c);
        } else if (c < 0x20 || c == 0x7F) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out.push_back((char)c);
        }
    }
    return out;
}

static void seed_config(const TestData& td)
{
    g_cfg["call"] = td.config.my_callsign;
    g_cfg["grid"] = td.config.my_grid;
    g_cfg["cq_mod"] = td.config.cq_mod;
    g_cfg["tries"] = std::to_string(td.config.tries);
    g_cfg["cq_tries"] = std::to_string(td.config.cq_tries > 0 ? td.config.cq_tries : td.config.tries);
    g_cfg["comment1"] = "micro-FT8 / /Radio";  // a new station's (poe_p4/main/porta_host.cpp)
    g_cfg["offset"] = "1500";
    g_cfg["offset_src"] = "0";
    g_cfg["amp"] = "0";
    g_cfg["tx_min_delay_ms"] = "50";
    g_cfg["amp_swr_guard"] = "0";
    g_cfg["amp_ptt"] = "0";
    g_cfg["amp_prime_on_band_change"] = "0";
    g_cfg["channels"] = "FT8@14074";  // the scenario's one channel (scenario.h, dial_hz)
    g_cfg["active_bands"] = "40 30 20 17 15 12 10";
    g_cfg["act_refs"] = "";
    g_cfg["qrz_key"] = "";
    g_cfg["radio_id"] = "qmx:0123-ABCD";  // the section in use, as the main board names it
    g_cfg["qrz_book"] = "";
    g_cfg["qrz_live"] = "";
    g_cfg["dist_unit"] = "km";
    g_cfg["show_bearing"] = "0";
    g_cfg["queue_marks"] = "1";
    g_cfg["worked_marks"] = "1";
    g_cfg["heard_marks"] = "1";
    g_cfg["show_sent"] = "1";
    g_cfg["pskr_report"] = "0";
    g_cfg["cat_ready"] = "1";
    g_cfg["audio_rx"] = "1";
    g_cfg["tune"] = "0";
    g_cfg["tune_channel"] = "";  // the channel Tune is on, while it is
    g_cfg["sk_fw_version"] = "sim";
    g_cfg["sk_wifi_mode"] = "sim";
    g_cfg["sk_network_name"] = "simulator";
    g_cfg["sk_ip"] = "127.0.0.1";
    g_cfg["sk_uptime"] = "0";
    g_cfg["sk_crc_errors"] = "0";
    g_cfg["sk_frames_ok"] = "0";
    g_cfg["sk_ring_gaps"] = "0";
    g_cfg["sk_config_retries"] = "0";

    char day[16];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    gmtime_r(&now, &tm);
    snprintf(day, sizeof(day), "%04d%02d%02d.adi", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    g_log_file = day;
}

// The settings the simulated station holds, read by the firmware's own parser.
static StationSettings held_settings()
{
    StationSettings settings;
    station_settings_init(&settings);
    std::string lines;
    for (const auto& kv : g_cfg) {
        lines += kv.first + "=" + kv.second + "\n";
    }
    station_parse(lines, &settings);
    return settings;
}

// Every channel `s` listens to, the radio's band's first (FT8 then FT4), then each other band's in band order: the
// order of station_channels_text(), which is the order the main board plans them in.
static std::vector<RxChannel> listened_channels(const StationSettings& s)
{
    std::vector<RxChannel> out;
    for (const StationChannel& c : s.channels) {
        out.push_back(RxChannel{station_dial_hz(c.khz), c.ft4 ? RxMode::FT4 : RxMode::FT8});
    }
    return out;
}

static bool listens_to(const StationSettings& s, RxChannel c)
{
    for (const RxChannel& h : listened_channels(s)) {
        if (h == c) return true;
    }
    return false;
}

// Tune off: no channel tuned, and the carrier off the TX HUD.
static void tune_off()
{
    const bool was = g_cfg["tune"] == "1";
    g_cfg["tune"] = "0";
    g_cfg["tune_channel"] = "";
    if (was) {
        scenario_clear_hud(g_scenario);
    }
}

// The channel Tune is on (tune_channel, "FT4@14080").
static RxChannel tune_channel_held()
{
    const std::string& t = g_cfg["tune_channel"];
    const double khz = t.size() > 4 ? std::strtod(t.c_str() + 4, nullptr) : 0.0;
    return RxChannel{station_dial_hz(khz), t.compare(0, 3, "FT4") == 0 ? RxMode::FT4 : RxMode::FT8};
}

// `s` keeps `c`: one it listens to, on a band that is not receive only (porta_host.cpp, station_keeps()).
static bool sim_keeps(const StationSettings& s, RxChannel c)
{
    const int band = station_band_of_khz(c.dial_hz / 1000.0);
    return listens_to(s, c) && !(band >= 0 && station_rx_only_refusal(s, kStationBandNames[band]));
}

// After a channels or rx_only_bands write, Tune on a channel no longer listened to, or on a band made receive only,
// goes off, as the main board's cut_what_is_ended() does.
static void tune_off_if_ended(const StationSettings& after)
{
    if (g_cfg["tune"] == "1" && !sim_keeps(after, tune_channel_held())) {
        tune_off();
    }
}

// The channel Tune on `dial_hz` is for, or why there is none, as the main board's tune_channel_for(): the channel at
// that dial; for 0, the first on a band that may key, else the first, refused with its band's reason.
static const char* sim_tune_channel_for(const StationSettings& s, uint32_t dial_hz, RxChannel* out)
{
    const std::vector<RxChannel> list = listened_channels(s);
    const RxChannel* found = nullptr;
    for (const RxChannel& c : list) {
        if (!found && (dial_hz == 0 ? sim_keeps(s, c) : c.dial_hz == dial_hz)) found = &c;
    }
    if (!found && dial_hz == 0 && !list.empty()) found = &list[0];
    if (!found) return "not a channel the station listens to";
    const int band = station_band_of_khz(found->dial_hz / 1000.0);
    if (const char* why = band < 0 ? nullptr : station_rx_only_refusal(s, kStationBandNames[band])) return why;
    *out = *found;
    return nullptr;
}

// The radio's placing of a plan, by the main board's own code (radio_select.cpp's receive sources).
static void sim_place(int radio, const RxChannel* want, int n, RxPlacement* out)
{
    (radio == kStationRadioHl2 ? hl2_rx_place : qmx_rx_place)(want, n, out);
}

// Band `band`'s channels in `s` (porta_host.cpp, band_channels()).
static std::vector<RxChannel> sim_band_channels(const StationSettings& s, int band)
{
    std::vector<RxChannel> out;
    for (const StationChannel& c : station_band_channels(s, band)) {
        out.push_back(RxChannel{station_dial_hz(c.khz), c.ft4 ? RxMode::FT4 : RxMode::FT8});
    }
    return out;
}

// Why the station would not take `after`'s channels beyond their shape, in the main board's words
// (porta_host.cpp, channels_refusal()), or nullptr: a band the radio does not have, more channels than it decodes, or
// one the radio cannot place beside those before it.
static uint16_t sim_radio_band_mask(const StationSettings& s);

static const char* sim_channels_refusal(const StationSettings& after, char* buf, size_t cap)
{
    if (const char* why = station_radio_bands_refusal(after, sim_radio_band_mask(after), buf, cap)) return why;
    const std::vector<RxChannel> want = listened_channels(after);
    if ((int)want.size() > RX_MAX_CHANNELS) {
        snprintf(buf, cap, "that is %d channels, and the station decodes %d at once", (int)want.size(), RX_MAX_CHANNELS);
        return buf;
    }
    RxPlacement at;
    sim_place(after.radio, want.data(), (int)want.size(), &at);
    if (at.refusal) {
        snprintf(buf, cap, "%.3f MHz: %s", want[at.refused].dial_hz / 1e6, at.refusal);
        return buf;
    }
    return nullptr;
}

// Band `band`'s plan in `s` (porta_host.cpp, band_plan()), and whether `after` moves the radio's own dial from
// `before`'s: another band, or another dial or set of modes on its band (radio_plan_moves()).
static StationPlan sim_band_plan(const StationSettings& s, int band)
{
    const std::vector<RxChannel> channels = sim_band_channels(s, band);
    return station_plan(channels.data(), (int)channels.size(), s.radio == kStationRadioHl2 ? hl2_rx_place : qmx_rx_place);
}

static bool sim_plan_moves(const StationSettings& before, const StationSettings& after)
{
    return !(sim_band_plan(before, station_radio_band(before)) == sim_band_plan(after, station_radio_band(after)));
}

static bool sim_channels_accepted(const StationSettings& after, void*)
{
    char buf[112];
    return sim_channels_refusal(after, buf, sizeof buf) == nullptr;
}

// The bands the radio has, a bit per band index: an HL2's 160 m to 10 m (the N2ADR board's low-passes), a QMX's
// radio_bands when a test has written them, else every band, as the main board's radio_band_mask() reads them.
static uint16_t sim_radio_band_mask(const StationSettings& s)
{
    if (s.radio == kStationRadioHl2) {
        uint16_t mask = 0;
        for (int band = 0; band < kStationBandCount; ++band) {
            if (std::strcmp(kStationBandNames[band], "6m") != 0 && std::strcmp(kStationBandNames[band], "2m") != 0) {
                mask |= (uint16_t)(1u << band);
            }
        }
        return mask;
    }
    uint16_t mask = 0;
    std::istringstream in(g_cfg.count("radio_bands") ? g_cfg["radio_bands"] : "");
    std::string metres;
    while (in >> metres) {
        for (int band = 0; band < kStationBandCount; ++band) {
            if (metres + "m" == kStationBandNames[band]) mask |= (uint16_t)(1u << band);
        }
    }
    return mask ? mask : (uint16_t)((1u << kStationBandCount) - 1);
}

// GET /api/station.json: the settings as the main board's file would hold them, written and masked by
// the firmware's own code (station_file_text_masked()), so a browser test reads what a station sends.
static std::string station_file_json()
{
    const StationSettings settings = held_settings();
    StationFile* file = station_file_new();
    station_file_put(file, station_radio_section(settings.radio), settings, "sim");
    const std::string text = station_file_text_masked(file);
    station_file_free(file);
    return text;
}

// The open read masks the QRZ key, as the main board does (station_mask_secret()); `key` names one
// key, read whole, as the sidekick's token-guarded GET /api/qrz_key does.
static std::string config_json(const char* key = nullptr)
{
    std::string body = "{\"ok\":true";
    for (const auto& kv : g_cfg) {
        if (key && kv.first != key) {
            continue;
        }
        const bool mask = !key && station_key_secret(kv.first.c_str());
        body += ",\"";
        body += json_escape(kv.first);
        body += "\":\"";
        body += json_escape(mask ? station_mask_secret(kv.second) : kv.second);
        body += "\"";
    }
    if (!key) {
        // What each band the radio has could take now of its standard channels, by the checks a channels write runs
        // (porta_host_config_snapshot()): the page works none of it out itself.
        const StationSettings s = held_settings();
        body += ",\"band_room\":\"" + station_band_room_text(s, sim_radio_band_mask(s), sim_channels_accepted, nullptr) + "\"";
        // And as the only band listened to: what a band change carries across.
        body += ",\"band_alone\":\"" + station_band_alone_text(s, sim_radio_band_mask(s), sim_channels_accepted, nullptr) + "\"";
        body += sim_listen_on() ? ",\"listen\":\"1\"" : ",\"listen\":\"0\"";
        if (s.radio == kStationRadioQmx) {
            // The one setting of the radio's own the simulator holds, and the flag the main board makes of it.
            body += g_qmx_rx_outside ? ",\"radio_rx_outside_band\":\"ON\",\"radio_rx_outside\":\"1\""
                                     : ",\"radio_rx_outside_band\":\"OFF\",\"radio_rx_outside\":\"0\"";
            body += ",\"radio_band_hz\":\"";
            for (int i = 0; i < kSimQmxBands; ++i) {
                body += (i ? " " : "") + std::to_string(kSimQmxEdgeHz[i]) + "-" + std::to_string(kSimQmxEdgeHz[i + 1]);
            }
            body += "\"";
        }
    }
    body += "}";
    return body;
}

static std::string events_json(uint32_t since)
{
    std::string body = "{\"events\":[";
    bool first = true;
    for (size_t i = 0; i < g_scenario.events.size(); ++i) {
        const uint32_t seq = (uint32_t)i + 1u;
        if (seq < since) {
            continue;
        }
        if (!first) {
            body += ",";
        }
        first = false;
        body += g_scenario.events[i];
    }
    body += "],\"seq\":";
    body += std::to_string(g_scenario.next_seq);
    body += "}";
    return body;
}

// One QSO as the sidekick's /api/log/entries row gives it, with its record's ID and date.
// The fields of `<name:len>value...`, names lower case.
static std::map<std::string, std::string> adif_fields(const std::string& fields)
{
    std::map<std::string, std::string> out;
    size_t i = 0;
    while ((i = fields.find('<', i)) != std::string::npos) {
        const size_t colon = fields.find(':', i), close = fields.find('>', i);
        if (colon == std::string::npos || close == std::string::npos || colon > close) break;
        std::string name = fields.substr(i + 1, colon - i - 1);
        for (char& c : name) c = (char)std::tolower((unsigned char)c);
        const size_t len = std::strtoul(fields.c_str() + colon + 1, nullptr, 10);
        out[name] = fields.substr(close + 1, len);
        i = close + 1 + len;
    }
    return out;
}

static void log_mark(uint32_t id, const std::string& fields)
{
    for (const auto& kv : adif_fields(fields)) g_log_marks[id][kv.first] = kv.second;
}

// Records imported from the operator's QRZ logbook (POST /api/log/import), by their ID here, which starts past
// any the scenario will log.
static constexpr uint32_t kImportedFirstId = 100000;
static std::map<uint32_t, std::map<std::string, std::string>> g_imported;

// One record as the list reads it: the scenario's QSO with its marks, or an imported one.
struct SimRow {
    uint32_t id;
    std::string date, time, call, band, mode, freq, grid;
    int rst_sent, rst_rcvd;
    bool imported;
};

static std::string upper(std::string s)
{
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

static std::vector<SimRow> sim_rows()
{
    std::vector<SimRow> out;
    for (size_t i = 0; i < g_scenario.log.size(); ++i) {
        const SimLogEntry& e = g_scenario.log[i];
        const uint32_t id = (uint32_t)i + 1u;
        std::string grid = e.grid;
        const auto m = g_log_marks.find(id);
        if (grid.empty() && m != g_log_marks.end() && m->second.count("gridsquare")) grid = m->second.at("gridsquare");
        out.push_back({id, g_log_file.substr(0, 8), e.time_on, e.call, "20m", "FT8", "14.074", grid, e.rst_sent, e.rst_rcvd, false});
    }
    for (const auto& kv : g_imported) {
        const auto& f = kv.second;
        auto get = [&](const char* k) { const auto it = f.find(k); return it == f.end() ? std::string() : it->second; };
        const std::string t = get("time_on");
        const std::string mode = get("submode").empty() ? get("mode") : get("submode");
        std::string band = get("band");
        for (char& c : band) c = (char)std::tolower((unsigned char)c);
        const std::string rs = get("rst_sent"), rr = get("rst_rcvd");
        out.push_back({kv.first, get("qso_date"), t.size() >= 4 ? t.substr(0, 2) + ":" + t.substr(2, 2) : "??:??", get("call"), band, mode,
                       get("freq"), get("gridsquare"), rs.empty() ? -99 : std::atoi(rs.c_str()), rr.empty() ? -99 : std::atoi(rr.c_str()), true});
    }
    return out;
}

// One QSO as the sidekick's /api/log/entries row gives it, with its record's ID, date and whether it was imported.
static std::string log_row_json(const SimRow& r)
{
    std::string body = "{\"id\":" + std::to_string(r.id) + ",\"date\":\"" + json_escape(r.date) + "\"," +
                       (r.imported ? "\"imported\":1," : "") + "\"time\":\"" + json_escape(r.time) + "\",\"band\":\"" +
                       json_escape(r.band) + "\",\"call\":\"" + json_escape(r.call) + "\",\"rst_sent\":" +
                       std::to_string(r.rst_sent) + ",\"rst_rcvd\":" + std::to_string(r.rst_rcvd) + ",\"grid\":\"" +
                       json_escape(r.grid) + "\",\"freq\":\"" + json_escape(r.freq) + "\",\"my_grid\":\"\",\"comment\":\"\",\"mode\":\"" +
                       json_escape(r.mode) + "\",\"station_callsign\":\"" + json_escape(g_cfg["call"]) +
                       "\",\"my_pota_ref\":\"\",\"my_sota_ref\":\"\"}";
    return body;
}

// Whether QRZ holds a QSO by the station's marks, as the QSO store's unsent filter reads them.
static bool log_sent(uint32_t id)
{
    const auto it = g_log_marks.find(id);
    if (it == g_log_marks.end()) return false;
    const auto logid = it->second.find("app_qrzlog_logid");
    const auto up = it->second.find("qrzcom_qso_upload_status");
    return (logid != it->second.end() && logid->second != "" && logid->second != "0") ||
           (up != it->second.end() && (up->second == "Y" || up->second == "y"));
}

// A page of the log newest first by date, time and ID, older than `before` ("<date>.<HHMM>.<id>"), only
// those QRZ lacks with `unsent` (our own), only `date`'s, only `call`'s, only our own with `own`, with what
// they add up to: the sidekick's LOG_PAGE route.
static std::string log_page_json(bool unsent, bool own, const std::string& date, const std::string& call,
                                 const std::string& before, unsigned take)
{
    struct Key {
        uint64_t when;
        uint32_t id;
        SimRow row;
    };
    std::vector<Key> keys;
    for (const SimRow& r : sim_rows()) {
        if ((unsent || own) && r.imported) continue;
        if (unsent && log_sent(r.id)) continue;
        if (!date.empty() && date != r.date) continue;
        if (!call.empty() && upper(r.call) != upper(call)) continue;
        const uint32_t hhmm = r.time.size() >= 5 && r.time[0] != '?'
                                  ? (uint32_t)std::strtoul((r.time.substr(0, 2) + r.time.substr(3, 2)).c_str(), nullptr, 10) : 0;
        keys.push_back({(uint64_t)std::strtoull(r.date.c_str(), nullptr, 10) * 10000u + hhmm, r.id, r});
    }
    std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.when != b.when ? a.when > b.when : a.id > b.id; });
    const size_t total = keys.size();
    unsigned long long bd = 0, bt = 0, bid = 0;
    const bool cursor = !before.empty() && std::sscanf(before.c_str(), "%llu.%llu.%llu", &bd, &bt, &bid) == 3;
    const uint64_t limit = bd * 10000u + bt;
    std::string body = "{\"ok\":true,\"entries\":[";
    unsigned emitted = 0;
    std::set<std::string> days;
    std::map<std::pair<std::string, std::string>, unsigned> pairs;
    std::string first, last;
    for (const Key& k : keys) {
        days.insert(k.row.date);
        if (first.empty() || k.row.date < first) first = k.row.date;
        if (k.row.date > last) last = k.row.date;
        ++pairs[{upper(k.row.band), k.row.mode}];
        if (cursor && !(k.when < limit || (k.when == limit && k.id < bid))) continue;
        if (emitted >= take) continue;
        body += (emitted++ ? "," : "") + log_row_json(k.row);
    }
    std::vector<std::pair<std::pair<std::string, std::string>, unsigned>> by(pairs.begin(), pairs.end());
    std::sort(by.begin(), by.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    body += "],\"total\":" + std::to_string(total) + ",\"summary\":{\"first\":\"" + first + "\",\"last\":\"" + last +
            "\",\"days\":" + std::to_string(days.size()) + ",\"pairs_total\":" + std::to_string(by.size()) + ",\"pairs\":[";
    for (size_t i = 0; i < by.size(); ++i) {
        body += (i ? "," : "") + std::string("{\"band\":\"") + by[i].first.first + "\",\"mode\":\"" + by[i].first.second +
                "\",\"n\":" + std::to_string(by[i].second) + "}";
    }
    body += "]}}";
    return body;
}

// The heard ring, as the main board keeps it (heard_ring.h): every decode the scenario emits, served as the
// sidekick's GET /api/heard writes it (porta_event_json_heard_*).
static std::vector<HeardRecord> g_heard_records(4096);
static std::vector<HeardCallSlot> g_heard_calls(1024);
static std::vector<uint16_t> g_heard_scratch(4096);
static HeardRing g_heard;

static uint32_t heard_note(const porta_decode_event_t& ev, const std::string& sender)
{
    HeardDecode d{};
    d.text = ev.text;
    d.sender = sender.c_str();
    d.slot_idx = ev.slot_idx;
    d.dial_hz = ev.dial_hz;
    d.offset_hz = ev.offset_hz;
    d.dt_centis = ev.dt_centis;
    d.snr = ev.snr;
    d.slot_len_ds = ev.slot_len_ds;
    d.is_cq = ev.is_cq;
    return heard_ring_add(&g_heard, d);
}

static void heard_note_tx(const std::string& text, uint32_t slot_idx, uint16_t offset_hz)
{
    HeardDecode d{};
    d.text = text.c_str();
    d.sender = "";
    d.slot_idx = slot_idx;
    d.dial_hz = g_scenario.dial_hz;
    d.offset_hz = offset_hz;
    d.slot_len_ds = 150;
    d.tx = kHeardTx;
    heard_ring_add(&g_heard, d);
}

static const char* const kSimBands[] = {"160m", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m"};
static const uint32_t kSimBandLowKhz[] = {1800, 3500, 5330, 7000, 10100, 14000, 18068, 21000, 24890, 28000, 50000};
static const uint32_t kSimBandHighKhz[] = {2000, 4000, 5410, 7300, 10150, 14350, 18168, 21450, 24990, 29700, 54000};
static const size_t kSimBandCount = sizeof(kSimBands) / sizeof(kSimBands[0]);

static uint8_t sim_band_of(uint32_t dial_hz)
{
    for (size_t i = 0; i < kSimBandCount; ++i) {
        if (dial_hz / 1000 >= kSimBandLowKhz[i] && dial_hz / 1000 <= kSimBandHighKhz[i]) return (uint8_t)i;
    }
    return (uint8_t)kSimBandCount;
}

// A heard row's sender, as the decoder's field2 has it (decode_fields.h): the token after CQ and any
// modifier, else the second.
static std::string heard_sender(const char* text)
{
    std::vector<std::string> t;
    std::istringstream in(text);
    for (std::string w; in >> w;) t.push_back(w);
    size_t i = 1;
    if (!t.empty() && t[0] == "CQ") {
        i = 1;
        if (t.size() > 2 && std::none_of(t[1].begin(), t[1].end(), ::isdigit)) i = 2;
    }
    std::string c = i < t.size() ? t[i] : "";
    if (!c.empty() && c.front() == '<') c.erase(0, 1);
    if (!c.empty() && c.back() == '>') c.pop_back();
    return c;
}

// What the log knows of a heard row's sender, as emit_decode() marks a live decode: every QSO the scenario
// logs is today's, on its one band.
static uint8_t heard_worked(const char* text)
{
    const std::string c = heard_sender(text);
    for (const SimLogEntry& q : g_scenario.log) {
        if (!c.empty() && q.call == c) return PORTA_WORKED_DUPE | PORTA_WORKED_BAND | PORTA_WORKED_EVER;
    }
    return 0;
}

static std::string heard_json(const std::string& call, uint32_t before, unsigned take)
{
    if (take > 24) take = 24;  // the main board's kHeardPageRows
    std::vector<const HeardRecord*> rows(take);
    const HeardPage page = heard_ring_page(&g_heard, call.c_str(), before, rows.data(), take);
    std::string body = "{\"ok\":true,\"decodes\":[";
    char piece[512];
    for (size_t i = 0; i < page.count; ++i) {
        const HeardRecord& r = *rows[i];
        porta_heard_row_t w = {};
        w.seq = r.seq;
        w.slot_idx = r.slot_idx;
        w.dial_hz = r.dial_hz;
        w.offset_hz = r.offset_hz;
        w.dt_centis = r.dt_centis;
        w.snr = r.snr;
        w.slot_len_ds = r.slot_len_ds;
        w.flags = r.flags & (PORTA_HEARD_CQ | PORTA_HEARD_TX | PORTA_HEARD_TX_STOPPED | PORTA_HEARD_TX_NOT_KEYED);
        std::snprintf(w.text, sizeof(w.text), "%s", r.text);
        w.worked = (r.flags & kHeardTx) ? 0 : heard_worked(r.text);
        if (porta_event_json_heard_row(piece, sizeof(piece), &w)) body += (i ? "," : "") + std::string(piece);
    }
    const HeardSummary sum = heard_ring_summary(&g_heard, call.c_str(), sim_band_of);
    body += "],\"groups\":[";
    for (size_t g = 0; g < sum.groups; ++g) {
        const HeardGroupSummary& src = sum.group[g];
        porta_heard_group_t w = {};
        std::snprintf(w.band, sizeof(w.band), "%s", src.band < kSimBandCount ? kSimBands[src.band] : "");
        w.slot_len_ds = src.slot_len_ds;
        w.count = src.count;
        w.first_secs = src.first_secs;
        w.last_secs = src.last_secs;
        w.snr_now = src.snr_now;
        w.snr_median = src.snr_median;
        w.snr_best = src.snr_best;
        std::memcpy(w.hourly, src.hourly, sizeof(w.hourly));
        if (porta_event_json_heard_group(piece, sizeof(piece), &w)) body += (g ? "," : "") + std::string(piece);
    }
    porta_heard_summary_t ws = {};
    ws.count = sum.count;
    ws.since_secs = sum.since_secs;
    ws.hour_end = sum.hour_end;
    ws.flags = (uint8_t)((sum.wrapped ? PORTA_HEARD_WRAPPED : 0) | (sum.more_groups ? PORTA_HEARD_MORE_GROUPS : 0) |
                         (page.more ? PORTA_HEARD_MORE : 0) | (page.lost ? PORTA_HEARD_LOST : 0));
    porta_event_json_heard_summary(piece, sizeof(piece), &ws);
    return body + "]," + piece + "}";
}

// POST /api/log/import: each line a record or a slice of one under its QRZ ID, as the main board takes them
// (qso_log_store_import()): one of our own QSOs marked with that ID takes QRZ's confirmation, region and a
// grid it lacks; an imported one takes every field; a QRZ ID never seen needs a call.
static std::string log_import_json(const std::string& body)
{
    static const std::set<std::string> kOwnTakes = {"app_qrzlog_logid", "app_qrzlog_status", "app_qrzlog_qsldate", "dxcc",
                                                    "cont", "state", "cnty", "cqz", "ituz"};
    std::string refused;
    unsigned taken = 0, line = 0;
    size_t at = 0;
    while (at <= body.size()) {
        size_t nl = body.find('\n', at);
        if (nl == std::string::npos) nl = body.size();
        const std::string text = body.substr(at, nl - at);
        at = nl + 1;
        if (text.empty()) {
            if (nl >= body.size()) break;
            continue;
        }
        const auto f = adif_fields(text);
        const auto logid = f.find("app_qrzlog_logid");
        const char* why = nullptr;
        if (logid == f.end() || logid->second.empty()) {
            why = "bad fields";
        } else {
            uint32_t own = 0;
            for (const auto& m : g_log_marks) {
                const auto it = m.second.find("app_qrzlog_logid");
                if (it != m.second.end() && it->second == logid->second) own = m.first;
            }
            uint32_t imported = 0;
            for (const auto& r : g_imported) {
                if (r.second.count("app_qrzlog_logid") && r.second.at("app_qrzlog_logid") == logid->second) imported = r.first;
            }
            if (own) {
                const bool has_grid = !g_scenario.log[own - 1].grid.empty() || g_log_marks[own].count("gridsquare");
                for (const auto& kv : f) {
                    if (kOwnTakes.count(kv.first) || (kv.first == "gridsquare" && !has_grid)) g_log_marks[own][kv.first] = kv.second;
                }
            } else if (imported) {
                for (const auto& kv : f) g_imported[imported][kv.first] = kv.second;
            } else if (!f.count("call")) {
                why = "bad fields";
            } else {
                g_imported[kImportedFirstId + (uint32_t)g_imported.size()] = f;
            }
        }
        if (why) refused += (refused.empty() ? "" : ",") + std::string("{\"line\":") + std::to_string(line) + ",\"why\":\"" + why + "\"}";
        else ++taken;
        ++line;
        if (nl >= body.size()) break;
    }
    return "{\"ok\":true,\"refused\":[" + refused + "],\"taken\":" + std::to_string(taken) + ",\"lines\":" + std::to_string(line) + "}";
}

static std::map<std::string, std::string> parse_query(const std::string& q)
{
    std::map<std::string, std::string> out;
    size_t i = 0;
    while (i < q.size()) {
        const size_t amp = q.find('&', i);
        const std::string pair = q.substr(i, amp == std::string::npos ? std::string::npos : amp - i);
        const size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            out[pair.substr(0, eq)] = pair.substr(eq + 1);
        }
        if (amp == std::string::npos) {
            break;
        }
        i = amp + 1;
    }
    return out;
}

static void apply_config_body(const std::string& body)
{
    std::istringstream in(body);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) {
            continue;
        }
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        g_cfg[key] = value;
    }
    scenario_set_station(g_scenario, g_cfg["call"], g_cfg["grid"]);
    scenario_set_cq_modifier(g_scenario, g_cfg["cq_mod"]);
    if (!g_cfg["tries"].empty()) {
        scenario_set_tries(g_scenario, std::atoi(g_cfg["tries"].c_str()));
    }
    if (!g_cfg["cq_tries"].empty()) {
        scenario_set_cq_tries(g_scenario, std::atoi(g_cfg["cq_tries"].c_str()));
    }
}

// A fake QMX for the SWR sweep, so the real state machine (components/swr_sweep) runs behind the
// page without a radio. It has the bands 40, 30, 20, 17, 15, 12 and 10 m (others are refused, as a
// real QMX refuses a band it is not configured for), and reads like a 40 m end-fed half-wave:
// low on 40, 20, 15 and 10 m, high on 30, 17 and 12 m.
namespace {
struct SimBand {
    int lo_khz, hi_khz;
    double base, bowl;  // SWR at the band's middle, and how much it rises toward the edges
};
const SimBand kSimBands[] = {
    {7000, 7300, 1.15, 0.30},   {10100, 10150, 2.60, 0.10}, {14000, 14350, 1.35, 0.10},
    {18068, 18168, 2.30, 0.15}, {21000, 21450, 1.55, 0.20}, {24890, 24990, 2.80, 0.10},
    {28000, 29700, 1.70, 0.25},
};
int g_sim_fa = 14074000;
bool g_sim_keyed = false;
int g_sim_fa_reply = -1;
int g_sim_sw_reply = -1;

const SimBand* sim_band_for(int hz)
{
    for (const auto& b : kSimBands) {
        if (hz >= b.lo_khz * 1000 && hz <= b.hi_khz * 1000) {
            return &b;
        }
    }
    return nullptr;
}

int sim_swr_hundredths(int hz)
{
    const SimBand* b = sim_band_for(hz);
    if (!b) {
        return 900;
    }
    const double pos = ((double)hz / 1000.0 - b->lo_khz) / (double)(b->hi_khz - b->lo_khz);
    const double off = pos - 0.5;
    const unsigned jitter = (unsigned)(hz / 1000) * 2654435761u;  // deterministic wobble, +-0.02
    return (int)((b->base + b->bowl * 4.0 * off * off + ((int)(jitter >> 28) - 8) * 0.0025) * 100.0);
}

esp_err_t sim_unkey() { g_sim_keyed = false; return ESP_OK; }
esp_err_t sim_mode() { g_sim_keyed = false; return ESP_OK; }
esp_err_t sim_set(int hz)
{
    if (!g_sim_keyed && sim_band_for(hz)) {
        g_sim_fa = hz;
    }
    return ESP_OK;
}
esp_err_t sim_qfreq() { g_sim_fa_reply = g_sim_fa; return ESP_OK; }
esp_err_t sim_key() { g_sim_keyed = true; return ESP_OK; }
esp_err_t sim_qswr()
{
    if (g_sim_keyed) {
        g_sim_sw_reply = sim_swr_hundredths(g_sim_fa);
    }
    return ESP_OK;
}
bool sim_freply(int* hz)
{
    if (g_sim_fa_reply < 0) return false;
    *hz = g_sim_fa_reply;
    return true;
}
bool sim_sreply(int* v)
{
    if (g_sim_sw_reply < 0) return false;
    *v = g_sim_sw_reply;
    return true;
}
void sim_clear() { g_sim_fa_reply = -1; g_sim_sw_reply = -1; }
esp_err_t sim_restore(int hz) { g_sim_fa = hz; g_sim_keyed = false; return ESP_OK; }

const radio_swr_io_t kSimIo = {sim_unkey, sim_mode, sim_set, sim_qfreq, sim_key, sim_qswr,
                               sim_freply, sim_sreply, sim_clear, sim_restore};

void sim_sweep_event(const swr_sweep_event_t* e, void*)
{
    uint8_t kind = PORTA_SWEEP_DONE;
    switch (e->kind) {
        case SWR_SWEEP_EVENT_POINT: kind = PORTA_SWEEP_POINT; break;
        case SWR_SWEEP_EVENT_BAND_SKIPPED: kind = PORTA_SWEEP_BAND_SKIPPED; break;
        case SWR_SWEEP_EVENT_DONE: kind = PORTA_SWEEP_DONE; break;
        case SWR_SWEEP_EVENT_ABORTED: kind = PORTA_SWEEP_ABORTED; break;
    }
    scenario_emit_sweep(g_scenario, kind, e->range_index, e->freq_hz, e->swr_hundredths, (uint8_t)e->abort_reason);
}

// POST /api/swr/start, body "lo-hi-step,lo-hi-step" in kHz: what the sidekick takes.
std::string sim_sweep_start(const std::string& body)
{
    // What the P4 refuses over (poe_p4/main/porta_host.cpp), so the page's ask-first flow
    // has something to ask about.
    if (autoseq_cq_entry_id() != 0) return "{\"ok\":false,\"why\":\"a CQ is queued\"}";
    swr_sweep_range_t ranges[SWR_SWEEP_MAX_RANGES + 1];
    size_t count = 0;
    const char* p = body.c_str();
    while (*p && count <= SWR_SWEEP_MAX_RANGES) {
        char* end = nullptr;
        const unsigned long lo = std::strtoul(p, &end, 10);
        if (end == p || *end != '-') return "{\"ok\":false,\"why\":\"malformed\"}";
        p = end + 1;
        const unsigned long hi = std::strtoul(p, &end, 10);
        if (end == p || *end != '-') return "{\"ok\":false,\"why\":\"malformed\"}";
        p = end + 1;
        const unsigned long step = std::strtoul(p, &end, 10);
        if (end == p) return "{\"ok\":false,\"why\":\"malformed\"}";
        ranges[count++] = {(uint32_t)lo, (uint32_t)hi, (uint32_t)step};
        p = end;
        if (*p == ',') ++p;
    }
    switch (swr_sweep_request_start(ranges, count, 14074000u, &kSimIo, sim_sweep_event, nullptr)) {
        case SWR_SWEEP_START_OK: return "{\"ok\":true}";
        case SWR_SWEEP_START_BAD_RANGE: return "{\"ok\":false,\"why\":\"bad range\"}";
        case SWR_SWEEP_START_TOO_MANY: return "{\"ok\":false,\"why\":\"too many points\"}";
        case SWR_SWEEP_START_BUSY: return "{\"ok\":false,\"why\":\"a sweep is already running\"}";
        case SWR_SWEEP_START_UNSUPPORTED: return "{\"ok\":false,\"why\":\"this radio cannot sweep\"}";
    }
    return "{\"ok\":false,\"why\":\"sweep refused\"}";
}
}  // namespace

// A reply's type, for the one that is not JSON: set by handle(), read and put back by send_response().
static const char* g_reply_type = "application/json";

static std::string handle(const std::string& method, const std::string& url,
                          const std::map<std::string, std::string>& headers,
                          const std::string& body, int* status)
{
    *status = 200;
    const size_t qpos = url.find('?');
    const std::string path = url.substr(0, qpos);
    const auto query = parse_query(qpos == std::string::npos ? "" : url.substr(qpos + 1));

    auto token_ok = [&]() {
        auto it = headers.find("x-microft8-token");
        return it != headers.end() && it->second == kToken;
    };
    const bool write = method == "POST" || method == "PUT" || method == "DELETE" || method == "PATCH";
    if (write && path != "/api/pairing-token" && !token_ok()) {
        *status = 401;
        return "{\"ok\":false,\"why\":\"unauthorized\"}";
    }

    // The sidekick's /api/state is its snapshot of the station now; the simulator
    // keeps every event it played, so the whole log is that state, and the page
    // keeps its own DECODE_SLOTS_MAX of the slots in it.
    if (method == "GET" && path == "/api/state") {
        return events_json(0);
    }
    if (method == "GET" && path == "/api/events") {
        const unsigned long since = query.count("since") ? std::strtoul(query.at("since").c_str(), nullptr, 10) : 0;
        return events_json((uint32_t)since);
    }
    if (method == "GET" && path == "/api/config") {
        return config_json();
    }
    if (method == "GET" && path == "/api/listen/data") {
        g_reply_type = "application/octet-stream";
        const auto place = [&](const char* key) {
            return query.count(key) ? (uint32_t)std::strtoul(query.at(key).c_str(), nullptr, 10) : 0u;
        };
        return sim_listen_data(place("since"), place("rows"));
    }
    if (method == "GET" && path == "/api/station.json") {
        return station_file_json();
    }
    if (method == "GET" && path == "/api/qrz_key") {
        if (!token_ok()) {
            *status = 401;
            return "{\"ok\":false,\"why\":\"unauthorized\"}";
        }
        return config_json("qrz_key");
    }
    if (method == "PUT" && path == "/api/config") {
        // The sidekick sends each line to the main board as its own CONFIG write (host_link.c, put_config()): a key
        // refused does not stop the keys after it, and the first refusal is the reply. So each line here is taken
        // or refused on its own, by the checks below.
        std::vector<std::string> lines;
        {
            std::istringstream in(body);
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) lines.push_back(line + "\n");
            }
        }
        if (lines.size() > 1) {
            std::string first;
            int first_status = 200;
            for (const std::string& line : lines) {
                int one = 200;
                const std::string reply = handle(method, url, headers, line, &one);
                if (first.empty() && (one != 200 || reply.find("\"ok\":false") != std::string::npos)) {
                    first = reply;
                    first_status = one;
                }
            }
            *status = first_status;
            return first.empty() ? "{\"ok\":true}" : first;
        }
        // An HL2's power is refused as the main board refuses it (station_hl2_power_refusal()), so a browser test
        // sees the reason and the control put back. hl2_tx_max_mw is the firmware's cap: a test writes it to be
        // a station whose firmware transmits on an HL2, which the simulator is not until then.
        const std::string power_key = "hl2_power_mw=";
        if (body.compare(0, power_key.size(), power_key) == 0) {
            std::string value = body.substr(power_key.size());
            while (!value.empty() && (value.back() == '\n' || value.back() == '\r')) {
                value.pop_back();
            }
            const auto held = [](const char* key) {
                const auto it = g_cfg.find(key);
                return it == g_cfg.end() ? 0 : std::atoi(it->second.c_str());
            };
            if (const char* why = station_hl2_power_refusal(value.c_str(), held("radio"), held("hl2_tx_max_mw"))) {
                *status = 400;
                return std::string("{\"ok\":false,\"why\":\"") + json_escape(why) + "\"}";
            }
        }
        // A channels write is taken whole or refused whole, as the main board does (porta_host_config_set()): its
        // shape (station_channels_refusal()), then the radio's placing and the amplifier prime. A write of what the
        // prime depends on is held to the prime too.
        const StationSettings before = held_settings();
        StationSettings after = before;
        station_parse(body, &after);
        std::string channels;
        bool has_channels = false;
        {
            std::istringstream in(body);
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.compare(0, 9, "channels=") == 0) {
                    channels = line.substr(9);
                    has_channels = true;
                }
            }
        }
        char buf[128];
        const char* why = nullptr;
        if (has_channels) {
            why = station_channels_refusal(channels, buf, sizeof buf);
            if (!why) why = sim_channels_refusal(after, buf, sizeof buf);
        }
        // A write that moves the radio's own dial is refused while Tune is on a channel it keeps, or a sweep runs
        // (porta_host.cpp); Tune on a channel it ends stops with it, below.
        if (!why && has_channels && sim_plan_moves(before, after)) {
            if (g_cfg["tune"] == "1" && sim_keeps(after, tune_channel_held())) {
                why = "Tune is on";
            } else if (swr_sweep_busy()) {
                why = "SWR sweep is running";
            }
        }
        if (why) {
            *status = 400;
            return std::string("{\"ok\":false,\"why\":\"") + json_escape(why) + "\"}";
        }
        apply_config_body(body);
        if (after.radio != before.radio) {
            // Another radio's list keeps only the bands it has, as the main board's load and radio change do
            // (keep_radio_bands()); the simulator has one list, so it is the one carried across.
            station_keep_radio_bands(&after, sim_radio_band_mask(after));
        }
        g_cfg["channels"] = station_channels_text(after);
        tune_off_if_ended(after);
        // A channel that leaves the list, or whose band is made receive only, ends what was queued on it, and only
        // that (porta_host.cpp, cut_what_is_ended(); tx_scheduler.cpp, channel_gone_tick()).
        std::vector<QsoContext> queued;
        autoseq_get_active_contexts(queued);
        for (const QsoContext& q : queued) {
            if (q.entry_id && sim_keeps(before, q.channel) && !sim_keeps(after, q.channel)) {
                scenario_cancel_entry(g_scenario, q.entry_id);
            }
        }
        return "{\"ok\":true}";
    }
    if (method == "GET" && path == "/api/pairing-token") {
        return std::string("{\"token\":\"") + kToken + "\"}";
    }
    if (method == "POST" && path == "/api/queue/reply") {
        // A band set receive only is never keyed, refused as the main board refuses it (station_rx_only_refusal()).
        // The scenario's decodes are all heard on its one channel (scenario.h, dial_hz).
        const int band = station_band_of_khz(g_scenario.dial_hz / 1000.0);
        if (const char* why = band < 0 ? nullptr : station_rx_only_refusal(held_settings(), kStationBandNames[band])) {
            *status = 400;
            return std::string("{\"ok\":false,\"why\":\"") + json_escape(why) + "\"}";
        }
    }
    if (method == "POST" && path == "/api/queue/reply") {
        const unsigned long id = std::strtoul(body.c_str(), nullptr, 10);
        if (const char* why = id == 0 ? "unknown decode" : scenario_reply(g_scenario, (uint32_t)id)) {
            *status = 400;
            return std::string("{\"ok\":false,\"why\":\"") + json_escape(why) + "\"}";
        }
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/queue/cancel") {
        const unsigned long id = std::strtoul(body.c_str(), nullptr, 10);
        if (id == 0 || !scenario_cancel_entry(g_scenario, (uint16_t)id)) {
            *status = 400;
            return "{\"ok\":false,\"why\":\"unknown entry\"}";
        }
        return "{\"ok\":true}";
    }
    if (method == "POST" && (path == "/api/radio/read" || path == "/api/radio/connect")) {
        // The simulated radio is always where micro-FT8 put it.
        g_cfg["radio_fw"] = "1_04_004";
        const StationSettings s = held_settings();
        g_cfg["want_hz"] = std::to_string(sim_band_plan(s, station_radio_band(s)).radio_dial_hz);
        g_cfg["radio_hz"] = g_cfg["want_hz"];
        g_cfg["radio_tx"] = "0";
        g_cfg["radio_mode"] = "6";
        g_cfg["radio_split"] = "0";
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/radio/tune") {
        // "1 <dial_hz>", "1" (or "on") for the first channel that may key, or "0" (or "off"), as the sidekick takes
        // it, refused as the main board refuses it (porta_host_tune()): while Tune is on another channel, while a
        // transmission is on, while a sweep runs, then off every channel or on a receive-only band.
        const bool on = body.compare(0, 1, "1") == 0 || body.compare(0, 2, "on") == 0;
        if (!on) {
            tune_off();
            return "{\"ok\":true}";
        }
        const unsigned long dial_hz = std::strtoul(body.c_str() + (body[0] == 'o' ? 2 : 1), nullptr, 10);
        const StationSettings held = held_settings();
        RxChannel tuned{};
        const char* why = sim_tune_channel_for(held, (uint32_t)dial_hz, &tuned);
        if (g_cfg["tune"] == "1") {
            if (!why && tuned == tune_channel_held()) {
                return "{\"ok\":true}";
            }
            why = "Tune is on: stop it first";
        } else if (g_scenario.hud_active) {
            why = "a transmission is on";
        } else if (swr_sweep_busy()) {
            why = "a sweep is running";
        }
        if (why) {
            *status = 400;
            return std::string("{\"ok\":false,\"why\":\"") + json_escape(why) + "\"}";
        }
        // Tune's channel, as the main board reports it (porta_host_config_snapshot()), and its carrier on the TX
        // HUD, named by that channel.
        g_cfg["tune"] = "1";
        g_cfg["tune_channel"] = station_channel_token(tuned.mode == RxMode::FT4, tuned.dial_hz / 1000.0);
        scenario_tune_hud(g_scenario, tuned);
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/cq") {
        // "<mode> <dial_hz>", as the sidekick takes it: any channel listened to, on a band that may key, refused
        // otherwise in the main board's words (porta_host_cq_call()).
        uint8_t mode = 0;
        uint32_t dial_hz = 0;
        if (!porta_proto_parse_cq_body(body.c_str(), &mode, &dial_hz)) {
            *status = 400;
            return "{\"ok\":false,\"why\":\"body is <FT8|FT4> <dial_hz>\"}";
        }
        const StationSettings held = held_settings();
        const RxChannel channel{dial_hz, mode == PORTA_QUEUE_MODE_FT4 ? RxMode::FT4 : RxMode::FT8};
        if (!listens_to(held, channel)) {
            return "{\"ok\":false,\"why\":\"not a channel the station listens to\"}";
        }
        const int band = station_band_of_khz(dial_hz / 1000.0);
        if (const char* why = station_rx_only_refusal(held, kStationBandNames[band])) {
            *status = 400;
            return std::string("{\"ok\":false,\"why\":\"") + json_escape(why) + "\"}";
        }
        bool ok = false;
        if (channel == RxChannel{g_scenario.dial_hz, RxMode::FT8}) {
            ok = scenario_call_cq(g_scenario);
        } else {
            ok = autoseq_call_cq(channel, autoseq_cq_parity(channel, g_scenario.period & 1, true));
            scenario_emit_status(g_scenario);
        }
        if (!ok) {
            return "{\"ok\":false,\"why\":\"a CQ is already queued\"}";
        }
        return "{\"ok\":true}";
    }
    if (method == "POST" && (path == "/api/queue/tries" || path == "/api/queue/parity")) {
        // "<entry_id> <n>", as the sidekick takes them.
        char* end = nullptr;
        const unsigned long id = std::strtoul(body.c_str(), &end, 10);
        const long n = std::strtol(end, nullptr, 10);
        const bool ok = path == "/api/queue/tries"
                            ? scenario_set_entry_tries(g_scenario, (uint16_t)id, (int)n)
                            : scenario_set_cq_parity(g_scenario, (uint16_t)id, (int)n);
        if (id == 0 || !ok) {
            *status = 400;
            return "{\"ok\":false,\"why\":\"refused\"}";
        }
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/tx/cancel") {
        tune_off();  // as porta_host_tx_cancel() ends Tune
        scenario_cancel_tx(g_scenario);
        swr_sweep_request_cancel();
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/swr/start") {
        return sim_sweep_start(body);
    }
    if (method == "POST" && path == "/api/radio/setting") {
        // "<key>=<value>", refused as the main board refuses it (qmx_set_setting(), radio_control_qmx.cpp), for the
        // one setting held here; the write lands at once.
        const size_t eq = body.find('=');
        const std::string key = body.substr(0, eq);
        const std::string value = eq == std::string::npos ? "" : body.substr(eq + 1);
        if (held_settings().radio != kStationRadioQmx || key != "radio_rx_outside_band") {
            return "{\"ok\":false,\"why\":\"the radio did not report this setting\"}";
        }
        if (!qmx_setting_value_fits(kQmxSettingRxOutside, value.c_str())) {
            char why[48];
            qmx_setting_range_text(kQmxSettingRxOutside, why, sizeof(why));
            return std::string("{\"ok\":false,\"why\":\"") + why + "\"}";
        }
        g_qmx_rx_outside = value == "ON";
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/api/listen") {
        const bool hl2 = held_settings().radio == kStationRadioHl2;
        unsigned long rate = 0, center = 0;
        if (!hl2 && sscanf(body.c_str(), "on %lu %lu", &rate, &center) == 2 && !sim_qmx_hears(static_cast<uint32_t>(center))) {
            return "{\"ok\":false,\"why\":\"not a frequency this radio hears\"}";
        }
        return sim_listen_post(body, hl2);
    }
    if (method == "GET" && path == "/api/log/entries") {
        unsigned take = query.count("take") ? (unsigned)std::strtoul(query.at("take").c_str(), nullptr, 10) : 10;
        if (take == 0) {
            take = 10;
        }
        const bool unsent = query.count("unsent") && query.at("unsent") == "1";
        const std::string date = query.count("date") ? query.at("date") : "";
        const std::string call = query.count("call") ? query.at("call") : "";
        const bool own = query.count("own") && query.at("own") == "1";
        return log_page_json(unsent, own, date, call, query.count("before") ? query.at("before") : "", take);
    }
    if (method == "GET" && path == "/api/heard") {
        const unsigned take = query.count("take") ? (unsigned)std::strtoul(query.at("take").c_str(), nullptr, 10) : 10;
        const uint32_t before = query.count("before") ? (uint32_t)std::strtoul(query.at("before").c_str(), nullptr, 10) : 0;
        if (take == 0 || take > 255) {
            *status = 400;
            return "{\"ok\":false,\"why\":\"bad take or before\"}";
        }
        return heard_json(query.count("call") ? query.at("call") : "", before, take);
    }
    if (method == "POST" && path == "/api/log/import") {
        return log_import_json(body);
    }
    if (method == "PATCH" && path == "/api/log/entries") {
        const uint32_t id = query.count("id") ? (uint32_t)std::strtoul(query.at("id").c_str(), nullptr, 10) : 0;
        if (id == 0 || id > g_scenario.log.size()) {
            return "{\"ok\":false,\"why\":\"no record\"}";
        }
        log_mark(id, body);
        return "{\"ok\":true}";
    }
    *status = 404;
    return "{\"ok\":false,\"why\":\"not found\"}";
}

static void send_response(int fd, int status, const std::string& body)
{
    char head[256];
    const char* text = "OK";
    if (status == 400) text = "Bad Request";
    else if (status == 401) text = "Unauthorized";
    else if (status == 404) text = "Not Found";
    const int n = snprintf(head, sizeof(head),
                           "HTTP/1.1 %d %s\r\n"
                           "Content-Type: %s\r\n"
                           "Cache-Control: no-store\r\n"
                           "Content-Length: %zu\r\n"
                           "Connection: close\r\n"
                           "\r\n",
                           status, text, g_reply_type, body.size());
    g_reply_type = "application/json";
    if (n > 0) {
        send(fd, head, (size_t)n, 0);
    }
    send(fd, body.data(), body.size(), 0);
}

static std::string header_get(const std::map<std::string, std::string>& h, const char* key)
{
    auto it = h.find(key);
    return it == h.end() ? "" : it->second;
}

static bool serve_client(int fd)
{
    std::string data;
    char buf[1024];
    while (data.find("\r\n\r\n") == std::string::npos) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            return false;
        }
        data.append(buf, (size_t)n);
        if (data.size() > 65536) {
            return false;
        }
    }
    const size_t hdr_end = data.find("\r\n\r\n");
    const std::string head = data.substr(0, hdr_end);
    std::string body = data.substr(hdr_end + 4);

    std::istringstream lines(head);
    std::string request;
    std::getline(lines, request);
    if (!request.empty() && request.back() == '\r') {
        request.pop_back();
    }
    std::string method, url, version;
    {
        std::istringstream rl(request);
        rl >> method >> url >> version;
    }
    std::map<std::string, std::string> headers;
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        std::string key = line.substr(0, colon);
        std::string value = line.substr(colon + 1);
        while (!value.empty() && value.front() == ' ') {
            value.erase(value.begin());
        }
        for (char& c : key) {
            if (c >= 'A' && c <= 'Z') {
                c = (char)(c - 'A' + 'a');
            }
        }
        headers[key] = value;
    }
    const unsigned long need = std::strtoul(header_get(headers, "content-length").c_str(), nullptr, 10);
    while (body.size() < need) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            break;
        }
        body.append(buf, (size_t)n);
    }
    if (body.size() > need) {
        body.resize(need);
    }
    int status = 200;
    const std::string response = handle(method, url, headers, body, &status);
    send_response(fd, status, response);
    return true;
}

int main(int argc, char** argv)
{
    int scale = 1;
    int port = 8790;
    const char* scenario_path = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            scale = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = std::atoi(argv[++i]);
        } else if (!scenario_path) {
            scenario_path = argv[i];
        }
    }
    if (!scenario_path) {
        fprintf(stderr, "usage: sim_station [--scale N] [--port N] scenario.json\n");
        return 1;
    }
    if (scale < 1) {
        scale = 1;
    }
    int interval_ms = 15000 / scale;
    if (interval_ms < 1) {
        interval_ms = 1;
    }

    TestData td;
    if (!load_test_data(scenario_path, td)) {
        fprintf(stderr, "failed to load %s\n", scenario_path);
        return 1;
    }
    seed_config(td);
    heard_ring_init(&g_heard, {g_heard_records.data(), g_heard_records.size(), g_heard_calls.data(),
                               g_heard_calls.size(), g_heard_scratch.data()});
    scenario_begin(g_scenario, td);
    g_scenario.decode_id_of = heard_note;
    g_scenario.on_tx = heard_note_tx;
    g_scenario.wall_slots = true;
    g_scenario.check_expect = false;
    scenario_emit_usb(g_scenario, true);

    const int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        return 1;
    }
    int yes = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(0x7f000001);
    if (bind(listen_fd, (sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        return 1;
    }
    if (listen(listen_fd, 8) < 0) {
        perror("listen");
        return 1;
    }
    printf("sim_station listening on 127.0.0.1:%d  scale=%d  %s\n", port, scale, scenario_path);
    fflush(stdout);

    using clock = std::chrono::steady_clock;
    auto next_step = clock::now();
    if (scale == 1) {
        // At real time a period is a slot, so it starts on the wall clock's 15 s grid, as a station's do: a
        // transmission's TX HUD events then carry times inside its own slot, which the page reads it by
        // (webapp/tests/browser/test_sent_lines.js). Faster, a period is not a slot anyway.
        const int64_t wall_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::system_clock::now().time_since_epoch())
                                    .count();
        next_step += std::chrono::milliseconds(15000 - wall_ms % 15000);
    }
    auto next_beat = next_step + std::chrono::seconds(1);
    bool script_done = false;

    while (true) {
        const auto now = clock::now();
        if (now >= next_step) {
            // Past the script, periods keep running empty, so a CQ called
            // from the page goes out and counts its tries.
            if (script_done) {
                scenario_idle_step(g_scenario);
            } else if (!scenario_step(g_scenario)) {
                script_done = true;
            }
            next_step = clock::now() + std::chrono::milliseconds(interval_ms);
        }
        {
            // The sweep's clock: real time times --scale, but at most 100 ms a turn, so the
            // stall watchdog (a tick over a second late) cannot fire in a fast-forwarded run.
            static auto last_tick = clock::now();
            static int64_t sweep_ms = 0;
            const int64_t real = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - last_tick).count();
            last_tick = clock::now();
            sweep_ms += std::min<int64_t>(real * scale, 100);
            swr_sweep_tick(sweep_ms);
        }
        if (now >= next_beat) {
            {
                static int64_t last_activity_ms = 0;
                const int64_t wall_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::system_clock::now().time_since_epoch())
                                            .count();
                if (last_activity_ms == 0) {
                    last_activity_ms = wall_ms - 1000;
                }
                {
                    // Every channel listened to sends its activity, as the main board's do; and an FT8 channel
                    // off the script's own gets a slot of made-up decodes at each boundary.
                    static int64_t filler_slot = 0;
                    const std::vector<RxChannel> heard = listened_channels(held_settings());
                    const bool boundary = wall_ms / 15000 != filler_slot;
                    filler_slot = wall_ms / 15000;
                    int ch = 0;
                    for (const RxChannel& h : heard) {
                        if (boundary && h.mode == RxMode::FT8 && h.dial_hz != (g_scenario.dial_hz ? g_scenario.dial_hz : 14074000u)) {
                            scenario_emit_band_filler(g_scenario, h.dial_hz, (uint32_t)filler_slot);
                        }
                        scenario_emit_activity(g_scenario, last_activity_ms, wall_ms, ch++, h.mode == RxMode::FT4 ? 1 : 0);
                    }
                }
                last_activity_ms = wall_ms;
            }
            scenario_emit_status(g_scenario);
            // Tune's carrier stays on the TX HUD while it is on, a period's own transmission aside.
            if (g_cfg["tune"] == "1" && !g_scenario.hud_active) {
                scenario_tune_hud(g_scenario, tune_channel_held());
            }
            scenario_emit_hud(g_scenario);
            next_beat = clock::now() + std::chrono::seconds(1);
        }

        auto wake = next_beat;
        if (swr_sweep_busy()) {
            wake = clock::now() + std::chrono::milliseconds(5);
        }
        if (next_step < wake) {
            wake = next_step;
        }
        const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(wake - clock::now());
        timeval tv;
        tv.tv_sec = wait.count() > 0 ? (long)(wait.count() / 1000) : 0;
        tv.tv_usec = wait.count() > 0 ? (long)((wait.count() % 1000) * 1000) : 0;

        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(listen_fd, &fds);
        const int ready = select(listen_fd + 1, &fds, nullptr, nullptr, &tv);
        if (ready > 0 && FD_ISSET(listen_fd, &fds)) {
            const int client = accept(listen_fd, nullptr, nullptr);
            if (client >= 0) {
                serve_client(client);
                close(client);
            }
        }
    }
}
