#include "station.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>

const char* const kStationBandNames[kStationBandCount] = {
    "160m", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m", "2m",
};

const float kStationFt8DefaultKhz[kStationBandCount] = {
    1840.f, 3573.f, 5357.f, 7074.f, 10136.f, 14074.f, 18100.f, 21074.f, 24915.f, 28074.f, 50313.f, 144174.f,
};
const float kStationFt4DefaultKhz[kStationBandCount] = {
    1843.f, 3575.f, 5357.f, 7047.5f, 10140.f, 14080.f, 18104.f, 21140.f, 24919.f, 28180.f, 50318.f, 144170.f,
};

// True if the band list `list` ("80 30") names band index `band`.
static bool band_listed(const std::string& list, int band)
{
    if (band < 0 || band >= kStationBandCount) {
        return false;
    }
    const std::string name = kStationBandNames[band];
    const std::string padded = " " + list + " ";
    return padded.find(" " + name.substr(0, name.size() - 1) + " ") != std::string::npos;
}

namespace {

std::string trim_copy(const std::string& s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) {
        ++a;
    }
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) {
        --b;
    }
    return s.substr(a, b - a);
}

void ascii_upper_inplace(std::string& s)
{
    for (char& ch : s) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
}

std::string trim_upper_copy(const std::string& s)
{
    std::string out = trim_copy(s);
    ascii_upper_inplace(out);
    return out;
}

std::string normalize_grid_maidenhead(const std::string& src)
{
    size_t b = 0;
    size_t e = src.size();
    while (b < e && std::isspace(static_cast<unsigned char>(src[b]))) {
        ++b;
    }
    while (e > b && std::isspace(static_cast<unsigned char>(src[e - 1]))) {
        --e;
    }

    const size_t n = e - b;
    if (n != 4 && n != 6 && n != 8) {
        return "";
    }

    std::string out = src.substr(b, n);
    auto is_digit_char = [](char ch) { return ch >= '0' && ch <= '9'; };
    auto to_upper = [](char ch) {
        return static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    };
    auto to_lower = [](char ch) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    };

    char c0 = to_upper(out[0]);
    char c1 = to_upper(out[1]);
    if (c0 < 'A' || c0 > 'R' || c1 < 'A' || c1 > 'R') {
        return "";
    }
    if (!is_digit_char(out[2]) || !is_digit_char(out[3])) {
        return "";
    }
    out[0] = c0;
    out[1] = c1;

    if (n >= 6) {
        char c4 = to_upper(out[4]);
        char c5 = to_upper(out[5]);
        if (c4 < 'A' || c4 > 'X' || c5 < 'A' || c5 > 'X') {
            return "";
        }
        out[4] = to_lower(c4);
        out[5] = to_lower(c5);
    }

    if (n == 8) {
        if (!is_digit_char(out[6]) || !is_digit_char(out[7])) {
            return "";
        }
    }

    return out;
}

