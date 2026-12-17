#include "station_file.h"

#include <cstdio>
#include <cstring>

#include "app_name.h"
#include "cJSON.h"

struct StationFile {
    cJSON* root;
};

namespace {

constexpr int kFormat = 1;

// A JSON member and the CONFIG key its value is read through, so a value is checked and normalised by
// the one parser both forms share (station_parse()).
struct Member {
    const char* name;
    const char* key;
};

const Member kStationStrings[] = {
    {"call", "call"},         {"grid", "grid"},         {"comment1", "comment1"}, {"act_refs", "act_refs"},
    {"cq_mod", "cq_mod"},     {"qrz_key", "qrz_key"},   {"qrz_book", "qrz_book"}, {"qrz_live", "qrz_live"},
    {"dist_unit", "dist_unit"},
};
const Member kStationInts[] = {
    {"tries", "tries"}, {"cq_tries", "cq_tries"}, {"offset_hz", "offset"}, {"gps_baud", "gps_baud"},
};
const Member kStationBools[] = {
    {"skip_tx1", "skiptx1"},         {"show_bearing", "show_bearing"}, {"queue_marks", "queue_marks"},
    {"worked_marks", "worked_marks"}, {"heard_marks", "heard_marks"},   {"show_sent", "show_sent"},
    {"pskr_report", "pskr_report"},
};
const Member kAmpBools[] = {
    {"on", "amp"}, {"swr_guard", "amp_swr_guard"}, {"prime_on_band_change", "amp_prime_on_band_change"},
};

// The values the file spells as words, in the order of the numbers CONFIG carries.
const char* const kOffsetSrcWords[] = {"random", "fixed", "rx"};  // offset_src 0, 1, 2
const char* const kAmpPttWords[] = {"none", "ground", "5v"};      // kStationAmpPtt*

int word_index(const char* const* words, int count, const char* word)
{
    for (int i = 0; word && i < count; ++i) {
        if (strcmp(words[i], word) == 0) {
            return i;
        }
    }
    return -1;
}

int band_index(const char* name)
{
    for (int i = 0; name && i < kStationBandCount; ++i) {
        if (strcmp(kStationBandNames[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

const cJSON* member(const cJSON* object, const char* name)
{
    return cJSON_IsObject(object) ? cJSON_GetObjectItemCaseSensitive(object, name) : nullptr;
}

// A string member, or nullptr: also for one holding a line break, which would read as a second line.
const char* string_of(const cJSON* object, const char* name)
{
    const cJSON* item = member(object, name);
    if (!cJSON_IsString(item) || !item->valuestring || strpbrk(item->valuestring, "\r\n")) {
        return nullptr;
    }
    return item->valuestring;
}

void line(std::string& out, const char* key, const char* value)
{
    out += key;
    out += '=';
    out += value;
    out += '\n';
}

void line_int(std::string& out, const char* key, int value)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", value);
    line(out, key, buf);
}

void lines_of(std::string& out, const cJSON* object, const Member* strings, size_t n_strings, const Member* ints,
              size_t n_ints, const Member* bools, size_t n_bools)
{
    for (size_t i = 0; i < n_strings; ++i) {
        if (const char* v = string_of(object, strings[i].name)) {
            line(out, strings[i].key, v);
        }
    }
    for (size_t i = 0; i < n_ints; ++i) {
        const cJSON* item = member(object, ints[i].name);
        if (cJSON_IsNumber(item)) {
            line_int(out, ints[i].key, item->valueint);
        }
    }
    for (size_t i = 0; i < n_bools; ++i) {
        const cJSON* item = member(object, bools[i].name);
        if (cJSON_IsBool(item)) {
            line_int(out, bools[i].key, cJSON_IsTrue(item) ? 1 : 0);
        }
    }
}

// One band's channels as CONFIG lines: the first FT8 entry is the band's dial, the first FT4 entry
// its FT4 dial, and the band listens to the entries not marked "listen": false.
void band_lines(std::string& out, int band, const cJSON* channels)
{
    if (!cJSON_IsArray(channels)) {
        return;
    }
    int listen = 0;
    bool seen_ft8 = false, seen_ft4 = false;
    const cJSON* entry = nullptr;
    cJSON_ArrayForEach(entry, channels)
    {
        const char* mode = string_of(entry, "mode");
        const bool ft8 = mode && strcmp(mode, "FT8") == 0;
        const bool ft4 = mode && strcmp(mode, "FT4") == 0;
        if ((!ft8 && !ft4) || (ft8 && seen_ft8) || (ft4 && seen_ft4)) {
            continue;
        }
        (ft8 ? seen_ft8 : seen_ft4) = true;
        const cJSON* dial = member(entry, "dial_khz");
        if (cJSON_IsNumber(dial) && dial->valuedouble > 0) {
            char key[16], value[24];
            snprintf(key, sizeof(key), ft8 ? "band%d" : "ft4band%d", band);
            snprintf(value, sizeof(value), "%.3f", dial->valuedouble);
            line(out, key, value);
        }
        if (!cJSON_IsFalse(member(entry, "listen"))) {
            listen |= ft8 ? kStationListenFt8 : kStationListenFt4;
        }
    }
    char key[16];
    snprintf(key, sizeof(key), "listen%d", band);
    line_int(out, key, listen);  // none listened to reads as FT8 alone, as CONFIG has it
}

// The object member `name`, made (in place of anything else by that name) when it is not one.
cJSON* object_in(cJSON* parent, const char* name)
{
    cJSON* item = cJSON_GetObjectItemCaseSensitive(parent, name);
    if (cJSON_IsObject(item)) {
        return item;
    }
    cJSON* made = cJSON_CreateObject();
    if (item) {
        cJSON_ReplaceItemInObjectCaseSensitive(parent, name, made);
    } else {
        cJSON_AddItemToObject(parent, name, made);
    }
    return made;
}

// Sets one member, in its place when it is already there, so the file keeps its order.
void set(cJSON* object, const char* name, cJSON* value)
{
    if (cJSON_GetObjectItemCaseSensitive(object, name)) {
        cJSON_ReplaceItemInObjectCaseSensitive(object, name, value);
    } else {
        cJSON_AddItemToObject(object, name, value);
    }
}

void set_string(cJSON* object, const char* name, const std::string& value)
{
    set(object, name, cJSON_CreateString(value.c_str()));
}

void set_number(cJSON* object, const char* name, double value)
{
    set(object, name, cJSON_CreateNumber(value));
}

void set_bool(cJSON* object, const char* name, bool value)
{
    set(object, name, cJSON_CreateBool(value));
}

// The band's entry for `mode`, the first one: made at the end of the list when `make` and it is not there.
cJSON* channel_of(cJSON* channels, const char* mode, bool make)
{
    cJSON* entry = nullptr;
    cJSON_ArrayForEach(entry, channels)
    {
        const char* m = string_of(entry, "mode");
        if (m && strcmp(m, mode) == 0) {
            return entry;
        }
    }
    if (!make) {
        return nullptr;
    }
    entry = cJSON_CreateObject();
    cJSON_AddItemToObject(entry, "mode", cJSON_CreateString(mode));
    cJSON_AddItemToArray(channels, entry);
    return entry;
}

void put_band(cJSON* bands, int band, const StationSettings& in)
{
    const int listen = station_listen(in, band);
    cJSON* channels = cJSON_GetObjectItemCaseSensitive(bands, kStationBandNames[band]);
    if (!cJSON_IsArray(channels)) {
        if (!in.band_freq_set[band] && !in.ft4_freq_set[band] && listen == kStationListenFt8) {
            return;  // nothing set on this band: it stays out of the file
        }
        channels = cJSON_CreateArray();
        set(bands, kStationBandNames[band], channels);
    }
    cJSON* ft8 = channel_of(channels, "FT8", true);
    if (in.band_freq_set[band]) {
        set_number(ft8, "dial_khz", in.band_freq[band]);
    }
    set_bool(ft8, "listen", (listen & kStationListenFt8) != 0);
    const bool ft4_listened = (listen & kStationListenFt4) != 0;
    if (cJSON* ft4 = channel_of(channels, "FT4", in.ft4_freq_set[band] || ft4_listened)) {
        if (in.ft4_freq_set[band]) {
            set_number(ft4, "dial_khz", in.ft4_freq[band]);
        }
        set_bool(ft4, "listen", ft4_listened);
    }
}

}  // namespace

StationFile* station_file_new()
{
    return new StationFile{cJSON_CreateObject()};
}

StationFile* station_file_parse(const std::string& text)
{
    cJSON* root = cJSON_ParseWithLength(text.data(), text.size());
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return nullptr;
    }
    return new StationFile{root};
}

void station_file_free(StationFile* file)
{
    if (file) {
        cJSON_Delete(file->root);
        delete file;
    }
}

const char* station_radio_section(int radio)
{
    return radio == kStationRadioHl2 ? "hl2" : "qmx";
}

bool station_file_has_radio(const StationFile* file, const char* radio)
{
    return file && radio && cJSON_IsObject(member(member(file->root, "radios"), radio));
}

void station_file_get(const StationFile* file, const char* radio, StationSettings* io)
{
    if (!file || !io) {
        return;
    }
    std::string text;
    const cJSON* station = member(file->root, "station");
    lines_of(text, station, kStationStrings, sizeof(kStationStrings) / sizeof(kStationStrings[0]), kStationInts,
             sizeof(kStationInts) / sizeof(kStationInts[0]), kStationBools,
             sizeof(kStationBools) / sizeof(kStationBools[0]));
    const int offset_src = word_index(kOffsetSrcWords, 3, string_of(station, "offset_src"));
    if (offset_src >= 0) {
        line_int(text, "offset_src", offset_src);
    }
    if (const char* kind = string_of(station, "radio")) {
        if (strcmp(kind, "qmx") == 0 || strcmp(kind, "hl2") == 0) {
            line(text, "radio", kind);
        }
    }

    const cJSON* section = radio ? member(member(file->root, "radios"), radio) : nullptr;
    if (cJSON_IsObject(section)) {
        const int band_sel = band_index(string_of(section, "band_sel"));
        if (band_sel >= 0) {
            line_int(text, "band_sel", band_sel);
        }
        if (const char* active = string_of(section, "active_bands")) {
            line(text, "active_bands", active);
        }
        if (const char* rx = string_of(section, "rx_bands")) {
            line(text, "rx_bands", rx);
        }
        if (const char* rx_only = string_of(section, "rx_only_bands")) {
            line(text, "rx_only_bands", rx_only);
        }
        line_int(text, "cq_band", band_index(string_of(section, "cq_band")));
        const cJSON* bands = member(section, "bands");
        const cJSON* channels = nullptr;
        cJSON_ArrayForEach(channels, bands)
        {
            const int band = band_index(channels->string);
            if (band >= 0) {
                band_lines(text, band, channels);
            }
        }
        const cJSON* amp = member(section, "amp");
        lines_of(text, amp, nullptr, 0, nullptr, 0, kAmpBools, sizeof(kAmpBools) / sizeof(kAmpBools[0]));
        const cJSON* delay = member(amp, "tx_min_delay_ms");
        if (cJSON_IsNumber(delay)) {
            line_int(text, "tx_min_delay_ms", delay->valueint);
        }
        const int ptt = word_index(kAmpPttWords, 3, string_of(amp, "ptt"));
        if (ptt >= 0) {
            line_int(text, "amp_ptt", ptt);
        }
        // A section says its own power or has the default: never the level the last radio was left at. A value
        // that is not one of the levels is dropped by station_parse(), which leaves the default.
        line_int(text, "hl2_power_mw", kStationHl2PowerDefaultMw);
        const cJSON* power = member(section, "tx_power_mw");
        if (cJSON_IsNumber(power)) {
            line_int(text, "hl2_power_mw", power->valueint);
        }
    }
    station_parse(text, io);
}

void station_file_put(StationFile* file, const char* radio, const StationSettings& in, const char* written_by)
{
    if (!file || !radio) {
        return;
    }
    cJSON* root = file->root;
    set_string(root, "app", MICROFT8_APP_NAME);
    if (!cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(root, "format"))) {
        set_number(root, "format", kFormat);  // a newer build's number stays: this build did not make it older
    }
    set_string(root, "written_by", written_by ? written_by : "");

    cJSON* station = object_in(root, "station");
    set_string(station, "call", in.call);
    set_string(station, "grid", in.grid);
    set_string(station, "comment1", in.comment1);
    set_string(station, "act_refs", in.act_refs);
    set_string(station, "radio", station_radio_section(in.radio));
    set_string(station, "cq_mod", in.cq_mod);
    set_bool(station, "skip_tx1", in.skip_tx1);
    set_number(station, "tries", in.tries);
    set_number(station, "cq_tries", in.cq_tries);
    set_string(station, "offset_src", kOffsetSrcWords[in.offset_src >= 0 && in.offset_src <= 2 ? in.offset_src : 0]);
    set_number(station, "offset_hz", in.offset_hz);
    set_number(station, "gps_baud", in.gps_baud);
    set_string(station, "qrz_key", in.qrz_key);
    set_string(station, "qrz_book", in.qrz_book);
    set_string(station, "qrz_live", in.qrz_live);
    set_string(station, "dist_unit", in.dist_unit);
    set_bool(station, "show_bearing", in.show_bearing);
    set_bool(station, "queue_marks", in.queue_marks);
    set_bool(station, "worked_marks", in.worked_marks);
    set_bool(station, "heard_marks", in.heard_marks);
    set_bool(station, "show_sent", in.show_sent);
    set_bool(station, "pskr_report", in.pskr_report);

    cJSON* section = object_in(object_in(root, "radios"), radio);
    if (in.band_sel >= 0 && in.band_sel < kStationBandCount) {
        set_string(section, "band_sel", kStationBandNames[in.band_sel]);
    }
    set_string(section, "active_bands", in.active_bands);
    set_string(section, "rx_bands", in.rx_bands);
    set_string(section, "rx_only_bands", station_rx_only_bands_text(in));
    // The CQ band by name, as band_sel is; none while it is the operating band.
    set_string(section, "cq_band", in.cq_band >= 0 && in.cq_band < kStationBandCount ? kStationBandNames[in.cq_band] : "");
    cJSON* bands = object_in(section, "bands");
    for (int band = 0; band < kStationBandCount; ++band) {
        put_band(bands, band, in);
    }
    cJSON* amp = object_in(section, "amp");
    set_bool(amp, "on", in.amp);
    set_number(amp, "tx_min_delay_ms", in.tx_min_delay_ms);
    set_bool(amp, "swr_guard", in.amp_swr_guard);
    set_string(amp, "ptt", kAmpPttWords[in.amp_ptt >= 0 && in.amp_ptt <= 2 ? in.amp_ptt : 0]);
    set_bool(amp, "prime_on_band_change", in.amp_prime_on_band_change);
    if (strncmp(radio, "hl2", 3) == 0) {
        set_number(section, "tx_power_mw", in.hl2_power_mw);  // an HL2's alone: a QMX's power is set in the QMX
    }
}

std::string station_radio_section_of(int radio, const std::string& identity)
{
    std::string name;
    for (char c : identity) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' ||
                        c == '_' || c == '.' || c == '+';
        if (ok && name.size() < 32) {
            name += c;
        }
    }
    return name.empty() ? "" : std::string(station_radio_section(radio)) + ":" + name;
}

std::string station_file_section_in_use(const StationFile* file, int radio)
{
    const char* kind = station_radio_section(radio);
    const char* last = file ? string_of(member(file->root, "last_radio"), kind) : nullptr;
    return last && station_file_has_radio(file, last) ? last : kind;
}

void station_file_use_section(StationFile* file, const std::string& from, const std::string& to,
                              StationSettings* io, const StationSettings& defaults, const char* written_by)
{
    if (!file || !io || to.empty()) {
        return;
    }
    const std::string kind = to.substr(0, to.find(':'));
    const bool same_kind = from.substr(0, from.find(':')) == kind;
    cJSON* radios = object_in(file->root, "radios");
    if (station_file_has_radio(file, to.c_str())) {
        station_file_put(file, from.c_str(), *io, written_by);
        station_file_get(file, to.c_str(), io);
    } else if (same_kind && from == kind && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(radios, from.c_str()))) {
        // The unnamed section becomes this radio's: moved, with whatever it holds that this build does not know.
        cJSON_AddItemToObject(radios, to.c_str(), cJSON_DetachItemFromObjectCaseSensitive(radios, from.c_str()));
    } else {
        station_file_put(file, from.c_str(), *io, written_by);
        // A copy but for the power: an HL2 never seen starts at the bench level, whatever the last was left at.
        io->hl2_power_mw = defaults.hl2_power_mw;
        if (!same_kind) {
            const int radio = io->radio;
            StationSettings fresh = defaults;
            // What every radio shares stays as it is: only the radio's own settings start over.
            StationFile* shared = station_file_new();
            station_file_put(shared, "x", *io, written_by);
            station_file_get(shared, nullptr, &fresh);
            station_file_free(shared);
            fresh.radio = radio;
            *io = fresh;
        }
    }
    station_file_put(file, to.c_str(), *io, written_by);
    set_string(object_in(file->root, "last_radio"), kind.c_str(), to);
}

