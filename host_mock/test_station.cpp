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
        // The channels each band listens to (listen<N>): FT8 alone by default, and left unwritten then.
        for (int b = 0; b < kStationBandCount; ++b) {
            expect_true(station_listen(s, b) == kStationListenFt8, "FT8 alone on every band by default");
        }
        expect_true(station_serialize(s).find("listen") == std::string::npos, "the default is not written");
        station_parse("listen5=3\nlisten7=2\n", &s);
        expect_true(station_listen(s, 5) == kStationListenBoth, "listen5=3: FT8 and FT4 on 20 m");
        expect_true(station_listen(s, 7) == kStationListenFt4, "listen7=2: FT4 alone on 15 m");
        StationSettings u;
        station_settings_init(&u);
        station_parse(station_serialize(s), &u);
        expect_true(station_listen(u, 5) == kStationListenBoth && station_listen(u, 7) == kStationListenFt4,
                    "listen<N> round-trips");
        station_parse("listen5=0\nlisten7=9\nlisten12=2\n", &u);
        expect_true(station_listen(u, 5) == kStationListenFt8 && station_listen(u, 7) == kStationListenFt8,
                    "anything but 1, 2 or 3 reads as FT8 alone");
        expect_true(station_listen(u, 12) == kStationListenFt8 && station_listen(u, -1) == kStationListenFt8,
                    "a band out of range is FT8 alone");
        expect_true(station_key_known("listen5") && !station_key_known("listen12") && !station_key_known("rx_ft4"),
                    "listen<N> known to CONFIG for a band that exists; rx_ft4 is gone");
        expect_true(station_key_names_operating_band("listen5", 5) && !station_key_names_operating_band("listen4", 5),
                    "the operating band's channels can move its dial");
        // FT4's own dial per band (ft4band<N>): unset by default, and left unwritten then.
        StationSettings f;
        station_settings_init(&f);
        expect_true(!f.ft4_freq_set[5] && station_serialize(f).find("ft4band") == std::string::npos,
                    "no FT4 dial is set by default");
        station_parse("ft4band5=14083.5\n", &f);
        expect_true(f.ft4_freq_set[5] && f.ft4_freq[5] > 14083.4f && f.ft4_freq[5] < 14083.6f, "ft4band5 parsed");
        expect_true(!f.band_freq_set[5], "and not taken for FT8's band5");
        StationSettings g;
        station_settings_init(&g);
        station_parse(station_serialize(f), &g);
        expect_true(g.ft4_freq_set[5] && g.ft4_freq[5] > 14083.4f && g.ft4_freq[5] < 14083.6f, "ft4band<N> round-trips");
        expect_true(station_key_known("ft4band7") && !station_key_known("ft4band12"), "ft4band<N> known to CONFIG");
        expect_true(station_key_names_operating_band("ft4band5", 5) && !station_key_names_operating_band("ft4band4", 5),
                    "the operating band's FT4 dial can move its dial");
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
            "band5=14074\n"
            "radio=QDX\n"
            "cq_mod= dx\n"
            "beacon=1\n"
            "unknown_key=nope\n",
            &s);
        expect_str(s.call, "KB2SLO", "call upper");
        expect_str(s.grid, "FN30pr", "grid maidenhead");
        expect_true(s.band_freq_set[5], "band5 set");
        expect_float(s.band_freq[5], 14074.0f, "band5 freq");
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
        station_parse("band5=14074\n", &s);
        expect_true(s.band_freq_set[5], "band5 parsed");
        expect_float(s.band_freq[5], 14074.0f, "band5 freq");
        const std::string text = station_serialize(s);
        expect_true(text.find("band5=14074") != std::string::npos, "serialize band5");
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
        s.band_freq[0] = 1840.0f;
        s.band_freq_set[0] = true;
        s.radio = 2;
        const std::string text = station_serialize(s);
        StationSettings round;
        station_settings_init(&round);
        station_parse(text, &round);
        expect_str(round.call, "KB2SLO", "round-trip call");
        expect_str(round.grid, "FN30", "round-trip grid");
        expect_float(round.band_freq[0], 1840.0f, "round-trip band0");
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

    // station_key_names_operating_band (docs/architecture/webapp.md, "The
    // dock"): does this CONFIG key need the VFO already on the operating band
    // to take effect right now.
    expect_true(station_key_names_operating_band("band_sel", 5), "band_sel always names the operating band");
    expect_true(station_key_names_operating_band("band5", 5), "the operating band's frequency");
    expect_true(!station_key_names_operating_band("band3", 5), "a different band's frequency is not operating");
    expect_true(!station_key_names_operating_band("active_bands", 5), "active_bands never names the operating band");
    expect_true(!station_key_names_operating_band("call", 5), "an unrelated key is never the operating band");
    expect_true(!station_key_names_operating_band(nullptr, 5), "a null key is never the operating band");
    expect_true(!station_key_known("protocol_mode"), "protocol_mode is no longer a key");

    // rx_bands: the bands listened to beside the operating band, kept in band order, once each.
    {
        StationSettings r;
        station_settings_init(&r);
        expect_str(r.rx_bands, "", "no band is listened to beside the operating band until one is set");
        expect_true(station_key_known("rx_bands"), "rx_bands is a key CONFIG may set");
        station_parse("rx_bands=40, 80m 30M 80 11 bogus\n", &r);
        expect_str(r.rx_bands, "80 40 30", "names with or without the m, in band order, once each, no stranger");
        expect_true(station_rx_band(r, 1) && station_rx_band(r, 3) && station_rx_band(r, 4), "80, 40 and 30 m are listed");
        expect_true(!station_rx_band(r, 0) && !station_rx_band(r, 5) && !station_rx_band(r, 8) &&
                        !station_rx_band(r, -1) && !station_rx_band(r, kStationBandCount),
                    "160 m is not 60 m's, 20 m is not listed, and no band is out of range");
        StationSettings back;
        station_settings_init(&back);
        station_parse(station_serialize(r), &back);
        expect_str(back.rx_bands, "80 40 30", "it survives the settings' own lines");
        station_parse("rx_bands=\n", &r);
        expect_str(r.rx_bands, "", "and empties");
    }
    // cq_band: where Call CQ and Tune go, among the bands listened to; the operating band otherwise.
    {
        StationSettings r;
        station_settings_init(&r);
        expect_true(station_key_known("cq_band"), "cq_band is a key CONFIG may set");
        station_parse("band_sel=3\nrx_bands=20\n", &r);
        expect_true(station_cq_band(r) == 3, "the operating band until one is chosen");
        station_parse("cq_band=5\n", &r);
        expect_true(station_cq_band(r) == 5, "another band listened to may be the CQ band");
        expect_true(r.band_sel == 3 && r.rx_bands == "20", "and choosing it moves neither the dial nor what is heard");
        StationSettings back;
        station_settings_init(&back);
        station_parse(station_serialize(r), &back);
        expect_true(station_cq_band(back) == 5, "it survives the settings' own lines");
        station_parse("rx_bands=\n", &r);
        expect_true(station_cq_band(r) == 3, "a band no longer listened to is not the CQ band");
        station_parse("rx_bands=20\ncq_band=99\n", &r);
        expect_true(station_cq_band(r) == 5, "a band that is none keeps the old");
        station_parse("cq_band=-1\n", &r);
        expect_true(station_cq_band(r) == 3, "and -1 is the operating band again");
        station_parse("cq_band=5\nrx_bands=30\n", &r);
        station_cq_band_settle(&r);
        station_parse("rx_bands=20\n", &r);
        expect_true(station_cq_band(r) == 3, "a band dropped and listened to again is not the CQ band by an old choice");
        station_parse("cq_band=5\n", &r);
        station_cq_band_settle(&r);
        expect_true(station_cq_band(r) == 5, "settling keeps one the station listens to");
    }
    // rx_only_bands: the bands the station never keys on, kept the same way, whatever else the band is.
    {
        StationSettings r;
        station_settings_init(&r);
        expect_str(station_rx_only_bands_text(r), "", "no band is receive only until one is set");
        expect_true(station_key_known("rx_only_bands"), "rx_only_bands is a key CONFIG may set");
        station_parse("rx_only_bands=80m, 160\nband_sel=1\n", &r);
        expect_str(station_rx_only_bands_text(r), "160 80", "kept in band order, as rx_bands is");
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

    // station_vfo_refusal: a refused band change says "band", a refused
    // frequency write says "frequency", each with the reason.
    expect_str(station_vfo_refusal("band_sel", true), "band saved, VFO not moved (TX active)", "band_sel, TX active");
    expect_str(station_vfo_refusal("band_sel", false), "band saved, VFO not moved (CAT not ready)", "band_sel, CAT not ready");
    expect_str(station_vfo_refusal("band5", true), "frequency saved, VFO not moved (TX active)", "frequency, TX active");
    expect_str(station_vfo_refusal("band5", false), "frequency saved, VFO not moved (CAT not ready)", "frequency, CAT not ready");

    if (g_fails) {
        fprintf(stderr, "%d FAIL(s)\n", g_fails);
        return 1;
    }
    expect_true(station_key_known("call"), "call known");
    expect_true(station_key_known("band0"), "band0 known");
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