// "POTA:US-1234,SOTA:W7O/CC-001" (architecture/webapp.md, "Activation").
// Unlike normalize_grid_maidenhead() above (one value, all-or-nothing), this is a
// list -- a malformed token is dropped on its own rather than rejecting the
// whole write, so one bad entry can't also cost the good ones. A token
// needs a non-empty program and a non-empty reference either side of the
// first ':'; the program is upper-cased to POTA/SOTA and kept only if it
// matches one of those two, the reference is upper-cased as-is (both
// programs' own reference formats are already upper-case by convention).
// Empty input is a valid value (no activation), not a failure.
std::string normalize_act_refs(const std::string& src)
{
    const std::string trimmed = trim_copy(src);
    if (trimmed.empty()) {
        return "";
    }
    std::string out;
    size_t start = 0;
    while (start <= trimmed.size()) {
        const size_t comma = trimmed.find(',', start);
        const std::string token = trim_copy(
            comma == std::string::npos ? trimmed.substr(start) : trimmed.substr(start, comma - start));
        const size_t colon = token.find(':');
        if (colon != std::string::npos && colon > 0 && colon + 1 < token.size()) {
            std::string program = token.substr(0, colon);
            std::string ref = token.substr(colon + 1);
            ascii_upper_inplace(program);
            ascii_upper_inplace(ref);
            if (program == "POTA" || program == "SOTA") {
                if (!out.empty()) {
                    out += ",";
                }
                out += program + ":" + ref;
            }
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return out;
}

int normalize_gps_baud(int value)
{
    return (value == 9600 || value == 115200) ? value : 115200;
}

int parse_radio_value(const char* raw)
{
    if (!raw) {
        return kStationRadioQmx;
    }

    char* end = nullptr;
    long as_int = strtol(raw, &end, 10);
    if (end != raw) {
        switch (static_cast<int>(as_int)) {
            case kStationRadioHl2:
                return kStationRadioHl2;
            case kStationRadioQmx:
            default:
                return kStationRadioQmx;
        }
    }

    std::string token;
    for (const char* p = raw; *p; ++p) {
        unsigned char ch = static_cast<unsigned char>(*p);
        if (ch == '\r' || ch == '\n' || ch == ' ' || ch == '\t') {
            continue;
        }
        token.push_back(static_cast<char>(std::toupper(ch)));
    }

    if (token == "HL2") {
        return kStationRadioHl2;
    }
    return kStationRadioQmx;
}

void format_freq(float f, char* fbuf, size_t n)
{
    if (f == static_cast<int>(f)) {
        snprintf(fbuf, n, "%d", static_cast<int>(f));
    } else {
        snprintf(fbuf, n, "%.1f", f);
    }
}

enum class StationKey {
    Offset,
    Channels,
    CqMod,
    OffsetSrc,
    Radio,
    GpsBaud,
    Call,
    Grid,
    Comment1,
    Amp,
    AmpSwrGuard,
    AmpPtt,
    AmpPrimeOnBandChange,
    SkipTx1,
    ActiveBand,
    ActiveBands,
    RxOnlyBands,
    Tries,
    CqTries,
    TxMinDelay,
    Hl2PowerMw,
    ActRefs,
    QrzKey,
    QrzBook,
    QrzLive,
    DistUnit,
    ShowBearing,
    QueueMarks,
    WorkedMarks,
    HeardMarks,
    ShowSent,
    PskrReport,
    Unknown,
};

StationKey key_from_name(const std::string& name)
{
    if (name == "offset") return StationKey::Offset;
    if (name == "channels") return StationKey::Channels;
    if (name == "cq_mod") return StationKey::CqMod;
    if (name == "offset_src") return StationKey::OffsetSrc;
    if (name == "radio") return StationKey::Radio;
    if (name == "gps_baud") return StationKey::GpsBaud;
    if (name == "call") return StationKey::Call;
    if (name == "grid") return StationKey::Grid;
    if (name == "comment1") return StationKey::Comment1;
    if (name == "amp") return StationKey::Amp;
    if (name == "amp_swr_guard") return StationKey::AmpSwrGuard;
    if (name == "amp_ptt") return StationKey::AmpPtt;
    if (name == "amp_prime_on_band_change") return StationKey::AmpPrimeOnBandChange;
    if (name == "skiptx1") return StationKey::SkipTx1;
    if (name == "active_band") return StationKey::ActiveBand;
    if (name == "active_bands") return StationKey::ActiveBands;
    if (name == "rx_only_bands") return StationKey::RxOnlyBands;
    if (name == "tries") return StationKey::Tries;
    if (name == "cq_tries") return StationKey::CqTries;
    if (name == "tx_min_delay_ms") return StationKey::TxMinDelay;
    if (name == "hl2_power_mw") return StationKey::Hl2PowerMw;
    if (name == "act_refs") return StationKey::ActRefs;
    if (name == "qrz_key") return StationKey::QrzKey;
    if (name == "qrz_book") return StationKey::QrzBook;
    if (name == "qrz_live") return StationKey::QrzLive;
    if (name == "dist_unit") return StationKey::DistUnit;
    if (name == "show_bearing") return StationKey::ShowBearing;
    if (name == "queue_marks") return StationKey::QueueMarks;
    if (name == "worked_marks") return StationKey::WorkedMarks;
    if (name == "heard_marks") return StationKey::HeardMarks;
    if (name == "show_sent") return StationKey::ShowSent;
    if (name == "pskr_report") return StationKey::PskrReport;
    return StationKey::Unknown;
}

bool all_chars(const std::string& s, const char* extra)
{
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u) && !strchr(extra, c)) {
            return false;
        }
    }
    return true;
}

// The checks station_pref_refusal() reports and apply_key() keeps the old value on: the value as
// it is stored (trimmed), or why it is not one.
const char* pref_check(StationKey key, const std::string& v)
{
    switch (key) {
        case StationKey::QrzKey:
            return v.size() <= 64 && all_chars(v, "-") ? nullptr : "a QRZ key is letters, digits and dashes";
        case StationKey::QrzBook:
            return v.size() <= 16 && all_chars(v, "/") ? nullptr : "a QRZ logbook is a callsign";
        case StationKey::QrzLive: {
            bool day = v.size() == 8;
            for (char c : v) day = day && c >= '0' && c <= '9';
            return v.empty() || day ? nullptr : "the QRZ sending day is YYYYMMDD";
        }
        case StationKey::DistUnit:
            return v == "km" || v == "mi" ? nullptr : "units are km or mi";
        case StationKey::ShowBearing:
        case StationKey::QueueMarks:
        case StationKey::WorkedMarks:
        case StationKey::HeardMarks:
        case StationKey::ShowSent:
        case StationKey::PskrReport:
            return v == "0" || v == "1" ? nullptr : "the switch is 0 or 1";
        default:
            return nullptr;
    }
}

