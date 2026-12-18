#pragma once

#include <cstddef>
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

// The modes a band is listened to in, as a set (docs/architecture/decode.md, Channels): the main board's reading
// of the channels list (station_channels_text()), a band's FT8 channel and its FT4 channel.
constexpr int kStationListenFt8 = 1;
constexpr int kStationListenFt4 = 2;
constexpr int kStationListenBoth = kStationListenFt8 | kStationListenFt4;

struct StationSettings {
    // The channels listened to (CONFIG's `channels`, station_channels_text()), as the main board reads them: one
    // band the radio's own (band_sel), the others listened to beside it (rx_bands), and on each its FT8 dial and its
    // FT4 dial in kHz and which of the two are listened to (listen). A band not listened to keeps its standard
    // dials, which are what a channel added there starts on.
    float band_freq[kStationBandCount];
    float ft4_freq[kStationBandCount];
    int listen[kStationBandCount];  // kStationListen* per band
    int band_sel;
    // The bands listened to beside band_sel, as band names without the "m", in band order: "80 30"; empty for none.
    // Which of them a radio can carry is its receive source's to say (docs/architecture/decode.md, Channels).
    std::string rx_bands;

    int offset_hz;
    std::string cq_mod;  // the CQ's modifier, "" for a plain CQ (station_cq_mod_ok())
    bool skip_tx1;
    std::string call;
    std::string grid;
    int offset_src;
    int radio;  // kStationRadioQmx or kStationRadioHl2
    int gps_baud;
    std::string comment1;
    std::string active_bands;
    // The bands the station never keys on, a bit for each band index; on the wire and in the station file a list
    // like "80 30" (station_rx_only_bands_text()). A band here is receive only whether it is listened to or not:
    // it is how the operator keeps the transmitter off a band the antenna does not suit. 0: none. A mask and not a
    // string, for the static RAM a string costs (docs/architecture/memory.md).
    std::uint16_t rx_only_bands = 0;
    // An amplifier is in use. Off, the four settings below are kept but not in force: read them
    // through station_tx_min_delay_ms(), station_amp_swr_guard() and station_amp_prime_on_band_change().
    bool amp = false;
    int tx_min_delay_ms = kStationTxMinDelayDefaultMs;  // 0..kStationTxMinDelayMaxMs
    bool amp_swr_guard = false;  // recover from the QMX's SWR-protection trips (architecture/radio.md)
    int amp_ptt = kStationAmpPttNone;  // kStationAmpPtt*: how the amp is keyed from the QMX's PTT jack
    bool amp_prime_on_band_change = false;  // a brief Tune pulse when the one band transmitted on changes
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

// Every band on its standard dials, FT8 alone; band_sel 0 (160 m) with nothing beside it.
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

// The modes band `band` is listened to in (kStationListen*), read whether or not the band is listened to: FT8
// alone unless the list says otherwise.
int station_listen(const StationSettings& s, int band);

// True if `band` is one of rx_bands, the bands listened to beside band_sel.
bool station_rx_band(const StationSettings& s, int band);

// True if the station listens to any channel on `band`: band_sel, or one of rx_bands.
bool station_band_listened(const StationSettings& s, int band);

// The band a dial in kHz is in, by the Region 2 band edges (docs/architecture/webapp.md, Band and frequency), both
// edges inside: kStationBandNames' index, or -1 for a dial in none.
int station_band_of_khz(double khz);

// A dial kept in kHz (band_freq, ft4_freq) in Hz: rounded to the 100 Hz that a dial in `channels`, at most one decimal
// of kHz, can name, so 21074.3 is 21074300 wherever the station reads it, as the page's Math.round(khz * 1000) has it.
// The one conversion: every dial the station derives in Hz goes through it.
std::uint32_t station_dial_hz(double khz);
// Band `band`'s FT8 dial and FT4 dial in Hz (station_dial_hz()), and FT4's minus FT8's; 0 for a band out of range.
std::uint32_t station_band_ft8_hz(const StationSettings& s, int band);
std::uint32_t station_band_ft4_hz(const StationSettings& s, int band);
std::int32_t station_band_apart_hz(const StationSettings& s, int band);

// Why the radio could not take `after`'s channels for want of a band, or nullptr: the first band listened to that is
// not in `radio_bands` (a bit per band index, the radio's bands), "6m is not a band this radio has", in `buf` (`cap` at
// least 64). The one rule for every radio; the main board's channels_refusal() asks it first.
const char* station_radio_bands_refusal(const StationSettings& after, std::uint16_t radio_bands, char* buf,
                                        std::size_t cap);
// What a list read from the settings file, or carried to another radio, keeps of `radio_bands`: every channel on a
// band the radio has, in the list's order, so the first band kept is the radio's own; none kept, the first of
// `radio_bands`' standard FT8 alone. A list a write would have refused (station_radio_bands_refusal()) so never stops
// receive. True if it changed anything.
bool station_keep_radio_bands(StationSettings* io, std::uint16_t radio_bands);

// The channels listened to, CONFIG's `channels`: "FT8@14074 FT4@14080 FT8@28074", each a mode and its dial in kHz.
// The first entry's band is the radio's own (band_sel), and its channels come first, FT8 then FT4; then each other
// band's, in band order, FT8 then FT4. A dial with a fraction keeps one decimal.
std::string station_channels_text(const StationSettings& s);

// Why `value` is not a channels list the station holds, or nullptr: the shape alone, not what the radio can
// place (porta_host.cpp checks that). An empty list, a token that is not <MODE>@<kHz> (FT8 or FT4, the kHz with at
// most one decimal), a dial in no band, or a second channel of one mode on one band (a later row builds that).
// A refusal naming a dial or a band is written into `buf`, `cap` at least 64; the others are constants.
const char* station_channels_refusal(const std::string& value, char* buf, std::size_t cap);

// The bands the station may transmit on: those listened to that are not receive only.
int station_tx_band_count(const StationSettings& s);
// The first of them, band_sel's before the others, in band order; -1 when there is none.
int station_tx_band(const StationSettings& s);

// The refusal for settings that leave the amplifier prime in force (station_amp_prime_on_band_change()) with more
// than one band to transmit on: an RF-sensing amplifier is on the band of the last RF, so the prime follows one
// band (docs/architecture/radio.md). nullptr when they do not.
const char* station_amp_prime_refusal(const StationSettings& after);

// Whether the station would take `after`, the settings with a channel added: the main board's checks of a
// channels write (porta_host.cpp), given here so the band room is worked out by the one rule.
using StationAccepts = bool (*)(const StationSettings& after, void* ctx);

// How many of band `band`'s two standard channels (kStationFt8DefaultKhz, kStationFt4DefaultKhz) that are not
// already listened to the station would take beside the list in force: 2 both, 1 either but not both, 0 none.
int station_band_room(const StationSettings& s, int band, StationAccepts accepts, void* ctx);

// The config reply's band_room: "<metres>:<n>" for each band in the mask `bands` (bit = band index), in band
// order, separated by spaces: "80:2 40:2 20:0".
std::string station_band_room_text(const StationSettings& s, std::uint16_t bands, StationAccepts accepts, void* ctx);

// How many of band `band`'s two standard channels the station would take were they the whole list, the band the only
// one listened to: 2 both, 1 one of them, 0 neither. By the one rule a channels write is held to (`accepts`), with the
// rest of the settings as they are: what a band change from one band to `band` can carry across.
int station_band_alone(const StationSettings& s, int band, StationAccepts accepts, void* ctx);

// The config reply's band_alone, band_room's format: "<metres>:<n>" for each band in `bands`, in band order.
std::string station_band_alone_text(const StationSettings& s, std::uint16_t bands, StationAccepts accepts, void* ctx);

// A channel as `channels` writes it: "FT8@14074", "FT4@7047.5".
std::string station_channel_token(bool ft4, double khz);

// True if `band` is one of rx_only_bands, the bands the station never keys on.
bool station_rx_only_band(const StationSettings& s, int band);

// rx_only_bands as its list, in band order: "80 30"; empty for none.
std::string station_rx_only_bands_text(const StationSettings& s);

// Why a transmission on the band named `band_name` ("20m", as kStationBandNames and ADIF spell it) is refused:
// "20m is receive only", a constant, or null when the station may key there. A name that is no band's is
// refused by nothing here.
const char* station_rx_only_refusal(const StationSettings& s, const char* band_name);

// A list of bands as it is kept (rx_bands, rx_only_bands): every band named in `value`, with or without its "m",
// separated by spaces or commas, in band order and once each; a name that is no band is dropped.
std::string station_rx_bands_normalized(const std::string& value);

// True for the keys CONFIG may set (call, grid, channels, …). Clock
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

// The CONFIG refusal for a channels write that moved the radio's own dial when the VFO did not follow:
// "channels saved, VFO not moved (TX active)", or "(CAT not ready)".
const char* station_vfo_refusal(bool tx_active);
