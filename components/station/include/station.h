#pragma once

#include <cstdint>
#include <string>

// The station's settings as key=value lines, the form a CONFIG message carries: parse and serialize.
// The file they are kept in is station.json (station_file.h). No ESP-IDF. Host tests and firmware both link this.

static constexpr int kStationBandCount = 12;
// The bands by their index, "160m" to "2m": band<N>'s N, and a band's name in station.json.
extern const char* const kStationBandNames[kStationBandCount];
// Each band's standard FT8 and FT4 dials in kHz, as webapp/app/bands.js has them: what a band
// listens on until the operator sets another (docs/architecture/decode.md, FT4).
extern const float kStationFt8DefaultKhz[kStationBandCount];
extern const float kStationFt4DefaultKhz[kStationBandCount];

// Least time from TX; (PTT) to the first RF of a QMX transmission, for an amplifier
// keyed from the radio's PTT (architecture/radio.md, TX timing on a QMX).
static constexpr int kStationTxMinDelayDefaultMs = 50;
static constexpr int kStationTxMinDelayMaxMs = 500;

// radio='s values: the QMX keeps Mini-FT8's number; the HL2 is ours (row mg9c, docs/roadmap/hl2-support.md). Anything else
// reads as the QMX.
constexpr int kStationRadioQmx = 2;
constexpr int kStationRadioHl2 = 6;

// amp_ptt='s values: how an amplifier is keyed from the QMX's PTT jack, which Settings
// checks against the radio's own per-band PTT outputs (architecture/radio.md, The QMX's settings).
// Anything else reads as none.
constexpr int kStationAmpPttNone = 0;
constexpr int kStationAmpPttGround = 1;  // TX PTT grounded: a Micro PA100+
constexpr int kStationAmpPtt5v = 2;      // TX PTT +5V

// hl2_power_mw='s values: the output an HL2 is asked for, in milliwatts (docs/architecture/hl2.md, Transmit).
// A list, not a range, so every level is one somebody has looked at; the first is the bench level, which is
// under what the HL2's standing-wave protection can see. Anything else keeps the value it had.
constexpr int kStationHl2PowerMw[] = {2, 100, 500, 1000, 2000, 3000, 4000, 5000};
constexpr int kStationHl2PowerDefaultMw = 2;
bool station_hl2_power_ok(int milliwatts);

// listen<N>='s values: the channels the station listens to on band N, as a set of modes
// (docs/architecture/decode.md, Channels). Each channel's frequency is the band's dial for that mode, band<N>
// and ft4band<N>. Unset, or anything else, reads as FT8 alone.
constexpr int kStationListenFt8 = 1;
constexpr int kStationListenFt4 = 2;
constexpr int kStationListenBoth = kStationListenFt8 | kStationListenFt4;

struct StationSettings {
    float band_freq[kStationBandCount];
    bool band_freq_set[kStationBandCount];
    // Band N's FT4 dial in kHz, ft4band<N>=; unset, the band's standard FT4 dial (docs/architecture/decode.md, Channels).
    float ft4_freq[kStationBandCount];
    bool ft4_freq_set[kStationBandCount];