// One entry of a channels list: its band, its mode, its dial in kHz.
struct ChannelToken {
    int band;
    bool ft4;
    float khz;
};

// The most entries a list holds that the shape lets through: two a band.
constexpr int kMaxChannelTokens = 2 * kStationBandCount;

// "FT8@14074" or "ft4@7047.5": false for anything else, the kHz with at most one decimal.
bool parse_channel_token(const std::string& token, bool* ft4, float* khz)
{
    const size_t at = token.find('@');
    if (at != 3) {
        return false;
    }
    const std::string mode = trim_upper_copy(token.substr(0, 3));
    if (mode != "FT8" && mode != "FT4") {
        return false;
    }
    const std::string num = token.substr(4);
    size_t i = 0;
    while (i < num.size() && num[i] >= '0' && num[i] <= '9') {
        ++i;
    }
    if (i == 0 || i > 6) {
        return false;
    }
    if (i < num.size()) {
        if (num[i] != '.' || i + 2 != num.size() || num[i + 1] < '0' || num[i + 1] > '9') {
            return false;
        }
    }
    *ft4 = mode == "FT4";
    *khz = std::strtof(num.c_str(), nullptr);
    return *khz > 0.0f;
}

// The list's entries in its order, or why its shape is refused (station_channels_refusal()).
const char* parse_channels(const std::string& value, ChannelToken* out, int* n_out, char* buf, size_t cap)
{
    int n = 0;
    std::string token;
    for (size_t i = 0; i <= value.size(); ++i) {
        const char c = i < value.size() ? value[i] : ' ';
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            token += c;
            continue;
        }
        if (token.empty()) {
            continue;
        }
        ChannelToken t{};
        if (!parse_channel_token(token, &t.ft4, &t.khz)) {
            return "channels is a list like FT8@14074 FT4@14080";
        }
        t.band = station_band_of_khz(t.khz);
        if (t.band < 0) {
            snprintf(buf, cap, "%.3f MHz is outside every amateur band", t.khz / 1000.0);
            return buf;
        }
        for (int k = 0; k < n; ++k) {
            if (out[k].band == t.band && out[k].ft4 == t.ft4) {
                snprintf(buf, cap, "%s already has an %s channel; a second is not built yet", kStationBandNames[t.band],
                         t.ft4 ? "FT4" : "FT8");
                return buf;
            }
        }
        out[n++] = t;  // never past two a band, so never past kMaxChannelTokens
        token.clear();
    }
    if (n == 0) {
        return "The station listens to at least one channel.";
    }
    *n_out = n;
    return nullptr;
}

// Lays a list the shape takes over *io: every band back on its standard dials and FT8 alone, then each entry's
// dial and mode; the first entry's band is band_sel, the others' rx_bands.
void apply_channels(StationSettings* io, const std::string& value)
{
    ChannelToken tokens[kMaxChannelTokens];
    int n = 0;
    char buf[80];
    if (parse_channels(value, tokens, &n, buf, sizeof buf)) {
        return;
    }
    bool named[kStationBandCount] = {};
    for (int band = 0; band < kStationBandCount; ++band) {
        io->band_freq[band] = kStationFt8DefaultKhz[band];
        io->ft4_freq[band] = kStationFt4DefaultKhz[band];
        io->listen[band] = 0;
    }
    for (int k = 0; k < n; ++k) {
        const ChannelToken& t = tokens[k];
        named[t.band] = true;
        (t.ft4 ? io->ft4_freq : io->band_freq)[t.band] = t.khz;
        io->listen[t.band] |= t.ft4 ? kStationListenFt4 : kStationListenFt8;
    }
    io->band_sel = tokens[0].band;
    io->rx_bands.clear();
    for (int band = 0; band < kStationBandCount; ++band) {
        if (io->listen[band] == 0) {
            io->listen[band] = kStationListenFt8;
        }
        if (named[band] && band != io->band_sel) {
            const std::string name = kStationBandNames[band];
            io->rx_bands += (io->rx_bands.empty() ? "" : " ") + name.substr(0, name.size() - 1);
        }
    }
}

