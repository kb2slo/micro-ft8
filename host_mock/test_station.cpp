#include <cstdio>
#include <cstring>
#include <string>

#include "station.h"

static int g_fails = 0;

static void fail(const char* msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    ++g_fails;
}

static void expect_true(bool cond, const char* msg)
{
    if (!cond) {
        fail(msg);
    }
}

static void expect_int(int got, int want, const char* msg)
{
    if (got != want) {
        fprintf(stderr, "FAIL: %s (got %d want %d)\n", msg, got, want);
        ++g_fails;
    }
}

static void expect_str(const std::string& got, const char* want, const char* msg)
{
    if (got != want) {
        fprintf(stderr, "FAIL: %s (got '%s' want '%s')\n", msg, got.c_str(), want);
        ++g_fails;
    }
}

static void expect_float(float got, float want, const char* msg)
{
    if (got != want) {
        fprintf(stderr, "FAIL: %s (got %f want %f)\n", msg, got, want);
        ++g_fails;
    }
}

int main()
{
    {
        StationSettings s;
        station_settings_init(&s);
        station_parse("", &s);
        expect_str(s.call, "", "empty call");
        expect_int(s.radio, 2, "default radio QMX");
        expect_int(s.gps_baud, 115200, "default gps baud");
        expect_int(s.tx_min_delay_ms, 50, "default min TX delay");
    }

    {
        StationSettings s;
        station_settings_init(&s);
        station_parse("tx_min_delay_ms=200\n", &s);
        expect_int(s.tx_min_delay_ms, 200, "min TX delay parsed");
        station_parse("tx_min_delay_ms=501\n", &s);
        expect_int(s.tx_min_delay_ms, 200, "above 500 ignored");
        station_parse("tx_min_delay_ms=-1\n", &s);
        expect_int(s.tx_min_delay_ms, 200, "negative ignored");
        station_parse("tx_min_delay_ms=0\n", &s);
        expect_int(s.tx_min_delay_ms, 0, "zero is allowed");
        station_parse("tx_min_delay_ms=abc\n", &s);
        expect_int(s.tx_min_delay_ms, 0, "non-number ignored");
        station_parse("tx_min_delay_ms=500\n", &s);
        StationSettings t;
        station_settings_init(&t);
        station_parse(station_serialize(s), &t);
        expect_int(t.tx_min_delay_ms, 500, "min TX delay round-trips");
        expect_true(station_key_known("tx_min_delay_ms"), "key known to CONFIG");
    }

    {
        StationSettings s;
        station_settings_init(&s);
        // The amplifier switch: off by default, and off, nothing an amplifier adds is in force
        // whatever is saved; on, the saved values are.
        expect_true(!s.amp, "no amplifier by default");
        expect_true(station_key_known("amp"), "amp known to CONFIG");
        station_parse("amp_swr_guard=1\namp_prime_on_band_change=1\ntx_min_delay_ms=200\n", &s);
        expect_true(!station_amp_swr_guard(s), "amp off: no SWR trip recovery though saved on");
        expect_true(!station_amp_prime_on_band_change(s), "amp off: no band-change prime though saved on");
        expect_int(station_tx_min_delay_ms(s), kStationTxMinDelayDefaultMs, "amp off: the default TX delay");
        station_parse("amp=1\n", &s);
        expect_true(s.amp && station_amp_swr_guard(s) && station_amp_prime_on_band_change(s), "amp on: the saved options are in force");
        expect_int(station_tx_min_delay_ms(s), 200, "amp on: the saved TX delay");
        {
            StationSettings a;
            station_settings_init(&a);
            station_parse(station_serialize(s), &a);
            expect_true(a.amp, "amp round-trips");
            expect_int(a.tx_min_delay_ms, 200, "and the saved delay with it");
        }
        station_parse("amp=0\n", &s);
        expect_true(!station_amp_swr_guard(s) && s.amp_swr_guard, "amp off again: kept, not in force");
        station_settings_init(&s);
        expect_true(!s.amp_swr_guard, "SWR protection recovery is off by default");
        expect_true(!s.amp_prime_on_band_change, "amp band-change prime is off by default");
        station_parse("amp_swr_guard=1\n", &s);
        expect_true(s.amp_swr_guard, "amp_swr_guard parsed");
        station_parse("amp_prime_on_band_change=1\n", &s);
        expect_true(s.amp_prime_on_band_change, "amp_prime_on_band_change parsed");
        StationSettings t;
        station_settings_init(&t);
        station_parse(station_serialize(s), &t);
        expect_true(t.amp_swr_guard, "amp_swr_guard round-trips");
        expect_true(t.amp_prime_on_band_change, "amp_prime_on_band_change round-trips");
        station_parse("amp_swr_guard=0\n", &s);
        expect_true(!s.amp_swr_guard, "and turns off");
        expect_true(station_key_known("amp_swr_guard"), "key known to CONFIG");
        // An HL2's output (docs/architecture/hl2.md, Transmit): one of a list of levels, the bench level until set.
        {
            StationSettings h;
            station_settings_init(&h);
            expect_int(h.hl2_power_mw, kStationHl2PowerDefaultMw, "HL2 power starts at the bench level");
            expect_true(station_hl2_power_ok(kStationHl2PowerDefaultMw), "which is one of the levels");
            station_parse("hl2_power_mw=500\n", &h);
            expect_int(h.hl2_power_mw, 500, "a level is taken");
            for (const char* bad : {"hl2_power_mw=750\n", "hl2_power_mw=0\n", "hl2_power_mw=-500\n", "hl2_power_mw=5001\n",
                                    "hl2_power_mw=\n", "hl2_power_mw=full\n"}) {
                station_parse(bad, &h);
                expect_int(h.hl2_power_mw, 500, "anything else keeps the level it had");
            }
            expect_true(station_key_known("hl2_power_mw"), "hl2_power_mw known to CONFIG");
            expect_true(station_serialize(h).find("hl2_power_mw") == std::string::npos, "a QMX's settings do not carry it");
            h.radio = kStationRadioHl2;
            StationSettings back;
            station_settings_init(&back);
            station_parse(station_serialize(h), &back);
            expect_int(back.hl2_power_mw, 500, "an HL2's do, and it round-trips");
            // In force: the setting under the build's cap, on a level. A build that does not transmit has none.
            h.hl2_power_mw = 5000;
            expect_int(station_hl2_power_in_force(h, 5000), 5000, "full power under a full cap");
            expect_int(station_hl2_power_in_force(h, 500), 500, "a setting over the cap is brought down to it");
            expect_int(station_hl2_power_in_force(h, 750), 500, "to the level under a cap that is not one");
            expect_int(station_hl2_power_in_force(h, 0), 0, "and a build that does not transmit asks for nothing");
            h.hl2_power_mw = 100;
            expect_int(station_hl2_power_in_force(h, 5000), 100, "a setting under the cap stands");
            // A write: refused, not brought down, so Settings shows what the HL2 is asked for.
            expect_true(station_hl2_power_refusal("500", kStationRadioHl2, 5000) == nullptr, "a level under the cap is taken");
            expect_true(station_hl2_power_refusal("5000", kStationRadioHl2, 5000) == nullptr, "and one at it");
            expect_true(station_hl2_power_refusal("1000", kStationRadioHl2, 500) != nullptr, "one over it is refused");
            expect_true(station_hl2_power_refusal("750", kStationRadioHl2, 5000) != nullptr, "so is a value that is not a level");
            for (const char* bad : {"", "500 ", "500mW", "0.5", "-500", "99999999999999999999"}) {
                expect_true(station_hl2_power_refusal(bad, kStationRadioHl2, 5000) != nullptr, "and one that is not a number");
            }
            expect_true(station_hl2_power_refusal("500", kStationRadioQmx, 5000) != nullptr, "a QMX has no such setting");
            expect_true(station_hl2_power_refusal("2", kStationRadioHl2, 0) != nullptr, "nor has a build that does not transmit");
            int last = 0;
            for (int level : kStationHl2PowerMw) {
                expect_true(level > last && level <= 5000, "the levels rise, to the HL2's 5 W");
                last = level;
            }
        }
        expect_true(s.amp_ptt == kStationAmpPttNone, "amp PTT keying is none by default");
        station_parse("amp_ptt=1\n", &s);
        expect_true(s.amp_ptt == kStationAmpPttGround, "amp_ptt=1 is TX PTT grounded");
        StationSettings p;
        station_settings_init(&p);
        station_parse(station_serialize(s), &p);
        expect_true(p.amp_ptt == kStationAmpPttGround, "amp_ptt round-trips");
        station_parse("amp_ptt=2\n", &s);
        expect_true(s.amp_ptt == kStationAmpPtt5v, "amp_ptt=2 is TX PTT +5V");
        station_parse("amp_ptt=7\n", &s);
        expect_true(s.amp_ptt == kStationAmpPttNone, "an unknown amp_ptt reads as none");
        expect_true(station_key_known("amp_ptt"), "amp_ptt known to CONFIG");
        station_parse("amp_prime_on_band_change=0\n", &s);
        expect_true(!s.amp_prime_on_band_change, "amp prime turns off");
        expect_true(station_key_known("amp_prime_on_band_change"), "amp prime key known to CONFIG");
    }

    {
        // The HL2 (row mg9c, docs/roadmap/hl2-support.md): by name, as the bench sets it, and by the number CONFIG carries.
        StationSettings s;
        station_settings_init(&s);
        station_parse("radio=hl2\n", &s);
        expect_int(s.radio, kStationRadioHl2, "radio HL2 by name");
        station_settings_init(&s);
        station_parse("radio=6\n", &s);
        expect_int(s.radio, kStationRadioHl2, "radio HL2 as stored");
        station_settings_init(&s);
        station_parse("radio=7\n", &s);
        expect_int(s.radio, kStationRadioQmx, "an unknown radio is the QMX");
    }

    {
        StationSettings s;
        station_settings_init(&s);
        station_parse(
            "call= kb2slo\n"
            "grid=fn30pr\n"
            "date=2026-08-19\n"
            "time=18:04:01\n"
            "rtc_comp=120\n"
            "rtc_sleep_epoch=1735689600\n"
            "channels=FT8@14075\n"
            "radio=QDX\n"
            "cq_mod= dx\n"
            "beacon=1\n"
            "unknown_key=nope\n",
            &s);
        expect_str(s.call, "KB2SLO", "call upper");
        expect_str(s.grid, "FN30pr", "grid maidenhead");
        expect_float(s.band_freq[5], 14075.0f, "channels sets 20 m's FT8 dial");
        expect_int(s.radio, 2, "radio=QDX reads as the QMX: no QDX backend");
        expect_str(s.cq_mod, "DX", "cq_mod trimmed and upper");
        {
            const std::string text = station_serialize(s);
            expect_true(text.find("date=") == std::string::npos, "old date= not rewritten");
            expect_true(text.find("time=") == std::string::npos, "old time= not rewritten");
            expect_true(text.find("rtc_comp=") == std::string::npos, "old rtc_comp not rewritten");
            expect_true(text.find("rtc_sleep_epoch=") == std::string::npos,
                        "old rtc_sleep_epoch not rewritten");
        }
    }

    {
        // The CQ's modifier: what a standard message can carry between CQ and
        // the call. The same vectors hold the web app's cqModOk() to this rule
        // (webapp/tests/test_cq_mod.js).
        const char* ok[] = {"", "DX", "POTA", "SOTA", "QRP", "HI", "AK", "A", "TEST", "123", "000"};
        const char* bad[] = {"POTAS", "D X", "DX1", "12", "1234", "1A", "dx", "CQ DX", "-", "US-1"};
        for (const char* m : ok) expect_true(station_cq_mod_ok(m), m);
        for (const char* m : bad) expect_true(!station_cq_mod_ok(m), m);

        StationSettings s;
        station_settings_init(&s);
        station_parse("cq_mod=pota\n", &s);
        expect_str(s.cq_mod, "POTA", "a modifier is stored");
        station_parse("cq_mod=CQ DX\n", &s);
        expect_str(s.cq_mod, "POTA", "a bad modifier keeps the old");
        station_parse("cq_mod=\n", &s);
        expect_str(s.cq_mod, "", "empty is a plain CQ");
        s.cq_mod = "DX";
        StationSettings t;
        station_settings_init(&t);
        station_parse(station_serialize(s), &t);
        expect_str(t.cq_mod, "DX", "and it round-trips");
    }

    {
        // A CQ's count and a QSO message's are two keys (autoseq.md, Tries).
        StationSettings s;
        station_settings_init(&s);
        station_parse("tries=7\ncq_tries=12\n", &s);
        expect_true(s.tries == 7 && s.cq_tries == 12, "both counts parse apart");
        station_parse("cq_tries=0\n", &s);
        expect_true(s.cq_tries == 12, "a CQ count under 1 keeps the old");
        StationSettings t;
        station_settings_init(&t);
        station_parse(station_serialize(s), &t);
        expect_true(t.tries == 7 && t.cq_tries == 12, "and both round-trip");
    }

    {
        StationSettings s;
        station_settings_init(&s);
        station_parse("channels=FT8@14074\n", &s);
        const std::string text = station_serialize(s);
        expect_true(text.find("channels=FT8@14074\n") != std::string::npos, "serialize channels");
        expect_true(text.find("beacon=") == std::string::npos, "no beacon line");
        expect_true(text.find("date=") == std::string::npos, "no date line");
        expect_true(text.find("time=") == std::string::npos, "no time line");
        expect_true(text.find("rtc_comp=") == std::string::npos, "no rtc_comp");
        expect_true(text.find("rtc_sleep_epoch=") == std::string::npos, "no rtc_sleep_epoch");
    }

    {
        StationSettings s;
        station_settings_init(&s);
        s.call = "KB2SLO";
        s.grid = "FN30";
        station_parse("channels=FT8@1841\n", &s);
        s.radio = 2;
        const std::string text = station_serialize(s);
        StationSettings round;
        station_settings_init(&round);
        station_parse(text, &round);
        expect_str(round.call, "KB2SLO", "round-trip call");
        expect_str(round.grid, "FN30", "round-trip grid");
        expect_float(round.band_freq[0], 1841.0f, "round-trip 160 m's dial");
        expect_int(round.band_sel, 0, "round-trip the radio's band");
        expect_int(round.radio, 2, "round-trip radio");
    }

    {
        StationSettings s;
        station_settings_init(&s);
        // gps_source / gnss_lora are gone with Grove GPS; an old Station.txt
        // that still carries them must load without complaint rather than
        // failing, so the surviving legacy key is checked alongside them.
        station_parse("gps_source=2\ngnss_lora=1\nactive_band=5\n", &s);
        expect_str(s.active_bands, "5", "legacy active_band");
    }

    {
        // act_refs (architecture/webapp.md, "Activation"): round-trips,
        // upper-cases both halves of a token, and drops a malformed token
        // on its own rather than
        // rejecting the whole write -- a list, unlike normalize_grid_maidenhead()'s
        // all-or-nothing single value.
        StationSettings s;
        station_settings_init(&s);
        station_parse("act_refs=pota:us-1234,sota:w7o/cc-001\n", &s);
        expect_str(s.act_refs, "POTA:US-1234,SOTA:W7O/CC-001", "act_refs upper-cased both halves");

        station_parse("act_refs=POTA:US-1234,garbage,SOTA:W7O/CC-001\n", &s);
        expect_str(s.act_refs, "POTA:US-1234,SOTA:W7O/CC-001", "a malformed token is dropped, not the whole write");

        station_parse("act_refs=DXCC:K1ABC\n", &s);
        expect_str(s.act_refs, "", "an unknown program is dropped, leaving nothing");

        station_parse("act_refs=POTA:US-9999\n", &s);
        station_parse("act_refs=\n", &s);
        expect_str(s.act_refs, "", "an explicit empty value clears the activation");

        const std::string text = station_serialize(s);
        expect_true(text.find("act_refs=") != std::string::npos, "act_refs is serialized");
    }

    {
        // act_refs_prefer_sota (architecture/logging.md, "CQ type follows
        // the activation"): drives the empty->non-empty act_refs
        // transition's CQ-type pick in both boards' porta_host_config_set().
        // A mixed activation defaults to SOTA.
        expect_true(act_refs_prefer_sota("SOTA:W7O/CC-001"), "a pure SOTA activation prefers SOTA");
        expect_true(!act_refs_prefer_sota("POTA:US-1234"), "a pure POTA activation does not prefer SOTA");
        expect_true(act_refs_prefer_sota("POTA:US-1234,SOTA:W7O/CC-001"),
                    "a mixed activation defaults to SOTA");
        expect_true(!act_refs_prefer_sota(""), "no activation does not prefer SOTA");
    }

    {
        // The web app's settings kept on the station (docs/architecture/webapp.md, Settings that
        // live on the station): defaults, a round trip, a bad value kept out, and the mask.
        StationSettings s;
        station_settings_init(&s);
        expect_str(s.dist_unit, "km", "kilometres to start");
        expect_true(!s.show_bearing, "no bearing on decode rows to start");
        expect_true(s.queue_marks, "queue marks on to start");
        expect_true(s.worked_marks, "worked marks on to start");
        expect_true(s.heard_marks, "heard-you marks on to start");
        expect_true(s.show_sent, "our transmissions shown to start");
        expect_true(!s.pskr_report, "no reporting to PSKReporter until the operator turns it on");
        expect_str(s.qrz_key, "", "no QRZ key to start");

        station_parse("qrz_key=ABCD-EFGH-IJKL-MNOP\nqrz_book=kb2slo\nqrz_live=20261122\n"
                      "dist_unit=mi\nshow_bearing=1\nqueue_marks=0\n"
                      "worked_marks=0\nheard_marks=0\nshow_sent=0\npskr_report=1\n", &s);
        StationSettings back;
        station_settings_init(&back);
        station_parse(station_serialize(s), &back);
        expect_str(back.qrz_key, "ABCD-EFGH-IJKL-MNOP", "the QRZ key round-trips whole");
        expect_str(back.qrz_book, "KB2SLO", "the logbook's callsign, upper-cased");
        expect_str(back.qrz_live, "20261122", "the day sending by itself was turned on");
        expect_str(back.dist_unit, "mi", "miles");
        expect_true(back.show_bearing, "bearing on");
        expect_true(!back.queue_marks, "queue marks off");
        expect_true(!back.worked_marks, "worked marks off");
        expect_true(!back.heard_marks, "heard-you marks off");
        expect_true(!back.show_sent, "our transmissions hidden");
        expect_true(back.pskr_report, "reporting to PSKReporter on");

        station_parse("dist_unit=furlongs\nqrz_live=yesterday\nqrz_key=a key\nshow_bearing=yes\n", &s);
        expect_str(s.dist_unit, "mi", "a bad unit keeps the old");
        expect_str(s.qrz_live, "20261122", "a bad day keeps the old");
        expect_str(s.qrz_key, "ABCD-EFGH-IJKL-MNOP", "a key with a space keeps the old");
        expect_true(s.show_bearing, "a bad switch value keeps the old");
        station_parse("qrz_key=\nqrz_book=\nqrz_live=\n", &s);
        expect_str(s.qrz_key, "", "an empty key clears it");
        expect_str(s.qrz_live, "", "an empty day turns sending by itself off");

        expect_true(station_pref_refusal("dist_unit", "furlongs") != nullptr, "a bad unit is refused");
        expect_true(station_pref_refusal("qrz_key", "a key") != nullptr, "a key with a space is refused");
        expect_true(station_pref_refusal("qrz_live", "2026112") != nullptr, "a short day is refused");
        expect_true(station_pref_refusal("qrz_key", "") == nullptr, "an empty key clears, not refused");
        expect_true(station_pref_refusal("queue_marks", "0") == nullptr, "a switch is 0 or 1");
        expect_true(station_pref_refusal("pskr_report", "yes") != nullptr, "the PSKReporter switch is 0 or 1");
        expect_true(station_key_known("pskr_report"), "the PSKReporter switch is a station key");
        expect_true(station_pref_refusal("worked_marks", "on") != nullptr, "the worked-marks switch is 0 or 1");
        expect_true(station_pref_refusal("heard_marks", "1") == nullptr, "the heard-you switch is 0 or 1");
        expect_true(station_pref_refusal("show_sent", "no") != nullptr, "the sent-lines switch is 0 or 1");
        expect_true(station_key_known("worked_marks") && station_key_known("heard_marks") && station_key_known("show_sent"),
                    "both mark switches are station keys");
        expect_true(station_pref_refusal("grid", "nonsense") == nullptr, "other keys are checked elsewhere");
        expect_true(station_key_known("qrz_key") && station_key_known("dist_unit") && station_key_known("queue_marks"),
                    "the new keys are settable");

        expect_true(station_key_secret("qrz_key"), "the QRZ key is a secret");
        expect_true(!station_key_secret("qrz_book"), "its logbook's callsign is not");
        expect_str(station_mask_secret("ABCD-EFGH-IJKL-MNOP"), "xxxxxxxxxxxxxxxMNOP", "all but the last 4 as x");
        expect_str(station_mask_secret("ABCDEFGH"), "xxxxxxxx", "8 characters or fewer: all of it");
        expect_str(station_mask_secret(""), "", "no key, nothing to mask");
        StationSettings k;
        station_settings_init(&k);
        k.qrz_key = "ABCD-EFGH-IJKL-MNOP";
        const std::string open_text = station_serialize(station_masked(k));
        expect_true(open_text.find("ABCD") == std::string::npos, "the open read never carries the key whole");
        expect_true(open_text.find("qrz_key=xxxxxxxxxxxxxxxMNOP\n") != std::string::npos, "it carries the mask");
        expect_str(k.qrz_key, "ABCD-EFGH-IJKL-MNOP", "masking leaves the station's own copy whole");
    }

    expect_true(!station_key_known("protocol_mode"), "protocol_mode is no longer a key");

    // channels: the list of channels listened to, the station's only word on them (docs/architecture/autoseq.md,
    // The queue). The keys it replaced are gone.
    for (const char* gone : {"band_sel", "rx_bands", "cq_band", "band0", "band5", "ft4band5", "listen5", "rx_ft4"}) {
        expect_true(!station_key_known(gone), gone);
    }
    expect_true(station_key_known("channels"), "channels is a key CONFIG may set");
    {
        StationSettings s;
        station_settings_init(&s);
        // Not taken: band_sel=, rx_bands=, band<N>=, ft4band<N>=, listen<N>= and cq_band= change nothing.
        const std::string before = station_serialize(s);
        station_parse("band_sel=5\nrx_bands=40\nband5=14075\nft4band5=14081\nlisten5=3\ncq_band=5\n", &s);
        expect_str(station_serialize(s), before.c_str(), "the old keys are not read");
        for (const char* gone : {"band_sel=", "rx_bands=", "cq_band=", "band0=", "ft4band", "listen"}) {
            expect_true(before.find(gone) == std::string::npos, gone);
        }
        expect_str(station_channels_text(s), "FT8@1840", "a fresh station listens to 160 m's FT8");

        // The first entry's band is the radio's own; the rest are listened to beside it.
        station_parse("channels=FT8@28074 FT4@14080 FT8@14074 FT4@28180\n", &s);
        expect_int(s.band_sel, 9, "the first token's band, 10 m, is the radio's");
        expect_str(s.rx_bands, "20", "20 m is listened to beside it");
        expect_true(station_listen(s, 9) == kStationListenBoth && station_listen(s, 5) == kStationListenBoth,
                    "both modes on each band");
        expect_true(station_band_listened(s, 5) && station_band_listened(s, 9) && !station_band_listened(s, 3),
                    "20 and 10 m are listened to, 40 m is not");
        // Normalized: the radio's band first, FT8 then FT4; then the others in band order.
        expect_str(station_channels_text(s), "FT8@28074 FT4@28180 FT8@14074 FT4@14080", "normalized order");
        expect_true(station_serialize(s).find("channels=FT8@28074 FT4@28180 FT8@14074 FT4@14080\n") !=
                        std::string::npos,
                    "serialized as normalized");
        StationSettings back;
        station_settings_init(&back);
        station_parse(station_serialize(s), &back);
        expect_str(station_channels_text(back), station_channels_text(s).c_str(), "round trip");
        expect_int(back.band_sel, 9, "and the radio's band with it");

        // Any dial in a band, with one decimal; FT4 alone; lower-case modes; spaces between tokens.
        station_parse("channels=  ft4@7047.5   FT8@14090 \n", &s);
        expect_int(s.band_sel, 3, "FT4 alone on 40 m is the radio's band");
        expect_true(station_listen(s, 3) == kStationListenFt4, "FT4 alone");
        expect_float(s.ft4_freq[3], 7047.5f, "its dial keeps its decimal");
        expect_float(s.band_freq[5], 14090.0f, "20 m's FT8 off its standard dial");
        expect_str(station_channels_text(s), "FT4@7047.5 FT8@14090", "printed as the frequency formatter prints");
        // A band dropped forgets its dials: added again, it starts on its standard ones.
        station_parse("channels=FT8@7074\n", &s);
        expect_str(s.rx_bands, "", "nothing beside 40 m now");
        expect_float(s.band_freq[5], 14074.0f, "20 m back on its standard FT8 dial");
        expect_float(s.ft4_freq[3], 7047.5f, "40 m's FT4 standard dial");

        // A list the shape refuses changes nothing.
        const std::string held = station_channels_text(s);
        for (const char* bad : {"", "FT8@14500", "FT8@14074 FT8@14090", "FT8@14074.55", "JT65@14076"}) {
            station_parse(std::string("channels=") + bad + "\n", &s);
            expect_str(station_channels_text(s), held.c_str(), bad);
        }
    }
    // The shape's refusals, each in its own words.
    {
        char buf[80];
        expect_str(station_channels_refusal("", buf, sizeof buf), "The station listens to at least one channel.",
                   "an empty list");
        expect_str(station_channels_refusal("   ", buf, sizeof buf), "The station listens to at least one channel.",
                   "a list of spaces");
        for (const char* bad : {"FT8", "FT8@", "14074", "FT8@14074.55", "FT8@14074.", "FT8@.5", "FT8@-14074",
                                "FT2@14074", "FT8 @14074", "FT8@14074,FT4@14080", "FT8@14074kHz", "FT8@1234567"}) {
            expect_str(station_channels_refusal(std::string("FT8@14074 ") + bad, buf, sizeof buf),
                       "channels is a list like FT8@14074 FT4@14080", bad);
        }
        expect_str(station_channels_refusal("FT8@14500", buf, sizeof buf), "14.500 MHz is outside every amateur band",
                   "a dial in no band");
        expect_str(station_channels_refusal("FT8@14074 FT4@5300", buf, sizeof buf),
                   "5.300 MHz is outside every amateur band", "named to three decimals");
        expect_str(station_channels_refusal("FT8@14074 FT8@14090", buf, sizeof buf),
                   "20m already has an FT8 channel; a second is not built yet", "a second FT8 on a band");
        expect_str(station_channels_refusal("FT4@1843 FT8@1840 FT4@1844", buf, sizeof buf),
                   "160m already has an FT4 channel; a second is not built yet", "a second FT4 on a band");
        expect_str(station_channels_refusal("FT8@14074 FT8@14074", buf, sizeof buf),
                   "20m already has an FT8 channel; a second is not built yet", "the same channel twice");
        expect_true(station_channels_refusal("FT8@14074 FT4@14080 FT8@7074 FT4@7047.5", buf, sizeof buf) == nullptr,
                    "two bands with both modes");
        expect_true(station_channels_refusal("FT8@144174", buf, sizeof buf) == nullptr, "a six-digit dial");
    }
    // The band of a dial, by Region 2's edges, both edges inside.
    {
        expect_int(station_band_of_khz(1800), 0, "160 m's lower edge");
        expect_int(station_band_of_khz(2000), 0, "160 m's upper edge");
        expect_int(station_band_of_khz(1799.9), -1, "below 160 m");
        expect_int(station_band_of_khz(2000.1), -1, "above 160 m");
        expect_int(station_band_of_khz(5330), 2, "60 m's lower edge");
        expect_int(station_band_of_khz(5407), 2, "60 m's upper edge");
        expect_int(station_band_of_khz(5408), -1, "above 60 m");
        expect_int(station_band_of_khz(14350), 5, "20 m's upper edge");
        expect_int(station_band_of_khz(14350.1), -1, "past 20 m");
        expect_int(station_band_of_khz(29700), 9, "10 m's upper edge");
        expect_int(station_band_of_khz(148000), 11, "2 m's upper edge");
        expect_int(station_band_of_khz(0), -1, "no dial");
        for (int b = 0; b < kStationBandCount; ++b) {
            expect_int(station_band_of_khz(kStationFt8DefaultKhz[b]), b, kStationBandNames[b]);
            expect_int(station_band_of_khz(kStationFt4DefaultKhz[b]), b, kStationBandNames[b]);
        }
    }
    // The bands the station may transmit on.
    {
        StationSettings t;
        station_settings_init(&t);
        station_parse("channels=FT8@14074 FT8@7074 FT4@28180\n", &t);
        expect_int(station_tx_band_count(t), 3, "three bands listened to, none receive only");
        expect_int(station_tx_band(t), 5, "the radio's band first");
        station_parse("rx_only_bands=20 10\n", &t);
        expect_int(station_tx_band_count(t), 1, "two of them receive only");
        expect_int(station_tx_band(t), 3, "40 m is the one left");
        station_parse("rx_only_bands=80\n", &t);
        expect_int(station_tx_band_count(t), 3, "a band not listened to counts for nothing");
        station_parse("rx_only_bands=40 20 10\n", &t);
        expect_int(station_tx_band_count(t), 0, "every band receive only");
        expect_int(station_tx_band(t), -1, "no band to transmit on");
    }
    // band_room: what each band could take of its standard channels beside the list in force, by the station's
    // own check (here a stand-in that takes at most `limit` channels).
    {
        struct Limit {
            int channels;
        };
        const StationAccepts upto = [](const StationSettings& after, void* ctx) {
            int n = 0;
            for (int b = 0; b < kStationBandCount; ++b) {
                if (station_band_listened(after, b)) {
                    n += station_listen(after, b) == kStationListenBoth ? 2 : 1;
                }
            }
            return n <= static_cast<Limit*>(ctx)->channels;
        };
        StationSettings r;
        station_settings_init(&r);
        station_parse("channels=FT8@14074\n", &r);
        Limit four{4};
        expect_int(station_band_room(r, 3, upto, &four), 2, "40 m takes both beside one channel");
        expect_int(station_band_room(r, 5, upto, &four), 1, "20 m takes its FT4, its FT8 being listened to");
        Limit two{2};
        expect_int(station_band_room(r, 3, upto, &two), 1, "room for one more: either, not both");
        Limit one{1};
        expect_int(station_band_room(r, 3, upto, &one), 0, "no room");
        station_parse("channels=FT8@14074 FT4@14080\n", &r);
        expect_int(station_band_room(r, 5, upto, &four), 0, "a band holding both standard channels");
        station_parse("channels=FT8@14090\n", &r);
        expect_int(station_band_room(r, 5, upto, &four), 1,
                   "FT8 off its standard dial: the standard FT8 would be a second, FT4 fits");
        station_parse("channels=FT8@14074 FT8@7074\n", &r);
        expect_str(station_band_room_text(r, static_cast<std::uint16_t>((1u << 1) | (1u << 3) | (1u << 5) | (1u << 9)),
                                          upto, &four),
                   "80:2 40:1 20:1 10:2", "the reply's band_room, the bands asked in band order");
        expect_str(station_band_room_text(r, static_cast<std::uint16_t>(1u << 9), upto, &two), "10:0",
                   "a full station");
        expect_str(station_channels_text(r), "FT8@14074 FT8@7074", "working it out changes nothing");
    }
    // band_alone: what a band could take of its standard channels as the whole list, by the same check: a band
    // change carries both modes across only where it says 2.
    {
        // A stand-in for a radio that hears one channel at a time on 15 m and 10 m (a QMX's window there).
        const StationAccepts one_up_high = [](const StationSettings& after, void*) {
            for (int b : {7, 9}) {
                if (station_band_listened(after, b) && station_listen(after, b) == kStationListenBoth) {
                    return false;
                }
            }
            return true;
        };
        const StationAccepts none = [](const StationSettings&, void*) { return false; };
        StationSettings r;
        station_settings_init(&r);
        station_parse("channels=FT8@14074 FT4@14080 FT8@7074\n", &r);
        expect_int(station_band_alone(r, 3, one_up_high, nullptr), 2, "40 m alone takes both");
        expect_int(station_band_alone(r, 7, one_up_high, nullptr), 1, "15 m alone takes one of the two");
        expect_int(station_band_alone(r, 5, none, nullptr), 0, "a station that takes nothing");
        expect_int(station_band_alone(r, -1, one_up_high, nullptr), 0, "no band");
        expect_str(station_band_alone_text(r, static_cast<std::uint16_t>((1u << 3) | (1u << 5) | (1u << 7) | (1u << 9)),
                                           one_up_high, nullptr),
                   "40:2 20:2 15:1 10:1", "the reply's band_alone, band_room's format");
        expect_str(station_channels_text(r), "FT8@14074 FT4@14080 FT8@7074", "working it out changes nothing");
        expect_str(station_channel_token(false, 14074.0), "FT8@14074", "a whole kHz");
        expect_str(station_channel_token(true, 7047.5), "FT4@7047.5", "a tenth");
    }
    // One conversion of a dial to Hz (station_dial_hz()): every dial with at most one decimal of kHz comes out as the
    // page's Math.round(khz * 1000), whichever band it is on, FT8's and FT4's alike, and back to the same token.
    {
        const struct {
            const char* khz;
            std::uint32_t hz;
            int band;
        } kDials[] = {
            {"21074.3", 21074300u, 7}, {"28074.3", 28074300u, 9}, {"18100.3", 18100300u, 6},
            {"7047.5", 7047500u, 3},   {"14074", 14074000u, 5},   {"144174.1", 144174100u, 11},
        };
        for (const auto& d : kDials) {
            StationSettings r;
            station_settings_init(&r);
            for (const char* mode : {"FT8", "FT4"}) {
                const bool ft4 = mode[2] == '4';
                station_parse(std::string("channels=") + mode + "@" + d.khz + "\n", &r);
                const std::uint32_t got = ft4 ? station_band_ft4_hz(r, d.band) : station_band_ft8_hz(r, d.band);
                expect_true(got == d.hz, (std::string(mode) + "@" + d.khz + " is " + std::to_string(d.hz) + " Hz").c_str());
                expect_true(station_dial_hz(ft4 ? r.ft4_freq[d.band] : r.band_freq[d.band]) == d.hz,
                            (std::string(d.khz) + ": the kept float converts the same").c_str());
                expect_str(station_channel_token(ft4, got / 1000.0), (std::string(mode) + "@" + d.khz).c_str(),
                           "the dial in Hz writes back as the token it came from");
            }
        }
        StationSettings r;
        station_settings_init(&r);
        station_parse("channels=FT8@21074.3 FT4@21140\n", &r);
        expect_int(station_band_apart_hz(r, 7), 65700, "FT4 minus FT8, from the Hz of each");
        expect_true(station_band_ft8_hz(r, -1) == 0 && station_band_ft8_hz(r, kStationBandCount) == 0, "no band");
        expect_true(station_dial_hz(0.0) == 0, "an unknown dial stays unknown");
    }
    // A band the radio does not have (station_radio_bands_refusal()): the first named, in at most 64 characters.
    {
        char buf[64];
        StationSettings r;
        station_settings_init(&r);
        const std::uint16_t hl2 = static_cast<std::uint16_t>((1u << 10) - 1);  // 160 m to 10 m
        station_parse("channels=FT8@14074 FT8@50313\n", &r);
        expect_str(station_radio_bands_refusal(r, hl2, buf, sizeof buf), "6m is not a band this radio has",
                   "6 m beside 20 m on an HL2");
        station_parse("channels=FT8@144174 FT8@50313\n", &r);
        expect_str(station_radio_bands_refusal(r, hl2, buf, sizeof buf), "6m is not a band this radio has",
                   "the first in band order, the radio's own band or not");
        station_parse("channels=FT8@14074 FT8@7074\n", &r);
        expect_true(station_radio_bands_refusal(r, hl2, buf, sizeof buf) == nullptr, "bands the radio has");
        expect_true(station_radio_bands_refusal(r, static_cast<std::uint16_t>(1u << 5), buf, sizeof buf) != nullptr,
                    "40 m on a radio that has 20 m alone");
        // A list from the file keeps what the radio has, so receive never stops on it.
        station_parse("channels=FT8@14074 FT4@14080 FT8@50313\n", &r);
        expect_true(station_keep_radio_bands(&r, hl2), "6 m dropped");
        expect_str(station_channels_text(r), "FT8@14074 FT4@14080", "20 m kept whole");
        expect_true(!station_keep_radio_bands(&r, hl2), "a list the radio has is left as it is");
        station_parse("channels=FT8@50313 FT8@21074.3 FT8@7074\n", &r);
        expect_true(station_keep_radio_bands(&r, hl2), "the radio's own band dropped");
        expect_str(station_channels_text(r), "FT8@7074 FT8@21074.3", "the first band kept is the radio's own");
        expect_int(r.band_sel, 3, "40 m is the radio's band");
        station_parse("channels=FT8@50313 FT8@144174\n", &r);
        expect_true(station_keep_radio_bands(&r, hl2), "nothing the radio has");
        expect_str(station_channels_text(r), "FT8@1840", "the radio's first band's FT8 alone");
        expect_true(!station_keep_radio_bands(&r, 0), "a radio with no bands is not a list to keep to");
        // A list carried to a radio with fewer receivers keeps what that radio places: its first channels.
        station_parse("channels=FT8@21074 FT8@7074 FT8@14074 FT4@14080\n", &r);
        expect_true(station_keep_first_channels(&r, 1), "three bands' list on a radio that places one channel");
        expect_str(station_channels_text(r), "FT8@21074", "the radio's own band's first channel alone");
        expect_int(r.band_sel, 7, "15 m is still the radio's band");
        station_parse("channels=FT8@14074 FT4@14080 FT8@7074\n", &r);
        expect_true(station_keep_first_channels(&r, 2), "the radio's band's pair kept, the second band cut");
        expect_str(station_channels_text(r), "FT8@14074 FT4@14080", "20 m's FT8 and FT4");
        expect_true(!station_keep_first_channels(&r, 2), "a list no longer than that is left as it is");
        expect_true(!station_keep_first_channels(&r, 5), "nor one shorter");
        expect_true(!station_keep_first_channels(&r, 0), "and none is not a list to cut to");
    }
    // rx_only_bands: the bands the station never keys on, kept the same way, whatever else the band is.
    {
        StationSettings r;
        station_settings_init(&r);
        expect_str(station_rx_only_bands_text(r), "", "no band is receive only until one is set");
        expect_true(station_key_known("rx_only_bands"), "rx_only_bands is a key CONFIG may set");
        station_parse("rx_only_bands=80m, 160\nchannels=FT8@3573\n", &r);
        expect_str(station_rx_only_bands_text(r), "160 80", "kept in band order, once each");
        expect_true(station_rx_only_band(r, 0) && station_rx_only_band(r, 1), "160 and 80 m are receive only");
        expect_true(station_rx_only_band(r, r.band_sel), "the operating band may be one");
        expect_true(!station_rx_only_band(r, 3) && !station_rx_only_band(r, -1), "40 m is not, and no band is out of range");
        expect_true(!station_rx_band(r, 1), "and it says nothing of what is listened to");
        expect_str(station_rx_only_refusal(r, "80m"), "80m is receive only",
                   "a transmission there is refused by the band's name");
        expect_true(station_rx_only_refusal(r, "40m") == nullptr, "one on 40 m is not");
        expect_true(station_rx_only_refusal(r, "") == nullptr && station_rx_only_refusal(r, nullptr) == nullptr,
                    "nor one on no band the station names");
        StationSettings back;
        station_settings_init(&back);
        station_parse(station_serialize(r), &back);
        expect_str(station_rx_only_bands_text(back), "160 80", "it survives the settings' own lines");
    }
    expect_true(!station_key_known("ft4_band5"), "nor ft4_band<N>");

    // station_vfo_refusal: a channels write that moved the radio's dial when the VFO did not follow.
    expect_str(station_vfo_refusal(true), "channels saved, VFO not moved (TX active)", "TX active");
    expect_str(station_vfo_refusal(false), "channels saved, VFO not moved (CAT not ready)", "CAT not ready");

    if (g_fails) {
        fprintf(stderr, "%d FAIL(s)\n", g_fails);
        return 1;
    }
    expect_true(station_key_known("call"), "call known");
    expect_true(!station_key_known("beacon"), "beacon not a CONFIG key");
    expect_true(!station_key_known("streaming"), "live streaming is GET-only");
    expect_true(!station_key_known("cat_ready"), "live cat_ready is GET-only");
    expect_true(!station_key_known("tune"), "live tune is GET-only");
    expect_true(!station_key_known("band_name"), "live band_name is GET-only");
    expect_true(!station_key_known("freq_khz"), "live freq_khz is GET-only");
    expect_true(!station_key_known(""), "empty unknown");
    printf("PASS: station parse/serialize\n");
    return 0;
}