    int offset_hz;
    int band_sel;
    std::string cq_mod;  // the CQ's modifier, "" for a plain CQ (station_cq_mod_ok())
    bool skip_tx1;
    std::string call;
    std::string grid;
    int offset_src;
    int radio;  // kStationRadioQmx or kStationRadioHl2
    int gps_baud;
    std::string comment1;
    std::string active_bands;
    // The bands listened to beside the operating band, as band names without the "m", in band order: "80 30".
    // Empty: the operating band alone. Which of them a radio can carry is its receive source's to say
    // (docs/architecture/decode.md, Channels); kept normalized by station_parse().
    std::string rx_bands;
    // The bands the station never keys on, a bit for each band index; on the wire and in the station file a list
    // like rx_bands, "80 30" (station_rx_only_bands_text()). A band here is receive only whether it is the
    // operating band, one listened to beside it, or neither: it is how the operator keeps the transmitter off a
    // band the antenna does not suit. 0: none. A mask and not a string, for the static RAM a string costs
    // (docs/architecture/memory.md).
    std::uint16_t rx_only_bands = 0;
    // The CQ band: the band index Call CQ, Tune and the amplifier prime are on, one of the bands listened to.
    // -1, or a band no longer listened to: the operating band (read it through station_cq_band()). On a radio
    // with a receiver for another band it is chosen apart from band_sel, where the radio's dial sits, so that
    // changing it retunes nothing and drops no decode (docs/architecture/autoseq.md, The CQ band).
    std::int8_t cq_band = -1;
    // An amplifier is in use. Off, the four settings below are kept but not in force: read them
    // through station_tx_min_delay_ms(), station_amp_swr_guard() and station_amp_prime_on_band_change().
    bool amp = false;
    int tx_min_delay_ms = kStationTxMinDelayDefaultMs;  // 0..kStationTxMinDelayMaxMs
    bool amp_swr_guard = false;  // recover from the QMX's SWR-protection trips (architecture/radio.md)
    int amp_ptt = kStationAmpPttNone;  // kStationAmpPtt*: how the amp is keyed from the QMX's PTT jack
    bool amp_prime_on_band_change = false;  // brief QMX SWR Tune pulse after an explicit band change
    int listen[kStationBandCount];  // kStationListen* per band: which channels it listens to
    int hl2_power_mw = kStationHl2PowerDefaultMw;  // one of kStationHl2PowerMw; kept for an HL2 only
    int tries;     // transmissions per QSO message (autoseq.md, Tries)
    int cq_tries;  // transmissions in a whole CQ (autoseq.md, Tries)
    // "POTA:US-1234,SOTA:W7O/CC-001" -- the active activation's references,
    // entered in Settings > Station (architecture/webapp.md, "Activation").
    // Empty means no activation. Normalized (program upper-cased, malformed
    // tokens dropped) by station_parse(); see normalize_act_refs() in
    // station.cpp.
    std::string act_refs;

    // Kept for the web app, which acts on them; the main board stores and serves them so every
    // phone, at every address, sees one station (docs/architecture/webapp.md, Settings that live on the station).
    std::string qrz_key;   // the QRZ logbook's API key, "" for none; an open read masks it (station_mask_secret())
    std::string qrz_book;  // the logbook's callsign, once QRZ has said, "" before
    std::string qrz_live;  // the UTC day (YYYYMMDD) sending to QRZ by itself was turned on, "" for off
    std::string dist_unit = "km";  // "km" or "mi"
    bool show_bearing = false;     // decode rows show the bearing beside the distance
    bool queue_marks = true;       // decodes about a queued station are marked and sorted next
    bool worked_marks = true;      // decode rows carry what the log knows of the sender, and its filter shows
    bool heard_marks = true;       // decode rows say when PSKReporter last had the sender hearing us
    bool show_sent = true;         // the decode list shows our transmissions among the decodes
    bool pskr_report = false;      // the web app reports what the station hears to PSKReporter
};

void station_settings_init(StationSettings* out);

// The amplifier settings in force (architecture/radio.md, The amplifier switch). With amp off: the
// default TX delay, no recovery from SWR-protection trips and no prime on a band change, whatever
// is saved, so one switch stops everything an amplifier adds, the prime's carrier included.
int station_tx_min_delay_ms(const StationSettings& s);
bool station_amp_swr_guard(const StationSettings& s);
bool station_amp_prime_on_band_change(const StationSettings& s);

// An HL2's output in force: the largest level that is neither over the setting nor over `max_mw`, the build's
// cap. 0 when there is none, as in a build that does not transmit on an HL2 (max_mw 0).
int station_hl2_power_in_force(const StationSettings& s, int max_mw);
// The refusal for a CONFIG write of hl2_power_mw, or nullptr: a value that is not a level, a level over the
// build's cap, a station whose radio is not an HL2, or a build that does not transmit on one.
const char* station_hl2_power_refusal(const char* value, int radio, int max_mw);

// Overlay key=value lines onto *io. Unknown keys ignored. date=, time=,
// rtc_comp=, and rtc_sleep_epoch= are ignored (clock is not persisted).
void station_parse(const std::string& text, StationSettings* io);