void apply_key(StationSettings* io, StationKey key, const std::string& value)
{
    int val = 0;
    switch (key) {
        case StationKey::Offset:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->offset_hz = val;
            }
            break;
        case StationKey::Channels:
            // A list the shape refuses keeps the old, as a bad grid does; the main board refuses it before it gets
            // here (porta_host_config_set()).
            apply_channels(io, value);
            break;
        case StationKey::CqMod: {
            // A bad one keeps the old, as a bad grid does; the main board
            // refuses it before it gets here (porta_host_config_set()).
            const std::string mod = trim_upper_copy(value);
            if (station_cq_mod_ok(mod)) {
                io->cq_mod = mod;
            }
            break;
        }
        case StationKey::OffsetSrc:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                if (val >= 0 && val <= 2) {
                    io->offset_src = val;
                }
            }
            break;
        case StationKey::Radio:
            io->radio = parse_radio_value(value.c_str());
            break;
        case StationKey::GpsBaud:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->gps_baud = normalize_gps_baud(val);
            }
            break;
        case StationKey::Call:
            io->call = trim_upper_copy(value);
            break;
        case StationKey::Grid: {
            const std::string norm = normalize_grid_maidenhead(value);
            if (!norm.empty()) {
                io->grid = norm;
            }
            break;
        }
        case StationKey::Comment1:
            io->comment1 = trim_copy(value);
            break;
        case StationKey::Amp:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->amp = (val != 0);
            }
            break;
        case StationKey::AmpSwrGuard:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->amp_swr_guard = (val != 0);
            }
            break;
        case StationKey::AmpPtt:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->amp_ptt = (val == kStationAmpPttGround || val == kStationAmpPtt5v) ? val : kStationAmpPttNone;
            }
            break;
        case StationKey::AmpPrimeOnBandChange:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->amp_prime_on_band_change = (val != 0);
            }
            break;
        case StationKey::SkipTx1:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->skip_tx1 = (val != 0);
            }
            break;
        case StationKey::ActiveBand:
            if (sscanf(value.c_str(), "%d", &val) == 1) {
                io->active_bands = std::to_string(val);
            }
            break;
        case StationKey::ActiveBands:
            io->active_bands = trim_upper_copy(value);
            break;
        case StationKey::RxOnlyBands:
            io->rx_only_bands = 0;
            for (int band = 0; band < kStationBandCount; ++band) {
                if (band_listed(station_rx_bands_normalized(value), band)) {
                    io->rx_only_bands |= static_cast<std::uint16_t>(1u << band);
                }
            }
            break;
        case StationKey::Tries:
            if (sscanf(value.c_str(), "%d", &val) == 1 && val >= 1) {
                io->tries = val;
            }
            break;
        case StationKey::CqTries:
            if (sscanf(value.c_str(), "%d", &val) == 1 && val >= 1) {
                io->cq_tries = val;
            }
            break;
        case StationKey::TxMinDelay:
            if (sscanf(value.c_str(), "%d", &val) == 1 && val >= 0 &&
                val <= kStationTxMinDelayMaxMs) {
                io->tx_min_delay_ms = val;
            }
            break;
        case StationKey::Hl2PowerMw:
            if (sscanf(value.c_str(), "%d", &val) == 1 && station_hl2_power_ok(val)) {
                io->hl2_power_mw = val;
            }
            break;
        case StationKey::ActRefs:
            io->act_refs = normalize_act_refs(value);
            break;
        case StationKey::QrzKey:
        case StationKey::QrzBook:
        case StationKey::QrzLive:
        case StationKey::DistUnit:
        case StationKey::ShowBearing:
        case StationKey::QueueMarks:
        case StationKey::WorkedMarks:
        case StationKey::HeardMarks:
        case StationKey::ShowSent:
        case StationKey::PskrReport: {
            // A bad value keeps the old; the main board refuses it before it gets here
            // (station_pref_refusal()).
            const std::string v = trim_copy(value);
            if (pref_check(key, v)) {
                break;
            }
            if (key == StationKey::QrzKey) io->qrz_key = v;
            if (key == StationKey::QrzBook) io->qrz_book = trim_upper_copy(v);
            if (key == StationKey::QrzLive) io->qrz_live = v;
            if (key == StationKey::DistUnit) io->dist_unit = v;
            if (key == StationKey::ShowBearing) io->show_bearing = (v == "1");
            if (key == StationKey::QueueMarks) io->queue_marks = (v == "1");
            if (key == StationKey::WorkedMarks) io->worked_marks = (v == "1");
            if (key == StationKey::HeardMarks) io->heard_marks = (v == "1");
            if (key == StationKey::ShowSent) io->show_sent = (v == "1");
            if (key == StationKey::PskrReport) io->pskr_report = (v == "1");
            break;
        }
        case StationKey::Unknown:
            break;
    }
}

void apply_line(StationSettings* io, const std::string& raw)
{
    std::string line = raw;
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    if (line.empty()) {
        return;
    }

    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
        return;
    }
    apply_key(io, key_from_name(line.substr(0, eq)), line.substr(eq + 1));
}

