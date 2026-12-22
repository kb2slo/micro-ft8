// station.json: the settings round trip through the file, a member this build does not know is kept,
// a save survives a power cut at every step, a file that does not parse falls back to the last-good
// copy, and a Station.txt is converted once (components/station/station_file.cpp).
#include <cstdio>
#include <map>
#include <string>

#include "station_file.h"

static int g_fails = 0;

#define CHECK(cond, msg)                                        \
    do {                                                        \
        if (!(cond)) {                                          \
            fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); \
            ++g_fails;                                          \
        }                                                       \
    } while (0)

// Flash, in memory. g_ops_left counts the operations still to succeed: at 0 the power is cut, and
// every later one fails and changes nothing.
static std::map<std::string, std::string> g_files;
static int g_ops_left = -1;  // -1: no cut

static bool op_runs()
{
    if (g_ops_left == 0) {
        return false;
    }
    if (g_ops_left > 0) {
        --g_ops_left;
    }
    return true;
}

static bool fs_read(const char* name, std::string* out)
{
    const auto it = g_files.find(name);
    if (it == g_files.end()) {
        return false;
    }
    *out = it->second;
    return true;
}

static bool fs_write_atomic(const char* name, const std::string& content)
{
    if (!op_runs()) {
        return false;
    }
    g_files[name] = content;
    return true;
}

static bool fs_rename(const char* from, const char* to)
{
    if (!op_runs() || !g_files.count(from)) {
        return false;
    }
    g_files[to] = g_files[from];
    g_files.erase(from);
    return true;
}

static bool fs_remove(const char* name)
{
    return op_runs() && g_files.erase(name) > 0;
}

static const StationFs kFs = {fs_read, fs_write_atomic, fs_rename, fs_remove};

// `s` listens to band `band`'s standard FT8 alone.
static void put_on(StationSettings& s, int band)
{
    station_parse("channels=" + station_channel_token(false, kStationFt8DefaultKhz[band]) + "\n", &s);
}

// The defaults the firmware seeds before it reads the file (porta_host.cpp), in small.
static StationSettings defaults()
{
    StationSettings s;
    station_settings_init(&s);
    s.call = "YOURCALL";
    s.grid = "CM97";
    put_on(s, 1);
    s.offset_hz = 1500;
    s.tries = 5;
    s.cq_tries = 10;
    s.active_bands = "80 40 20";
    return s;
}

// A station with every setting off its default.
static StationSettings busy()
{
    StationSettings s = defaults();
    station_parse("call=kb2slo\ngrid=EM10dk\ncomment1=QMX 5W\nact_refs=pota:us-1234,SOTA:W7O/CC-001\n"
                  "cq_mod=POTA\nskiptx1=1\ntries=7\ncq_tries=42\noffset=1234\noffset_src=2\ngps_baud=9600\n"
                  "qrz_key=ABCD-1234-EF56-7890\nqrz_book=KB2SLO\nqrz_live=20261207\ndist_unit=mi\n"
                  "show_bearing=1\nqueue_marks=0\nworked_marks=0\nheard_marks=0\nshow_sent=0\npskr_report=1\n"
                  "channels=FT8@14074 FT4@14083.5 FT4@21140 FT8@7075 FT4@7047.5\nactive_bands=40 20 15\n"
                  "rx_only_bands=15\namp=1\ntx_min_delay_ms=200\namp_swr_guard=1\namp_ptt=1\n"
                  "amp_prime_on_band_change=1\n",
                  &s);
    return s;
}

// The settings as CONFIG lines: equal lines are equal settings.
static std::string lines(const StationSettings& s)
{
    return station_serialize(s);
}

static StationSettings load(StationLoad* how = nullptr)
{
    StationSettings s = defaults();
    StationFile* file = station_store_load(kFs, defaults(), "test", how);
    station_file_get(file, station_radio_section(s.radio), &s);
    station_file_free(file);
    return s;
}

static bool save(const StationSettings& s)
{
    StationFile* file = station_store_load(kFs, defaults(), "test", nullptr);
    station_file_put(file, station_radio_section(s.radio), s, "test");
    const bool ok = station_store_save(kFs, file);
    station_file_free(file);
    return ok;
}