// The settings as lines, every key CONFIG reads.
std::string station_serialize(const StationSettings& in);

// The channels band `band` listens to (kStationListen*): FT8 alone unless set.
int station_listen(const StationSettings& s, int band);

// True if `band` is one of rx_bands, the bands listened to beside the operating band.
bool station_rx_band(const StationSettings& s, int band);

// The CQ band in force: cq_band while the station listens to it (the operating band, or one of rx_bands), else
// the operating band.
int station_cq_band(const StationSettings& s);

// Forgets a cq_band the station no longer listens to, after any change: a band dropped and listened to again
// later is not the CQ band by an old choice.
void station_cq_band_settle(StationSettings* io);

// True if `band` is one of rx_only_bands, the bands the station never keys on.
bool station_rx_only_band(const StationSettings& s, int band);

// rx_only_bands as its list, in band order: "80 30"; empty for none.
std::string station_rx_only_bands_text(const StationSettings& s);

// Why a transmission on the band named `band_name` ("20m", as kStationBandNames and ADIF spell it) is refused:
// "20m is receive only", a constant, or null when the station may key there. A name that is no band's is
// refused by nothing here.
const char* station_rx_only_refusal(const StationSettings& s, const char* band_name);

// rx_bands as it is kept: every band named in `value`, with or without its "m", separated by spaces or commas,
// in band order and once each; a name that is no band is dropped.
std::string station_rx_bands_normalized(const std::string& value);

// True for the keys CONFIG may set (call, grid, band0…, ft4band0…, listen0…, …). Clock
// lines are not included — the clock is not persisted here.
bool station_key_known(const char* name);

// The refusal for a CONFIG write of one of the web app's settings (qrz_key, qrz_book, qrz_live,
// dist_unit, show_bearing, queue_marks, worked_marks, heard_marks, show_sent,
// pskr_report) whose value station_parse() would not take, or
// nullptr. nullptr too for any other key: those are checked where they are used.
const char* station_pref_refusal(const char* key, const std::string& value);

// True for a key whose value an open read must not carry whole: qrz_key.
bool station_key_secret(const char* name);

// A secret as an open read shows it: every character but the last 4 as 'x', or every one when it
// is 8 characters or fewer, so a short value is not most of the way given away. "" stays "".
std::string station_mask_secret(const std::string& value);

// The settings with each secret masked, for the config read that is open to anyone on the network.
StationSettings station_masked(const StationSettings& in);

// A CQ modifier a standard message can carry: "" (a plain CQ), one to four
// letters A-Z ("DX", "POTA", "HI"), or three digits ("123"). `mod` is already
// trimmed and upper-cased. The web app's cqModOk() is held to this by the
// same vectors (webapp/tests/test_cq_mod.js, host_mock/test_station.cpp).
bool station_cq_mod_ok(const std::string& mod);

// On activation start (act_refs empty -> non-empty), the CQ's modifier is derived
// from the references themselves -- SOTA if any SOTA reference is present
// (a mixed activation defaults to SOTA), else POTA (architecture/logging.md,
// "The CQ's modifier follows the activation"). act_refs is already
// normalize_act_refs()'d ("POTA:"/"SOTA:" upper-case prefixes) by the time
// a caller has it, on either board.
bool act_refs_prefer_sota(const std::string& act_refs);

// True when a CONFIG write of this key needs the VFO already on the
// operating band to take effect right now: band_sel itself (it picks the new
// operating band), that band's own frequency keys, band<band_sel> and
// ft4band<band_sel>, or its channels, listen<band_sel>, which can move the dial to FT4's. A
// frequency written for a different band is a config edit that does not need
// the radio to move.
bool station_key_names_operating_band(const char* key, int band_sel);

// The CONFIG refusal for such a write when the VFO did not move: "band saved,
// VFO not moved (…)" for band_sel, "frequency saved, VFO not moved (…)" for a
// frequency key, with "TX active" or "CAT not ready" as the reason.
const char* station_vfo_refusal(const char* key, bool tx_active);