// key=value lines for station_serialize(). Plain appends, not an ostringstream: a stream links
// the C++ locale machinery into the P4 image (docs/architecture/memory.md).
void put_str(std::string& out, const char* key, const std::string& value)
{
    out += key;
    out += '=';
    out += value;
    out += '\n';
}

void put_int(std::string& out, const char* key, int value)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", value);
    put_str(out, key, buf);
}

}  // namespace

void station_settings_init(StationSettings* out)
{
    if (!out) {
        return;
    }
    *out = StationSettings{};
    out->gps_baud = 115200;
    out->radio = kStationRadioQmx;
    for (int i = 0; i < kStationBandCount; ++i) {
        out->band_freq[i] = kStationFt8DefaultKhz[i];
        out->ft4_freq[i] = kStationFt4DefaultKhz[i];
        out->listen[i] = kStationListenFt8;
    }
}

// The band a token names, "80" or "80m" in either case, or -1.
static int rx_band_of(const std::string& token)
{
    for (int band = 0; band < kStationBandCount; ++band) {
        const std::string name = kStationBandNames[band];  // "80m"
        const std::string digits = name.substr(0, name.size() - 1);
        if (token == digits || token == digits + "m" || token == digits + "M") {
            return band;
        }
    }
    return -1;
}

std::string station_rx_bands_normalized(const std::string& value)
{
    bool listed[kStationBandCount] = {};
    std::string token;
    for (size_t i = 0; i <= value.size(); ++i) {
        const char c = i < value.size() ? value[i] : ' ';
        if (c == ' ' || c == ',' || c == '\t' || c == '\r' || c == '\n') {
            const int band = rx_band_of(token);
            if (band >= 0) {
                listed[band] = true;
            }
            token.clear();
        } else {
            token += c;
        }
    }
    std::string out;
    for (int band = 0; band < kStationBandCount; ++band) {
        if (listed[band]) {
            const std::string name = kStationBandNames[band];
            out += (out.empty() ? "" : " ") + name.substr(0, name.size() - 1);
        }
    }
    return out;
}

bool station_rx_band(const StationSettings& s, int band)
{
    return band_listed(s.rx_bands, band);
}

bool station_band_listened(const StationSettings& s, int band)
{
    return band >= 0 && band < kStationBandCount && (band == s.band_sel || station_rx_band(s, band));
}

int station_band_of_khz(double khz)
{
    // Region 2's edges, as the web app's band grid has them (docs/architecture/webapp.md, Band and frequency).
    static const struct {
        double from, to;
    } kEdges[kStationBandCount] = {
        {1800, 2000},   {3500, 4000},   {5330, 5407},   {7000, 7300},   {10100, 10150},   {14000, 14350},
        {18068, 18168}, {21000, 21450}, {24890, 24990}, {28000, 29700}, {50000, 54000}, {144000, 148000},
    };
    for (int band = 0; band < kStationBandCount; ++band) {
        if (khz >= kEdges[band].from && khz <= kEdges[band].to) {
            return band;
        }
    }
    return -1;
}

std::uint32_t station_dial_hz(double khz)
{
    // Tenths of kHz first: a float holds a 2 m dial to within 0.02 kHz, so the tenth is exact, and the Hz follow.
    return khz > 0.0 ? static_cast<std::uint32_t>(std::llround(khz * 10.0)) * 100u : 0u;
}

std::uint32_t station_band_ft8_hz(const StationSettings& s, int band)
{
    return band >= 0 && band < kStationBandCount ? station_dial_hz(s.band_freq[band]) : 0u;
}

std::uint32_t station_band_ft4_hz(const StationSettings& s, int band)
{
    return band >= 0 && band < kStationBandCount ? station_dial_hz(s.ft4_freq[band]) : 0u;
}

std::int32_t station_band_apart_hz(const StationSettings& s, int band)
{
    return static_cast<std::int32_t>(static_cast<std::int64_t>(station_band_ft4_hz(s, band)) -
                                     static_cast<std::int64_t>(station_band_ft8_hz(s, band)));
}

const char* station_radio_bands_refusal(const StationSettings& after, std::uint16_t radio_bands, char* buf,
                                        std::size_t cap)
{
    for (int band = 0; band < kStationBandCount; ++band) {
        if (station_band_listened(after, band) && !(radio_bands >> band & 1u)) {
            snprintf(buf, cap, "%s is not a band this radio has", kStationBandNames[band]);
            return buf;
        }
    }
    return nullptr;
}