int main()
{
    // Every setting comes back from the file's text as it went in.
    {
        const StationSettings in = busy();
        StationFile* file = station_file_new();
        station_file_put(file, "qmx", in, "b1 (abc1234)");
        const std::string text = station_file_text(file);
        station_file_free(file);

        StationFile* back = station_file_parse(text);
        CHECK(back != nullptr, "the file's own text parses");
        StationSettings out = defaults();
        station_file_get(back, "qmx", &out);
        CHECK(lines(out) == lines(in), "every setting round trips");
        CHECK(station_file_has_radio(back, "qmx") && !station_file_has_radio(back, "hl2"), "one section");
        station_file_free(back);

        // What a person reading a report sees: the app, the build, words and band names.
        CHECK(text.find("\"app\":\t\"micro-FT8\"") != std::string::npos, "names the app");
        CHECK(text.find("\"format\":\t1") != std::string::npos, "names its format");
        CHECK(text.find("\"written_by\":\t\"b1 (abc1234)\"") != std::string::npos, "names the build");
        CHECK(text.find("\"offset_src\":\t\"rx\"") != std::string::npos, "offset source is a word");
        CHECK(text.find("\"ptt\":\t\"ground\"") != std::string::npos, "amp keying is a word");
        CHECK(text.find("\"channels\":\t\"FT8@14074 FT4@14083.5 FT8@7075 FT4@7047.5 FT4@21140\"") != std::string::npos,
              "the channels are the wire's list, normalized");
        CHECK(text.find("band_sel") == std::string::npos && text.find("rx_bands") == std::string::npos &&
                  text.find("cq_band") == std::string::npos && text.find("\"bands\"") == std::string::npos,
              "and nothing else says what is listened to");
        CHECK(text.find("\"radio\":\t\"qmx\"") != std::string::npos, "the radio is named");
        CHECK(text.find("14083.5") != std::string::npos, "an FT4 dial keeps its half kHz");
    }

    // An empty file, and a missing section, leave the caller's defaults.
    {
        StationFile* file = station_file_new();
        StationSettings s = defaults();
        station_file_get(file, "qmx", &s);
        CHECK(lines(s) == lines(defaults()), "an empty file changes nothing");
        station_file_free(file);
    }

    // Each radio has its own section; what every radio shares is read whichever is asked for.
    {
        StationSettings qmx = busy();
        StationFile* file = station_file_new();
        station_file_put(file, "qmx", qmx, "t");
        StationSettings hl2 = qmx;
        hl2.radio = kStationRadioHl2;
        put_on(hl2, 9);
        hl2.active_bands = "10";
        hl2.amp = false;
        hl2.call = "N0CALL";
        station_file_put(file, "hl2", hl2, "t");

        StationSettings a = defaults(), b = defaults();
        station_file_get(file, "qmx", &a);
        station_file_get(file, "hl2", &b);
        CHECK(station_radio_band(a) == 5 && a.active_bands == "40 20 15" && a.amp, "the QMX's section is its own");
        CHECK(station_radio_band(b) == 9 && b.active_bands == "10" && !b.amp, "the HL2's section is its own");
        CHECK(a.call == "N0CALL" && b.call == "N0CALL", "the call is the station's, not a radio's");

        // A radio with no section keeps what the caller holds: it starts from the last radio's.
        StationSettings c = a;
        station_file_get(file, "other", &c);
        CHECK(station_radio_band(c) == 5 && c.active_bands == "40 20 15", "no section: the caller's settings stand");
        station_file_free(file);
    }

    // An HL2's power goes with its section: the first HL2 to say who it is keeps the level set before it had, a
    // second one never seen starts at the bench level, and each has its own from then on.
    {
        StationFile* file = station_file_new();
        StationSettings s = defaults();
        s.radio = kStationRadioHl2;
        put_on(s, 9);
        s.hl2_power_mw = 2000;
        station_file_put(file, "hl2", s, "t");
        station_file_use_section(file, "hl2", "hl2:AAA", &s, defaults(), "t");
        CHECK(s.hl2_power_mw == 2000 && station_radio_band(s) == 9, "the first HL2 to say who it is keeps its power");
        station_file_use_section(file, "hl2:AAA", "hl2:BBB", &s, defaults(), "t");
        CHECK(station_radio_band(s) == 9, "a second HL2 starts as a copy of the first");
        CHECK(s.hl2_power_mw == kStationHl2PowerDefaultMw, "but at the bench level, not the first one's power");
        s.hl2_power_mw = 100;
        station_file_use_section(file, "hl2:BBB", "hl2:AAA", &s, defaults(), "t");
        CHECK(s.hl2_power_mw == 2000, "and the first has its own back");
        station_file_use_section(file, "hl2:AAA", "hl2:BBB", &s, defaults(), "t");
        CHECK(s.hl2_power_mw == 100, "as has the second");
        station_file_free(file);
    }

    // An HL2's power is its section's own (docs/architecture/hl2.md, Transmit): a QMX's section holds none, and an
    // HL2's that does not say, or says a level that is not one, has the default, whatever the caller held.
    {
        StationSettings hl2 = defaults();
        hl2.radio = kStationRadioHl2;
        hl2.hl2_power_mw = 500;
        StationFile* file = station_file_new();
        station_file_put(file, "hl2:001c", hl2, "t");
        station_file_put(file, "qmx", hl2, "t");
        const std::string text = station_file_text(file);
        CHECK(text.find("\"tx_power_mw\":\t500") != std::string::npos, "the HL2's section holds its power");
        CHECK(text.find("tx_power_mw") == text.rfind("tx_power_mw"), "and a QMX's holds none");
        StationSettings back = defaults();
        station_file_get(file, "hl2:001c", &back);
        CHECK(back.hl2_power_mw == 500, "the power reads back");
        station_file_free(file);

        for (const char* section : {"{\"channels\":\"FT8@14074\"}", "{\"tx_power_mw\":750}", "{\"tx_power_mw\":\"5000\"}"}) {
            StationFile* other = station_file_parse(std::string("{\"radios\":{\"hl2:b\":") + section + "}}");
            StationSettings held = hl2;  // 500 mW, as the radio before was left
            station_file_get(other, "hl2:b", &held);
            CHECK(held.hl2_power_mw == kStationHl2PowerDefaultMw, "a section that names no level has the default");
            station_file_free(other);
        }
    }

    // A section's name from what a radio says of itself.
    CHECK(station_radio_section_of(kStationRadioQmx, "0123-ABCD") == "qmx:0123-ABCD", "an identity names a section");
    CHECK(station_radio_section_of(kStationRadioQmx, "QMX+ 160-6m") == "qmx:QMX+160-6m", "cut down to a name's letters");
    CHECK(station_radio_section_of(kStationRadioHl2, "00:1c:c0:a2:13:dd") == "hl2:001cc0a213dd", "a MAC too");
    CHECK(station_radio_section_of(kStationRadioQmx, std::string(80, 'a')).size() == 4 + 32, "and no longer than 32");
    CHECK(station_radio_section_of(kStationRadioQmx, "").empty() && station_radio_section_of(kStationRadioQmx, "?;").empty(),
          "nothing usable names none");

    // Two radios of a kind, and the other kind: each keeps its own bands and amplifier settings.
    {
        StationFile* file = station_file_new();
        StationSettings s = busy();  // set up before any radio said who it is: 20 m, amp on
        station_file_put(file, "qmx", s, "t");
        CHECK(station_file_section_in_use(file, kStationRadioQmx) == "qmx", "before a radio is known: the kind's section");

        // The first QMX to say who it is takes the unnamed section over.
        station_file_use_section(file, "qmx", "qmx:AAA", &s, defaults(), "t");
        CHECK(station_radio_band(s) == 5 && s.amp, "the first radio keeps the settings in force");
        CHECK(station_file_has_radio(file, "qmx:AAA") && !station_file_has_radio(file, "qmx"), "under its own name");
        CHECK(station_file_section_in_use(file, kStationRadioQmx) == "qmx:AAA", "and is the last radio of its kind");

        // A second QMX starts as a copy of the first, then goes its own way.
        station_file_use_section(file, "qmx:AAA", "qmx:BBB", &s, defaults(), "t");
        CHECK(station_radio_band(s) == 5 && s.active_bands == "40 20 15" && s.amp, "a second radio starts from the last one's");
        put_on(s, 0);
        s.active_bands = "160 80";
        s.amp = false;
        station_file_use_section(file, "qmx:BBB", "qmx:AAA", &s, defaults(), "t");
        CHECK(station_radio_band(s) == 5 && s.active_bands == "40 20 15" && s.amp, "the first radio's are as it left them");
        station_file_use_section(file, "qmx:AAA", "qmx:BBB", &s, defaults(), "t");
        CHECK(station_radio_band(s) == 0 && s.active_bands == "160 80" && !s.amp, "and the second's as it left them");
        CHECK(station_file_section_in_use(file, kStationRadioQmx) == "qmx:BBB", "the last one attached is named");

        // The other kind, never seen: its own settings start from the defaults, the shared ones stay.
        s.call = "K1ABC";
        s.radio = kStationRadioHl2;  // CONFIG has just set radio=hl2
        station_file_use_section(file, "qmx:BBB", station_file_section_in_use(file, kStationRadioHl2), &s, defaults(), "t");
        CHECK(station_radio_band(s) == station_radio_band(defaults()) && s.active_bands == defaults().active_bands && !s.amp,
              "another kind of radio starts from the defaults");
        CHECK(s.call == "K1ABC" && s.radio == kStationRadioHl2 && s.tries == 7, "what every radio shares stays");
        put_on(s, 9);
        s.radio = kStationRadioQmx;
        station_file_use_section(file, "hl2", station_file_section_in_use(file, kStationRadioQmx), &s, defaults(), "t");
        CHECK(station_radio_band(s) == 0 && s.active_bands == "160 80", "back to the QMX last in use");
        s.radio = kStationRadioHl2;
        station_file_use_section(file, "qmx:BBB", station_file_section_in_use(file, kStationRadioHl2), &s, defaults(), "t");
        CHECK(station_radio_band(s) == 9, "and the HL2's are as it left them");

        // The file says which, through a save and a start.
        const std::string text = station_file_text(file);
        station_file_free(file);
        StationFile* back = station_file_parse(text);
        CHECK(station_file_section_in_use(back, kStationRadioQmx) == "qmx:BBB" &&
                  station_file_section_in_use(back, kStationRadioHl2) == "hl2",
              "the last radio of each kind is read back");
        // A last radio whose section is gone falls back to the kind's.
        StationFile* odd = station_file_parse("{\"last_radio\":{\"qmx\":\"qmx:GONE\"},\"radios\":{\"qmx\":{}}}");
        CHECK(station_file_section_in_use(odd, kStationRadioQmx) == "qmx", "a named radio with no section is not used");
        station_file_free(odd);
        station_file_free(back);
    }

    // Members this build does not know are kept through a rewrite, wherever they are.
    {
        StationFile* file = station_file_parse(
            "{\"format\":2,\"later\":{\"x\":1},\"station\":{\"call\":\"K1ABC\",\"new_pref\":\"keep\"},"
            "\"radios\":{\"qmx\":{\"if_trim_hz\":-12,\"channels\":\"FT8@14074 FT4@14080\","
            "\"bands\":{\"20m\":[{\"mode\":\"JS8\",\"dial_khz\":14078}]}},"
            "\"qmx:other\":{\"channels\":\"FT8@7074\"}}}");
        CHECK(file != nullptr, "a newer file parses");
        StationSettings s = defaults();
        station_file_get(file, "qmx", &s);
        CHECK(s.call == "K1ABC", "what this build knows is read from a newer file");
        CHECK(station_channels_text(s) == "FT8@14074 FT4@14080",
              "the channels are read");
        station_parse("channels=FT8@14075 FT4@14080\n", &s);
        station_file_put(file, "qmx", s, "t");
        const std::string text = station_file_text(file);
        station_file_free(file);
        CHECK(text.find("\"format\":\t2") != std::string::npos, "a newer format's number stays");
        CHECK(text.find("\"later\"") != std::string::npos, "an unknown member at the top stays");
        CHECK(text.find("\"new_pref\":\t\"keep\"") != std::string::npos, "an unknown shared setting stays");
        CHECK(text.find("\"if_trim_hz\":\t-12") != std::string::npos, "an unknown radio setting stays");
        CHECK(text.find("JS8") != std::string::npos, "an unknown member of a section stays");
        CHECK(text.find("\"qmx:other\"") != std::string::npos, "another radio's section stays");
        CHECK(text.find("\"channels\":\t\"FT8@14075 FT4@14080\"") != std::string::npos, "the list is changed in place");
    }

    // A value CONFIG would not take leaves the default, and does not cost the members beside it.
    {
        StationFile* file = station_file_parse(
            "{\"station\":{\"call\":\"K1ABC\",\"grid\":\"nowhere\",\"tries\":0,\"dist_unit\":\"furlongs\","
            "\"offset_src\":\"sideways\",\"comment1\":\"a\\nchannels=FT8@7074\",\"skip_tx1\":\"yes\"},"
            "\"radios\":{\"qmx\":{\"channels\":\"FT8@27000\",\"amp\":{\"tx_min_delay_ms\":9000,\"ptt\":7}},"
            "\"qmx:b\":{\"channels\":[\"FT8@14074\"]}}}");
        StationSettings s = defaults();
        station_file_get(file, "qmx", &s);
        station_file_free(file);
        StationSettings want = defaults();
        want.call = "K1ABC";
        CHECK(lines(s) == lines(want), "a bad value keeps its default and no other");
        StationFile* other = station_file_parse("{\"radios\":{\"qmx:b\":{\"channels\":[\"FT8@14074\"]}}}");
        StationSettings t = defaults();
        station_file_get(other, "qmx:b", &t);
        station_file_free(other);
        CHECK(lines(t) == lines(defaults()), "channels that are not a string are not read");
    }

    // For a reader who is not the station: one line, the QRZ key masked, the file itself untouched.
    {
        StationFile* file = station_file_new();
        station_file_put(file, "qmx", busy(), "t");
        const std::string masked = station_file_text_masked(file);
        CHECK(masked.find("ABCD-1234") == std::string::npos, "the key is not in the masked text");
        CHECK(masked.find("\"qrz_key\":\"xxxxxxxxxxxxxxx7890\"") != std::string::npos, "its last four are");
        CHECK(masked.find('\n') == std::string::npos, "on one line");
        CHECK(masked.find("\"call\":\"KB2SLO\"") != std::string::npos, "the rest is as saved");
        CHECK(station_file_text(file).find("ABCD-1234-EF56-7890") != std::string::npos, "the file keeps the key");
        StationFile* back = station_file_parse(masked);
        CHECK(back != nullptr, "the masked text is a file");
        station_file_free(back);
        station_file_free(file);

        // A key that is not a string is nothing this build wrote: none of it is shown.
        StationFile* odd = station_file_parse("{\"station\":{\"qrz_key\":[\"SECRET-KEY-1\"]}}");
        CHECK(station_file_text_masked(odd).find("SECRET") == std::string::npos, "an odd key is not shown");
        station_file_free(odd);
    }

    // Not a station.json at all.
    CHECK(station_file_parse("") == nullptr, "empty text is not a file");
    CHECK(station_file_parse("call=K1ABC\n") == nullptr, "Station.txt's lines are not a file");
    CHECK(station_file_parse("[1,2]") == nullptr, "a list is not a file");
    CHECK(station_file_parse("{\"station\":{\"call\":\"K1A") == nullptr, "a file cut short is not a file");

    // Nothing saved yet.
    {
        g_files.clear();
        StationLoad how = StationLoad::File;
        const StationSettings s = load(&how);
        CHECK(how == StationLoad::Fresh && lines(s) == lines(defaults()), "nothing saved: the defaults");
        CHECK(g_files.empty(), "reading writes nothing");
    }

    // A save, and the one before it kept as the last-good copy.
    {
        g_files.clear();
        StationSettings first = busy();
        CHECK(save(first), "the first save");
        CHECK(g_files.count(kStationFileName) && !g_files.count(kStationFileLastGood), "no copy before a second");
        StationSettings second = first;
        put_on(second, 3);
        CHECK(save(second), "the second save");
        StationLoad how = StationLoad::Fresh;
        CHECK(lines(load(&how)) == lines(second) && how == StationLoad::File, "the newest is read");

        // The file cut short, as a bad sector or a bug would leave it: the copy is read.
        g_files[kStationFileName] = g_files[kStationFileName].substr(0, 40);
        CHECK(lines(load(&how)) == lines(first) && how == StationLoad::LastGood, "a broken file reads the copy");
        // And a save from there does not put the broken file over the good copy.
        const std::string copy = g_files[kStationFileLastGood];
        StationSettings third = first;
        put_on(third, 7);
        CHECK(save(third), "a save over a broken file");
        CHECK(g_files[kStationFileLastGood] == copy, "a broken file never becomes the copy");
        CHECK(lines(load(&how)) == lines(third) && how == StationLoad::File, "and the new file is read");

        // The file gone, the copy there: the state between a save's two steps.
        g_files.erase(kStationFileName);
        CHECK(lines(load(&how)) == lines(first) && how == StationLoad::LastGood, "a missing file reads the copy");
    }

    // The power cut after each step of a save: the old settings or the new are read, never the defaults.
    {
        const StationSettings before = busy();
        StationSettings after = before;
        put_on(after, 3);
        after.call = "K1ABC";
        bool saw_old = false, saw_new = false;
        for (int cut = 0; cut <= 4; ++cut) {
            g_files.clear();
            g_ops_left = -1;
            StationSettings older = before;
            put_on(older, 9);
            save(older);
            save(before);  // a file and a last-good copy are both there
            g_ops_left = cut;
            const bool ok = save(after);
            g_ops_left = -1;
            const std::string got = lines(load());
            CHECK(got == lines(before) || got == lines(after), "a cut save reads the old settings or the new");
            CHECK(!ok || got == lines(after), "a save that says it landed did");
            saw_old = saw_old || got == lines(before);
            saw_new = saw_new || got == lines(after);
        }
        CHECK(saw_old && saw_new, "the cuts covered both outcomes");
    }

    // Station.txt is converted once, over the defaults, and then deleted.
    {
        g_files.clear();
        g_files[kStationFileOld] = lines(busy());
        StationLoad how = StationLoad::Fresh;
        CHECK(lines(load(&how)) == lines(busy()) && how == StationLoad::Converted, "Station.txt is converted");
        CHECK(g_files.count(kStationFileName) && !g_files.count(kStationFileOld), "and replaced by station.json");
        CHECK(lines(load(&how)) == lines(busy()) && how == StationLoad::File, "the next start reads station.json");

        // An HL2 station's settings land in the HL2's section.
        g_files.clear();
        g_files[kStationFileOld] = "radio=6\nchannels=FT8@28074\ncall=K1ABC\n";
        StationFile* file = station_store_load(kFs, defaults(), "test", &how);
        CHECK(station_file_has_radio(file, "hl2") && !station_file_has_radio(file, "qmx"), "by its radio");
        station_file_free(file);

        // The write fails: Station.txt stays, to be converted at the next start.
        g_files.clear();
        g_files[kStationFileOld] = lines(busy());
        g_ops_left = 0;
        CHECK(lines(load(&how)) == lines(busy()) && how == StationLoad::Converted, "converted in memory");
        g_ops_left = -1;
        CHECK(g_files.count(kStationFileOld) && !g_files.count(kStationFileName), "Station.txt kept for next time");

        // Once station.json is there, a Station.txt left behind is not read.
        g_files.clear();
        save(defaults());
        g_files[kStationFileOld] = lines(busy());
        CHECK(lines(load(&how)) == lines(defaults()) && how == StationLoad::File, "station.json wins");
    }

    // A reset deletes the file and its copy, so the next start has nothing to fall back to.
    {
        g_files.clear();
        save(busy());
        save(busy());
        g_files[kStationFileOld] = "call=K1ABC\n";
        g_files["qso.jrn"] = "log";
        CHECK(station_store_clear(kFs), "the settings are cleared");
        CHECK(g_files.size() == 1 && g_files.count("qso.jrn"), "the file, its copy and Station.txt, and nothing else");
        StationLoad how = StationLoad::File;
        CHECK(lines(load(&how)) == lines(defaults()) && how == StationLoad::Fresh, "the next start is the defaults");
        CHECK(station_store_clear(kFs), "nothing to clear is not a failure");
        save(busy());
        g_ops_left = 0;
        CHECK(!station_store_clear(kFs), "a file that will not go is a failure");
        g_ops_left = -1;
    }

    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_station_file: ok\n");
    return 0;
}
