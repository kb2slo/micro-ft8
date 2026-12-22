#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "adif_logger.h"
#include "host_mocks.h"
#include "qso_log_store.h"

// adif_logger.cpp logs into the station's QSO log (qso_log_store_add()) and reads rtc_now_ms()
// (host_mocks.o, linked below). The log is stood in for here, recording each record it is handed so the
// test can inspect the actual line.
static std::vector<std::string> g_appended;
bool qso_log_store_ready() { return true; }
QsoStoreStatus qso_log_store_add(const std::string& record, uint32_t* id_out) {
    g_appended.push_back(record);
    if (id_out) *id_out = (uint32_t)g_appended.size();
    return QsoStoreStatus::OK;
}

static int g_fails = 0;

static void expect_true(bool cond, const char* msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static void expect_contains(const std::string& haystack, const char* needle, const char* msg) {
    if (haystack.find(needle) == std::string::npos) {
        fprintf(stderr, "FAIL: %s (wanted '%s' in '%s')\n", msg, needle, haystack.c_str());
        ++g_fails;
    }
}

int main() {
    // adif_log_entry() is what replaces both boards' separate log_adif_entry()
    // (main/main.cpp, poe_p4/main/porta_host.cpp): it must expand the
    // "/Radio"/"/Grid" comment macros on *both* boards now -- previously the
    // P4 skipped this entirely (a confirmed drift).
    {
        g_appended.clear();
        AdifStationSnapshot station;
        station.call = "KB2SLO";
        station.my_gridsquare = "FN30";
        station.mode = "FT8";
        station.freq_mhz = "14.074";
        station.raw_comment = "TNX /Radio /Grid";
        station.radio_name = "QMX";
        station.grid_for_macro = "FN31";
        AdifLoggerDedupe dedupe;
        expect_true(adif_log_entry("K1ABC", "FN42", -8, -12, station, &dedupe),
                    "adif_log_entry succeeds");
        expect_true(g_appended.size() == 1, "one record appended");
        expect_contains(g_appended[0], "<comment:12>TNX QMX FN31 ", "both macros expanded");
    }

    // A comment with no macros passes through unchanged -- the substitution
    // is a no-op find, not something that corrupts ordinary text.
    {
        g_appended.clear();
        AdifStationSnapshot station;
        station.call = "KB2SLO";
        station.my_gridsquare = "FN30";
        station.mode = "FT8";
        station.freq_mhz = "14.074";
        station.raw_comment = "MicroFT8";
        station.radio_name = "QMX";
        station.grid_for_macro = "FN31";
        AdifLoggerDedupe dedupe;
        expect_true(adif_log_entry("N0CALL", "EM12", -5, -9, station, &dedupe),
                    "adif_log_entry succeeds with a plain comment");
        expect_contains(g_appended[0], "<comment:8>MicroFT8 ", "plain comment unchanged");
    }

    // A portable or foreign-prefixed call is logged as received, with its own grid: the suffix
    // is a different operating location, and LoTW/QRZ matching wants the call as sent.
    {
        g_appended.clear();
        AdifStationSnapshot station;
        station.call = "KB2SLO";
        station.my_gridsquare = "FN30";
        station.mode = "FT8";
        station.freq_mhz = "14.074";
        station.raw_comment = "";
        station.radio_name = "QMX";
        station.grid_for_macro = "FN31";
        AdifLoggerDedupe dedupe;
        expect_true(adif_log_entry("K1ABC/2", "FN32", -3, -7, station, &dedupe), "a /2 call is logged");
        expect_contains(g_appended[0], "<call:7>K1ABC/2 ", "the /2 stays in CALL");
        expect_contains(g_appended[0], "<gridsquare:4>FN32 ", "its own grid is kept");
        expect_true(adif_log_entry("PJ4/K1ABC", "FK52", -3, -7, station, &dedupe), "a prefixed call is logged");
        expect_contains(g_appended[1], "<call:9>PJ4/K1ABC ", "the prefix stays in CALL");
    }

    // BAND gets a unit and upper case (POTA requires "20M", this app's own
    // band names are "20m"); act_refs splits by program into
    // MY_POTA_REF/MY_SOTA_REF, each a bare comma list with the "POTA:"/
    // "SOTA:" prefix stripped -- the program itself is MY_SIG, derived at
    // n-fer export time (webapp), not stored per-QSO here
    // (architecture/logging.md).
    {
        g_appended.clear();
        AdifStationSnapshot station;
        station.call = "KB2SLO";
        station.my_gridsquare = "FN30";
        station.mode = "FT8";
        station.freq_mhz = "14.074";
        station.band_name = "20m";
        station.raw_comment = "";
        station.radio_name = "QMX";
        station.grid_for_macro = "FN31";
        station.act_refs = "POTA:US-1234,SOTA:W7O/CC-001,POTA:US-5678";
        AdifLoggerDedupe dedupe;
        expect_true(adif_log_entry("W1AW", "FN42", -3, -7, station, &dedupe),
                    "adif_log_entry succeeds with an activation");
        expect_contains(g_appended[0], "<band:3>20M ", "band gets a unit and upper case");
        expect_contains(g_appended[0], "<my_pota_ref:15>US-1234,US-5678 ", "both POTA refs, program prefix stripped");
        expect_contains(g_appended[0], "<my_sota_ref:10>W7O/CC-001 ", "the SOTA ref, program prefix stripped");
    }

    // No activation (empty act_refs) and no configured band both omit their
    // tags entirely -- same "unknown fields aren't written as zero-length
    // tags" convention gridsquare/comment already use.
    {
        g_appended.clear();
        AdifStationSnapshot station;
        station.call = "KB2SLO";
        station.my_gridsquare = "FN30";
        station.mode = "FT8";
        station.freq_mhz = "14.074";
        station.raw_comment = "";
        station.radio_name = "QMX";
        station.grid_for_macro = "FN31";
        AdifLoggerDedupe dedupe;
        expect_true(adif_log_entry("K9ZZZ", "EM10", -1, -2, station, &dedupe),
                    "adif_log_entry succeeds with no activation");
        expect_true(g_appended[0].find("<band:") == std::string::npos, "no band tag when unset");
        expect_true(g_appended[0].find("my_pota_ref") == std::string::npos, "no my_pota_ref tag when empty");
        expect_true(g_appended[0].find("my_sota_ref") == std::string::npos, "no my_sota_ref tag when empty");
    }

    // "/Radio" names the radio as it names itself: the first word of its band version, so a QMX+
    // logs as one; "QMX" before one has been read; "HL2" for an HL2, which reports no model.
    expect_true(adif_radio_name(false, "QMX 60-15m") == "QMX", "a QMX");
    expect_true(adif_radio_name(false, "QMX+ 160-6m") == "QMX+", "a QMX+");
    expect_true(adif_radio_name(false, "") == "QMX", "a QMX not read yet");
    expect_true(adif_radio_name(false, nullptr) == "QMX", "no model at all");
    expect_true(adif_radio_name(false, "QMX") == "QMX", "a model of one word");
    expect_true(adif_radio_name(true, "") == "HL2", "an HL2 logs as one, not as a QMX");
    expect_true(adif_radio_name(true, "QMX 60-15m") == "HL2", "whatever a QMX read before said");

    // With the clock unset the QSO would be dated in 1970: it is not logged, and once the clock is set it is.
    {
        g_appended.clear();
        AdifStationSnapshot station;
        station.call = "KB2SLO";
        station.my_gridsquare = "FN30";
        station.mode = "FT8";
        station.freq_mhz = "14.074";
        mock_clock_set_valid(false);
        expect_true(!adif_log_entry("W9XY", "EN52", -5, -7, station, nullptr), "unset clock: not logged");
        expect_true(g_appended.empty(), "and nothing reaches the log");
        mock_clock_set_valid(true);
        expect_true(adif_log_entry("W9XY", "EN52", -5, -7, station, nullptr) && g_appended.size() == 1,
                    "set clock: logged");
    }

    if (g_fails) {
        fprintf(stderr, "%d FAIL(s)\n", g_fails);
        return 1;
    }
    printf("PASS: adif_log_entry expands comment macros the same way on both boards\n");
    return 0;
}