bool station_keep_radio_bands(StationSettings* io, std::uint16_t radio_bands)
{
    const std::string list = station_channels_text(*io);
    std::string kept;
    std::string token;
    for (size_t i = 0; i <= list.size(); ++i) {
        if (i < list.size() && list[i] != ' ') {
            token += list[i];
            continue;
        }
        const size_t at = token.find('@');
        const double khz = at == std::string::npos ? 0.0 : std::strtod(token.c_str() + at + 1, nullptr);
        const int band = station_band_of_khz(khz);
        if (band >= 0 && (radio_bands >> band & 1u)) {
            kept += (kept.empty() ? "" : " ") + token;
        }
        token.clear();
    }
    if (kept == list) {
        return false;
    }
    for (int band = 0; kept.empty() && band < kStationBandCount; ++band) {
        if (radio_bands >> band & 1u) {
            kept = station_channel_token(false, kStationFt8DefaultKhz[band]);
        }
    }
    if (kept.empty()) {
        return false;  // a radio with no bands: nothing to keep it to
    }
    station_parse("channels=" + kept + "\n", io);
    return true;
}

bool station_keep_first_channels(StationSettings* io, int n)
{
    const std::string list = station_channels_text(*io);
    size_t end = 0;
    for (int i = 0; i < n && end != std::string::npos; ++i) {
        end = list.find(' ', end + (i ? 1 : 0));
    }
    if (n < 1 || end == std::string::npos) {
        return false;
    }
    station_parse("channels=" + list.substr(0, end) + "\n", io);
    return true;
}

std::string station_channels_text(const StationSettings& s)
{
    std::string out;
    const auto add_band = [&](int band) {
        const int listen = station_listen(s, band);
        char fbuf[16];
        if (listen & kStationListenFt8) {
            format_freq(s.band_freq[band], fbuf, sizeof fbuf);
            out += std::string(out.empty() ? "" : " ") + "FT8@" + fbuf;
        }
        if (listen & kStationListenFt4) {
            format_freq(s.ft4_freq[band], fbuf, sizeof fbuf);
            out += std::string(out.empty() ? "" : " ") + "FT4@" + fbuf;
        }
    };
    if (s.band_sel >= 0 && s.band_sel < kStationBandCount) {
        add_band(s.band_sel);
    }
    for (int band = 0; band < kStationBandCount; ++band) {
        if (band != s.band_sel && station_rx_band(s, band)) {
            add_band(band);
        }
    }
    return out;
}

const char* station_channels_refusal(const std::string& value, char* buf, std::size_t cap)
{
    ChannelToken tokens[kMaxChannelTokens];
    int n = 0;
    return parse_channels(value, tokens, &n, buf, cap);
}

int station_tx_band(const StationSettings& s)
{
    if (station_band_listened(s, s.band_sel) && !station_rx_only_band(s, s.band_sel)) {
        return s.band_sel;
    }
    for (int band = 0; band < kStationBandCount; ++band) {
        if (station_band_listened(s, band) && !station_rx_only_band(s, band)) {
            return band;
        }
    }
    return -1;
}

int station_tx_band_count(const StationSettings& s)
{
    int n = 0;
    for (int band = 0; band < kStationBandCount; ++band) {
        n += station_band_listened(s, band) && !station_rx_only_band(s, band) ? 1 : 0;
    }
    return n;
}

int station_band_room(const StationSettings& s, int band, StationAccepts accepts, void* ctx)
{
    if (band < 0 || band >= kStationBandCount || !accepts) {
        return 0;
    }
    const bool listened = station_band_listened(s, band);
    const int listen = listened ? station_listen(s, band) : 0;
    // A standard channel already in the list is not one to add.
    const bool ft8_in = (listen & kStationListenFt8) && s.band_freq[band] == kStationFt8DefaultKhz[band];
    const bool ft4_in = (listen & kStationListenFt4) && s.ft4_freq[band] == kStationFt4DefaultKhz[band];
    const std::string list = station_channels_text(s);
    char fbuf[16];
    format_freq(kStationFt8DefaultKhz[band], fbuf, sizeof fbuf);
    const std::string ft8 = std::string("FT8@") + fbuf;
    format_freq(kStationFt4DefaultKhz[band], fbuf, sizeof fbuf);
    const std::string ft4 = std::string("FT4@") + fbuf;
    // Taken: the list with the candidates added passes the shape and the station's own checks.
    const auto taken = [&](const std::string& added) {
        const std::string value = list + " " + added;
        char why[80];
        if (station_channels_refusal(value, why, sizeof why)) {
            return false;
        }
        StationSettings after = s;
        station_parse("channels=" + value + "\n", &after);
        return accepts(after, ctx);
    };
    if (!ft8_in && !ft4_in && taken(ft8 + " " + ft4)) {
        return 2;
    }
    return (!ft8_in && taken(ft8)) || (!ft4_in && taken(ft4)) ? 1 : 0;
}