std::string station_file_text(const StationFile* file)
{
    char* printed = file ? cJSON_Print(file->root) : nullptr;
    std::string out = printed ? printed : "";
    cJSON_free(printed);
    if (!out.empty()) {
        out += '\n';
    }
    return out;
}

std::string station_file_text_masked(const StationFile* file)
{
    cJSON* copy = file ? cJSON_Duplicate(file->root, true) : nullptr;
    if (!copy) {
        return "";
    }
    cJSON* station = cJSON_GetObjectItemCaseSensitive(copy, "station");
    const cJSON* key = member(station, "qrz_key");
    if (key) {
        // Not a string: nothing this build wrote, so nothing of it is shown.
        set_string(station, "qrz_key", cJSON_IsString(key) ? station_mask_secret(key->valuestring) : "");
    }
    char* printed = cJSON_PrintUnformatted(copy);
    std::string out = printed ? printed : "";
    cJSON_free(printed);
    cJSON_Delete(copy);
    return out;
}

StationFile* station_store_load(const StationFs& fs, const StationSettings& defaults, const char* written_by,
                                StationLoad* how)
{
    StationLoad unused;
    StationLoad& source = how ? *how : unused;
    std::string text;
    if (fs.read(kStationFileName, &text)) {
        if (StationFile* file = station_file_parse(text)) {
            source = StationLoad::File;
            return file;
        }
    }
    if (fs.read(kStationFileLastGood, &text)) {
        if (StationFile* file = station_file_parse(text)) {
            source = StationLoad::LastGood;
            return file;
        }
    }
    StationFile* file = station_file_new();
    source = StationLoad::Fresh;
    if (fs.read(kStationFileOld, &text) && !text.empty()) {
        StationSettings settings = defaults;
        station_parse(text, &settings);
        station_file_put(file, station_radio_section(settings.radio), settings, written_by);
        // Station.txt goes only once station.json is on flash, so a failed write converts again next start.
        if (station_store_save(fs, file)) {
            fs.remove(kStationFileOld);
        }
        source = StationLoad::Converted;
    }
    return file;
}

bool station_store_save(const StationFs& fs, const StationFile* file)
{
    const std::string text = station_file_text(file);
    if (text.empty()) {
        return false;
    }
    std::string current;
    if (fs.read(kStationFileName, &current)) {
        StationFile* parsed = station_file_parse(current);
        if (parsed) {
            station_file_free(parsed);
            fs.rename(kStationFileName, kStationFileLastGood);
        }
    }
    return fs.write_atomic(kStationFileName, text);
}

bool station_store_clear(const StationFs& fs)
{
    bool ok = true;
    for (const char* name : {kStationFileName, kStationFileLastGood, kStationFileOld}) {
        std::string text;
        if (fs.read(name, &text) && !fs.remove(name)) {
            ok = false;
        }
    }
    return ok;
}