int station_band_alone(const StationSettings& s, int band, StationAccepts accepts, void* ctx)
{
    if (band < 0 || band >= kStationBandCount || !accepts) {
        return 0;
    }
    const std::string ft8 = station_channel_token(false, kStationFt8DefaultKhz[band]);
    const std::string ft4 = station_channel_token(true, kStationFt4DefaultKhz[band]);
    // Taken: the band's channels as the whole list pass the shape and the station's own checks, the rest of the
    // settings (the radio, rx_only_bands, the amplifier) as they are.
    const auto taken = [&](const std::string& value) {
        char why[80];
        if (station_channels_refusal(value, why, sizeof why)) {
            return false;
        }
        StationSettings after = s;
        station_parse("channels=" + value + "\n", &after);
        return accepts(after, ctx);
    };
    if (taken(ft8 + " " + ft4)) {
        return 2;
    }
    return taken(ft8) || taken(ft4) ? 1 : 0;
}

// "<metres>:<n>" for each band in `bands`, in band order, n what `count` says of it.
static std::string band_counts_text(std::uint16_t bands, const std::function<int(int)>& count)
{
    std::string out;
    for (int band = 0; band < kStationBandCount; ++band) {
        if (!(bands >> band & 1u)) {
            continue;
        }
        const std::string name = kStationBandNames[band];
        out += (out.empty() ? "" : " ") + name.substr(0, name.size() - 1) + ":" + std::to_string(count(band));
    }
    return out;
}

std::string station_band_room_text(const StationSettings& s, std::uint16_t bands, StationAccepts accepts, void* ctx)
{
    return band_counts_text(bands, [&](int band) { return station_band_room(s, band, accepts, ctx); });
}

std::string station_band_alone_text(const StationSettings& s, std::uint16_t bands, StationAccepts accepts, void* ctx)
{
    return band_counts_text(bands, [&](int band) { return station_band_alone(s, band, accepts, ctx); });
}

std::string station_channel_token(bool ft4, double khz)
{
    char fbuf[16];
    format_freq(static_cast<float>(khz), fbuf, sizeof fbuf);
    return std::string(ft4 ? "FT4@" : "FT8@") + fbuf;
}

bool station_rx_only_band(const StationSettings& s, int band)
{
    return band >= 0 && band < kStationBandCount && (s.rx_only_bands >> band & 1u) != 0;
}

std::string station_rx_only_bands_text(const StationSettings& s)
{
    std::string out;
    for (int band = 0; band < kStationBandCount; ++band) {
        if (station_rx_only_band(s, band)) {
            const std::string name = kStationBandNames[band];
            out += (out.empty() ? "" : " ") + name.substr(0, name.size() - 1);
        }
    }
    return out;
}

// One constant for each band, in kStationBandNames' order: a refusal is handed back as a pointer that outlives
// the call, and a buffer for it would be static RAM.
static const char* const kRxOnlyRefusal[kStationBandCount] = {
    "160m is receive only", "80m is receive only", "60m is receive only", "40m is receive only",
    "30m is receive only",  "20m is receive only", "17m is receive only", "15m is receive only",
    "12m is receive only",  "10m is receive only", "6m is receive only",  "2m is receive only",
};

const char* station_rx_only_refusal(const StationSettings& s, const char* band_name)
{
    if (!band_name || s.rx_only_bands == 0) {
        return nullptr;
    }
    for (int band = 0; band < kStationBandCount; ++band) {
        if (std::strcmp(band_name, kStationBandNames[band]) == 0) {
            return station_rx_only_band(s, band) ? kRxOnlyRefusal[band] : nullptr;
        }
    }
    return nullptr;
}

int station_listen(const StationSettings& s, int band)
{
    if (band < 0 || band >= kStationBandCount) {
        return kStationListenFt8;
    }
    const int v = s.listen[band];
    return (v >= kStationListenFt8 && v <= kStationListenBoth) ? v : kStationListenFt8;
}

void station_parse(const std::string& text, StationSettings* io)
{
    if (!io) {
        return;
    }
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            apply_line(io, text.substr(start));
            break;
        }
        apply_line(io, text.substr(start, end - start));
        start = end + 1;
    }
}

std::string station_serialize(const StationSettings& in)
{
    std::string out;
    put_str(out, "channels", station_channels_text(in));
    put_int(out, "offset", in.offset_hz);
    put_str(out, "cq_mod", in.cq_mod);
    put_int(out, "skiptx1", in.skip_tx1 ? 1 : 0);
    put_str(out, "call", in.call);
    put_str(out, "grid", in.grid);
    put_int(out, "offset_src", in.offset_src);
    put_int(out, "radio", in.radio);
    put_int(out, "gps_baud", normalize_gps_baud(in.gps_baud));
    put_str(out, "comment1", in.comment1);
    put_str(out, "active_bands", in.active_bands);
    put_str(out, "rx_only_bands", station_rx_only_bands_text(in));
    put_int(out, "tries", in.tries);
    put_int(out, "cq_tries", in.cq_tries);
    put_int(out, "amp", in.amp ? 1 : 0);
    put_int(out, "tx_min_delay_ms", in.tx_min_delay_ms);
    put_int(out, "amp_swr_guard", in.amp_swr_guard ? 1 : 0);
    put_int(out, "amp_ptt", in.amp_ptt);
    put_int(out, "amp_prime_on_band_change", in.amp_prime_on_band_change ? 1 : 0);
    if (in.radio == kStationRadioHl2) {
        put_int(out, "hl2_power_mw", in.hl2_power_mw);  // an HL2's alone: a QMX's power is set in the QMX
    }
    put_str(out, "act_refs", in.act_refs);
    put_str(out, "qrz_key", in.qrz_key);
    put_str(out, "qrz_book", in.qrz_book);
    put_str(out, "qrz_live", in.qrz_live);
    put_str(out, "dist_unit", in.dist_unit);
    put_int(out, "show_bearing", in.show_bearing ? 1 : 0);
    put_int(out, "queue_marks", in.queue_marks ? 1 : 0);
    put_int(out, "worked_marks", in.worked_marks ? 1 : 0);
    put_int(out, "heard_marks", in.heard_marks ? 1 : 0);
    put_int(out, "show_sent", in.show_sent ? 1 : 0);
    put_int(out, "pskr_report", in.pskr_report ? 1 : 0);
    return out;
}

const char* station_pref_refusal(const char* key, const std::string& value)
{
    if (!key) {
        return nullptr;
    }
    return pref_check(key_from_name(key), trim_copy(value));
}

bool station_key_secret(const char* name)
{
    return name && strcmp(name, "qrz_key") == 0;
}

std::string station_mask_secret(const std::string& value)
{
    std::string out(value.size(), 'x');
    if (value.size() > 8) {
        out.replace(value.size() - 4, 4, value.substr(value.size() - 4));
    }
    return out;
}

StationSettings station_masked(const StationSettings& in)
{
    StationSettings out = in;
    out.qrz_key = station_mask_secret(in.qrz_key);
    return out;
}

bool station_hl2_power_ok(int milliwatts)
{
    for (int level : kStationHl2PowerMw) {
        if (level == milliwatts) {
            return true;
        }
    }
    return false;
}

int station_hl2_power_in_force(const StationSettings& s, int max_mw)
{
    int in_force = 0;
    for (int level : kStationHl2PowerMw) {
        if (level <= s.hl2_power_mw && level <= max_mw) {
            in_force = level;
        }
    }
    return in_force;
}

const char* station_hl2_power_refusal(const char* value, int radio, int max_mw)
{
    if (max_mw <= 0) {
        return "this build does not transmit on an HL2";
    }
    if (radio != kStationRadioHl2) {
        return "the radio is not an HL2";
    }
    char* end = nullptr;
    const long mw = value ? strtol(value, &end, 10) : 0;
    if (!value || end == value || *end != '\0' || mw <= 0 || mw > 5000 || !station_hl2_power_ok(static_cast<int>(mw))) {
        return "HL2 power is 2, 100, 500, 1000, 2000, 3000, 4000 or 5000 mW";
    }
    return mw > max_mw ? "over the most this build transmits" : nullptr;
}

int station_tx_min_delay_ms(const StationSettings& s)
{
    return s.amp ? s.tx_min_delay_ms : kStationTxMinDelayDefaultMs;
}

bool station_amp_swr_guard(const StationSettings& s)
{
    return s.amp && s.amp_swr_guard;
}

bool station_amp_prime_on_band_change(const StationSettings& s)
{
    return s.amp && s.amp_prime_on_band_change;
}

bool station_cq_mod_ok(const std::string& mod)
{
    if (mod.empty()) return true;
    if (mod.size() > 4) return false;
    bool letters = true;
    bool digits = true;
    for (char c : mod) {
        if (c < 'A' || c > 'Z') letters = false;
        if (c < '0' || c > '9') digits = false;
    }
    return letters || (digits && mod.size() == 3);
}

bool act_refs_prefer_sota(const std::string& act_refs)
{
    return act_refs.find("SOTA:") != std::string::npos;
}

bool station_key_known(const char* name)
{
    if (!name || name[0] == '\0') {
        return false;
    }
    return key_from_name(name) != StationKey::Unknown;
}

const char* station_vfo_refusal(bool tx_active)
{
    return tx_active ? "channels saved, VFO not moved (TX active)" : "channels saved, VFO not moved (CAT not ready)";
}
