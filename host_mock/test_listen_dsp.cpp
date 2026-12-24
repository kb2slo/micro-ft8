// Listen's receive DSP (components/listen_dsp): a waterfall row puts a signal on the byte of its frequency at its
// level, in a whole view and a narrow one; the audio is the sideband asked for and not the other, levelled into
// the byte; and mu-law survives its round trip. The stream is the HL2's, Q negated (hl2_rx_frontend.h).

#include <cmath>
#include <cstdio>
#include <vector>

#include "listen_dsp.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// A complex tone offset_hz from the stream's centre as the HL2 sends it: I = cos, Q = -sin.
static void add_tone(std::vector<float>& iq, double rate, double offset_hz, double amplitude)
{
    for (size_t i = 0; i < iq.size() / 2; ++i) {
        const double p = 2.0 * M_PI * offset_hz * (double)i / rate;
        iq[2 * i] += (float)(amplitude * std::cos(p));
        iq[2 * i + 1] += (float)(-amplitude * std::sin(p));
    }
}

static double tone_power(const std::vector<float>& x, double hz, double rate)
{
    const double w = 2.0 * M_PI * hz / rate;
    const double c = 2.0 * std::cos(w);
    double s1 = 0, s2 = 0;
    const size_t from = x.size() / 2;
    for (size_t i = from; i < x.size(); ++i) {
        const double s0 = x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return (s1 * s1 + s2 * s2 - c * s1 * s2) / ((double)(x.size() - from) * (double)(x.size() - from) / 4.0);
}

static int byte_of_db(double db)
{
    return (int)std::lround((db - LISTEN_ROW_FLOOR_DB) * LISTEN_ROW_STEPS_PER_DB);
}

static void test_spectrum(uint32_t rate)
{
    static listen_spectrum_t s;
    listen_spectrum_init(&s, rate, true, 5);
    std::vector<float> iq(2 * (size_t)rate);
    // -20 dBFS above the centre and -60 dBFS below it (30 kHz and -10.4 kHz at 192 kHz), on noise far below.
    const double strong = rate * 0.15625, weak_hz = -(rate * 13.0 / 240.0);
    add_tone(iq, rate, strong, 0.1);
    add_tone(iq, rate, weak_hz, 0.001);
    for (size_t i = 0; i < iq.size(); ++i) {
        iq[i] += 1.0e-6f * (float)((int)(i * 2654435761u % 2001u) - 1000) / 1000.0f;
    }
    expect(!listen_spectrum_feed(&s, iq.data(), 100), "no block from a hundred frames");
    uint8_t row[LISTEN_ROW_BINS_MAX];
    expect(!listen_spectrum_row(&s, -1000, 1000, row, 16), "no row with no block held");
    bool ready = false;
    size_t at = 100;
    for (; at < iq.size() / 2 && !ready; at += 126) {
        ready = listen_spectrum_feed(&s, iq.data() + 2 * at, 126);
    }
    expect(ready && at <= (size_t)LISTEN_FFT_SIZE + 252, "a block after its frames, in packets");

    // The whole stream in 1,024 bytes.
    const int half = (int)rate / 2;
    expect(listen_spectrum_row(&s, -half, half, row, 1024), "a row of the whole stream");
    const auto byte_at = [&](double hz, int lo, int hi, int bins) {
        return (int)std::floor((hz - lo) * bins / (double)(hi - lo));
    };
    int peak = 0;
    for (int j = 1; j < 1024; ++j) {
        peak = row[j] > row[peak] ? j : peak;
    }
    expect(std::abs(peak - byte_at(strong, -half, half, 1024)) <= 1, "the strong tone is on its byte");
    expect(std::abs(row[peak] - byte_of_db(-20.0)) <= 4, "and reads -20 dBFS, within the window's 1.4 dB and a step");
    const int weak = byte_at(weak_hz, -half, half, 1024);
    int weak_peak = 0;
    for (int j = weak - 1; j <= weak + 1; ++j) {
        weak_peak = row[j] > weak_peak ? row[j] : weak_peak;
    }
    expect(std::abs(weak_peak - byte_of_db(-60.0)) <= 4, "the weak tone reads -60 dBFS on its own side of the centre");
    expect(row[byte_at(-weak_hz, -half, half, 1024)] < byte_of_db(-100.0), "and nothing mirrors it");
    expect(row[byte_at(-strong, -half, half, 1024)] < byte_of_db(-90.0), "nor the strong one");

    // The same block again, in a narrow view: 8 kHz about the weak tone, a second read of one transform.
    expect(listen_spectrum_row(&s, (int32_t)weak_hz - 4000, (int32_t)weak_hz + 4000, row, 500), "a second view of the same block");
    peak = 0;
    for (int j = 1; j < 500; ++j) {
        peak = row[j] > row[peak] ? j : peak;
    }
    const int tol = (int)std::ceil(((double)rate / LISTEN_FFT_SIZE) / 16.0) + 1;  // a transform bin, in bytes of 16 Hz
    expect(std::abs(peak - 250) <= tol, "the weak tone is in the middle of a view centred on it");
    expect(std::abs(row[peak] - byte_of_db(-60.0)) <= 4, "at its level");

    // A view past the stream's edge is 0 there.
    expect(listen_spectrum_row(&s, half - 1000, half + 1000, row, 100), "a view over the edge");
    expect(row[99] == 0 && row[60] == 0, "is empty past half the rate");

    // Released, the next block comes a period after the last began.
    listen_spectrum_release(&s);
    expect(!listen_spectrum_row(&s, -1000, 1000, row, 16), "released: no row");
    size_t fed = 0;
    while (!listen_spectrum_feed(&s, iq.data(), 126)) {
        fed += 126;
    }
    const size_t period = rate / 5 > (uint32_t)LISTEN_FFT_SIZE ? rate / 5 : LISTEN_FFT_SIZE;
    expect(fed + 126 >= period - 126 && fed <= period + 252, "the next block a period on");
}

// Four seconds of a tone tone_hz from the stream's centre through the audio of a carrier, as decoded samples.
static std::vector<float> hear(uint32_t rate, int32_t carrier_hz, uint8_t side, double tone_hz, double amplitude,
                               float* level_db = nullptr, double also_hz = 0.0, double also_amplitude = 0.0)
{
    static listen_audio_t a;
    expect(listen_audio_init(&a, rate, true, carrier_hz, side), "the audio starts");
    // Four seconds: the level follows a peak and falls slowly, and a tone's sudden start rings the filters.
    std::vector<float> iq(2 * (size_t)rate * 4);
    add_tone(iq, rate, tone_hz, amplitude);
    if (also_hz != 0.0) {
        add_tone(iq, rate, also_hz, also_amplitude != 0.0 ? also_amplitude : amplitude);
    }
    std::vector<float> out;
    uint8_t ulaw[256];
    for (size_t at = 0; at < iq.size() / 2; at += 126) {
        const size_t take = iq.size() / 2 - at < 126 ? iq.size() / 2 - at : 126;
        expect(listen_audio_capacity(&a, take) <= sizeof ulaw, "a packet's audio fits");
        const int n = listen_audio_process(&a, iq.data() + 2 * at, take, ulaw, sizeof ulaw);
        expect(n >= 0, "a packet is taken");
        for (int i = 0; i < n; ++i) {
            out.push_back(listen_ulaw_decode(ulaw[i]) / 32768.0f);
        }
    }
    if (level_db) {
        *level_db = listen_audio_level_db(&a);
    }
    return out;
}

static void test_audio(uint32_t rate)
{
    const double fs = LISTEN_AUDIO_RATE_HZ;
    const int32_t carrier = (int32_t)rate / 5, low = -(int32_t)(rate * 7 / 24);
    // Upper sideband: a signal above the carrier is audio at its distance from it.
    float level = 0;
    std::vector<float> usb = hear(rate, carrier, LISTEN_SIDE_UPPER, carrier + 1013.0, 0.01, &level);
    expect(usb.size() > 23900 && usb.size() <= 24000, "four seconds of stream are four of audio at 6 kHz");
    const double want = 0.5 * 0.5;  // the gain's target peak, as the power of a sine of that peak
    // Tones a little off 1 kHz and 700 Hz: the level is the largest sample, and a tone at a sixth of the audio
    // rate is sampled at the same six phases for ever, up to 1.25 dB under its peak.
    expect(std::fabs(10 * std::log10(tone_power(usb, 1013.0, fs) / want)) < 1.0, "USB: 1,013 Hz above the carrier is 1,013 Hz of audio, levelled to half scale");
    expect(std::fabs(level - -40.0f) < 0.5f, "and its level before the gain is the signal's, -40 dBFS");
    // The same signal a thousand times weaker fills the byte the same.
    std::vector<float> quiet = hear(rate, carrier, LISTEN_SIDE_UPPER, carrier + 1013.0, 0.00001, &level);
    expect(std::fabs(10 * std::log10(tone_power(quiet, 1013.0, fs) / want)) < 1.0, "a -100 dBFS signal is levelled too");
    expect(std::fabs(level - -100.0f) < 0.5f, "and reads -100 dBFS");
    // A second signal as strong, 1.7 kHz below the carrier, is the other sideband. The front end's own rejection
    // is host_test_hl2_frontend's, 104 dB; through the byte, whose noise is 38 dB under the signal, 50 dB shows.
    std::vector<float> both = hear(rate, carrier, LISTEN_SIDE_UPPER, carrier + 1013.0, 0.01, nullptr, carrier - 1700.0);
    expect(tone_power(both, 1700.0, fs) < tone_power(both, 1013.0, fs) * 1.0e-5, "USB rejects the lower sideband");
    // Lower sideband: the mirror.
    std::vector<float> lsb = hear(rate, carrier, LISTEN_SIDE_LOWER, carrier - 707.0, 0.01, &level);
    expect(std::fabs(10 * std::log10(tone_power(lsb, 707.0, fs) / want)) < 1.0, "LSB: 707 Hz below the carrier is 707 Hz of audio");
    expect(std::fabs(level - -40.0f) < 0.5f, "at the signal's level");
    both = hear(rate, carrier, LISTEN_SIDE_LOWER, carrier - 707.0, 0.01, nullptr, carrier + 1900.0);
    expect(tone_power(both, 1900.0, fs) < tone_power(both, 707.0, fs) * 1.0e-5, "LSB rejects the upper sideband");
    // A carrier below the centre, and its sidebands.
    hear(rate, low, LISTEN_SIDE_UPPER, low + 2011.0, 0.01, &level);
    expect(std::fabs(level - -40.0f) < 0.5f, "USB below the centre");
    hear(rate, low, LISTEN_SIDE_LOWER, low - 2011.0, 0.01, &level);
    expect(std::fabs(level - -40.0f) < 0.5f, "LSB below the centre");
    // A dial turned: the carrier moves 200 Hz under a running signal, and the level does not start again.
    {
        static listen_audio_t d;
        expect(listen_audio_init(&d, rate, true, carrier, LISTEN_SIDE_UPPER), "a sideband to turn");
        std::vector<float> iq(2 * (size_t)rate);  // a second
        add_tone(iq, rate, carrier + 1013.0, 0.01);
        std::vector<uint8_t> ulaw(listen_audio_capacity(&d, iq.size() / 2));
        listen_audio_process(&d, iq.data(), iq.size() / 2, ulaw.data(), ulaw.size());
        const float before = listen_audio_level_db(&d);
        expect(listen_audio_retune(&d, carrier + 200), "the carrier moves");
        expect(std::fabs(listen_audio_level_db(&d) - before) < 0.01f, "and the level carries over");
        const int n = listen_audio_process(&d, iq.data(), iq.size() / 2, ulaw.data(), ulaw.size());
        std::vector<float> after;
        int loudest = 0;
        for (int i = 0; i < n; ++i) {
            const int v = listen_ulaw_decode(ulaw[i]);
            after.push_back(v / 32768.0f);
            loudest = std::max(loudest, std::abs(v));
        }
        expect(tone_power(after, 813.0, fs) > 100.0 * tone_power(after, 1013.0, fs), "the signal is now 813 Hz of audio");
        expect(loudest < 24000, "with no thump: nothing near full scale");
        expect(!listen_audio_retune(&d, (int32_t)rate / 2 - 500), "a carrier past the edge is refused");
        expect(std::fabs(listen_audio_level_db(&d) - before) < 3.0f, "and the audio is as it was");
        listen_audio_process(&d, iq.data(), iq.size() / 2, ulaw.data(), ulaw.size());
        expect(std::fabs(listen_audio_level_db(&d) - -40.0f) < 0.5f, "still hearing the signal");
    }
    // A start is not the signal: a burst as the radio comes to the band, 40 dB over what follows, is not what
    // the level is taken from. Left to the envelope's fall it would hold the audio down for seconds.
    {
        static listen_audio_t d;
        expect(listen_audio_init(&d, rate, true, carrier, false), "a sideband with a loud start");
        std::vector<float> iq(2 * (size_t)rate);  // a second
        add_tone(iq, rate, carrier + 1013.0, 0.001);
        std::vector<float> burst(2 * (size_t)(rate / 20));  // its first 50 ms
        add_tone(burst, rate, carrier + 1500.0, 0.1);
        for (size_t i = 0; i < burst.size(); ++i) {
            iq[i] += burst[i];
        }
        std::vector<uint8_t> ulaw(listen_audio_capacity(&d, iq.size() / 2));
        const int n = listen_audio_process(&d, iq.data(), iq.size() / 2, ulaw.data(), ulaw.size());
        std::vector<float> start, rest;
        for (int i = 0; i < n; ++i) {
            (i < (int)fs / 10 ? start : rest).push_back(listen_ulaw_decode(ulaw[i]) / 32768.0f);
        }
        float loudest = 0;
        for (float v : start) {
            loudest = std::max(loudest, std::fabs(v));
        }
        expect(loudest == 0.0f, "the burst is not heard");
        rest.erase(rest.begin(), rest.begin() + (size_t)fs / 5);  // from 0.3 s
        expect(std::fabs(10 * std::log10(tone_power(rest, 1013.0, fs) / want)) < 1.0, "and the signal is at half scale 0.3 s in");
        expect(std::fabs(listen_audio_level_db(&d) - -60.0f) < 0.5f, "its level the signal's, -60 dBFS");
        // Another signal, 40 dB under the first and far down the stream: its level is found afresh.
        std::vector<float> far(2 * (size_t)rate);
        add_tone(far, rate, low + 1013.0, 0.00001);
        expect(listen_audio_retune(&d, low), "the carrier moves to another signal");
        const int m = listen_audio_process(&d, far.data(), far.size() / 2, ulaw.data(), ulaw.size());
        std::vector<float> heard;
        for (int i = (int)(0.3 * fs); i < m; ++i) {
            heard.push_back(listen_ulaw_decode(ulaw[i]) / 32768.0f);
        }
        expect(std::fabs(10 * std::log10(tone_power(heard, 1013.0, fs) / want)) < 1.0, "which is at half scale 0.3 s in");
        expect(std::fabs(listen_audio_level_db(&d) - -100.0f) < 0.5f, "its level its own, -100 dBFS");
        // The stream's centre moved under it: the carrier is where it was in the stream and the signal is
        // another, 40 dB stronger and then 40 dB weaker again. Told so, the audio finds each one's level.
        for (double amplitude : {0.001, 0.00001}) {
            std::vector<float> moved(2 * (size_t)rate);
            add_tone(moved, rate, low + 1013.0, amplitude);
            expect(listen_audio_retune(&d, low), "the same carrier in a stream that moved");
            listen_audio_settle(&d);
            const int k = listen_audio_process(&d, moved.data(), moved.size() / 2, ulaw.data(), ulaw.size());
            std::vector<float> then;
            for (int i = (int)(0.3 * fs); i < k; ++i) {
                then.push_back(listen_ulaw_decode(ulaw[i]) / 32768.0f);
            }
            expect(std::fabs(10 * std::log10(tone_power(then, 1013.0, fs) / want)) < 1.0, "is at half scale 0.3 s in");
            expect(std::fabs(listen_audio_level_db(&d) - 20.0 * std::log10(amplitude)) < 0.5f, "and reads its own level");
        }
    }
    // A carrier whose sideband the stream does not hold is refused.
    static listen_audio_t a;
    expect(!listen_audio_init(&a, rate, true, (int32_t)rate / 2 - 500, LISTEN_SIDE_UPPER), "a sideband past the edge is refused");
    expect(!listen_audio_init(&a, 44100, true, 0, LISTEN_SIDE_UPPER), "and a rate the front end has no ratio for");
}

// An AM station: a carrier at carrier_hz from the stream's centre, of amplitude 0.01, and a tone on it at the
// depth given, a sideband each side. fade: the carrier alone falls to a tenth and comes back, twice in the four
// seconds, the sidebands as they were, as selective fading does.
static std::vector<float> am_station(uint32_t rate, double carrier_hz, double tone_hz, double depth, bool fade = false)
{
    std::vector<float> iq(2 * (size_t)rate * 4);
    const double a = 0.01;
    for (size_t i = 0; i < iq.size() / 2; ++i) {
        const double t = (double)i / rate;
        const double c = fade ? a * (0.55 + 0.45 * std::cos(2.0 * M_PI * 0.5 * t)) : a;
        const double pc = 2.0 * M_PI * carrier_hz * t, pt = 2.0 * M_PI * tone_hz * t;
        // (c + a depth cos(pt)) e^{j pc}, as the HL2 sends it: Q negated.
        const double env = c + a * depth * std::cos(pt);
        iq[2 * i] += (float)(env * std::cos(pc));
        iq[2 * i + 1] += (float)(-env * std::sin(pc));
    }
    return iq;
}

// Four seconds of a stream through AM at a carrier, as decoded samples.
static std::vector<float> hear_am(uint32_t rate, int32_t carrier_hz, const std::vector<float>& iq, float* level_db = nullptr,
                                  bool* locked = nullptr, int* lean = nullptr)
{
    static listen_audio_t a;
    expect(listen_audio_init(&a, rate, true, carrier_hz, LISTEN_SIDE_AM), "AM starts");
    expect(!listen_audio_locked(&a), "not locked before anything is heard");
    std::vector<float> out;
    uint8_t ulaw[256];
    for (size_t at = 0; at < iq.size() / 2; at += 126) {
        const size_t take = iq.size() / 2 - at < 126 ? iq.size() / 2 - at : 126;
        const int n = listen_audio_process(&a, iq.data() + 2 * at, take, ulaw, sizeof ulaw);
        for (int i = 0; i < n; ++i) {
            out.push_back(listen_ulaw_decode(ulaw[i]) / 32768.0f);
        }
    }
    if (level_db) {
        *level_db = listen_audio_level_db(&a);
    }
    if (locked) {
        *locked = listen_audio_locked(&a);
    }
    if (lean) {
        *lean = listen_audio_lean(&a);
    }
    return out;
}

// The strongest reading within 4 Hz of hz: an unlocked loop is a hertz or two off the dial.
static double tone_near(const std::vector<float>& x, double hz, double rate)
{
    double best = 0;
    for (double f = hz - 4.0; f <= hz + 4.0; f += 0.25) {
        best = std::max(best, tone_power(x, f, rate));
    }
    return best;
}

// AM: a carrier and its two sidebands, as a station sends them, through the wide channel.
static void test_am(uint32_t rate)
{
    const double fs = LISTEN_AM_RATE_HZ;
    expect(listen_audio_rate_hz(LISTEN_SIDE_AM) == 12000 && listen_audio_rate_hz(LISTEN_SIDE_UPPER) == 6000 &&
               listen_audio_rate_hz(LISTEN_SIDE_LOWER) == 6000,
           "AM's audio is at 12 kHz, a sideband's at 6");
    const int32_t carrier = (int32_t)rate / 8;
    // Locked, the level is the carrier's: a station modulated to half its carrier comes out at half of what a
    // full one would, 0.35 of the carrier being taken as full. So as a power against the gain's target,
    // (0.5 / 2 / 0.35) squared.
    const double half = (0.5 * 0.25 / 0.35) * (0.5 * 0.25 / 0.35);
    float level = 0;
    bool locked = false;
    // A tone on the carrier is that tone of audio, across the band: flat from 100 Hz to 4.5 kHz.
    for (double tone : {113.0, 1013.0, 3013.0, 4413.0}) {
        std::vector<float> am = hear_am(rate, carrier, am_station(rate, carrier, tone, 0.5), &level, &locked);
        expect(am.size() > 47900 && am.size() <= 48000, "four seconds of stream are four of audio at 12 kHz");
        expect(locked, "a station's carrier is locked to");
        expect(std::fabs(10 * std::log10(tone_power(am, tone, fs) / half)) < 1.0, "AM: a tone on the carrier is that tone of audio, at its depth");
        expect(std::fabs(level - 20.0f * std::log10(0.0035f)) < 0.5f, "and the level is the carrier's, not the programme's");
    }
    // A station off the dial is heard at its true pitch: 30 Hz off, and 150.
    for (double off : {30.0, -150.0}) {
        std::vector<float> am = hear_am(rate, carrier, am_station(rate, carrier + off, 1013.0, 0.5), nullptr, &locked);
        expect(locked, "a carrier off the dial is locked to");
        expect(std::fabs(10 * std::log10(tone_power(am, 1013.0, fs) / half)) < 1.0, "and its 1,013 Hz is 1,013 Hz, not that less the error");
    }
    // Both sidebands are heard: a tone in the lower one alone comes out, at half what it would in both.
    {
        std::vector<float> iq = am_station(rate, carrier, 1013.0, 0.0);
        add_tone(iq, rate, carrier - 1700.0, 0.0025);
        add_tone(iq, rate, carrier + 2300.0, 0.0025);
        std::vector<float> am = hear_am(rate, carrier, iq, nullptr, &locked);
        expect(locked && std::fabs(10 * std::log10(tone_power(am, 1700.0, fs) / (half / 4.0))) < 1.0, "locked, the lower sideband is heard too");
    }
    // The next station 5 kHz away and 12 dB stronger, a tone on it 700 Hz toward this one: its sideband is in
    // this station's, 4,300 Hz of audio and as strong as this carrier. The loop still locks, and the audio
    // leaves that sideband for the other.
    for (double side : {-1.0, 1.0}) {
        std::vector<float> iq = am_station(rate, carrier, 1013.0, 0.5);
        std::vector<float> next = am_station(rate, carrier + side * 5000.0, 700.0, 0.5);
        for (size_t i = 0; i < iq.size(); ++i) {
            iq[i] += 4.0f * next[i];
        }
        int lean = 0;
        std::vector<float> am = hear_am(rate, carrier, iq, nullptr, &locked, &lean);
        expect(locked, "a stronger station 5 kHz away does not keep the loop from locking");
        expect(lean == (side < 0 ? 1 : -1), "and the audio is the sideband away from it");
        std::vector<float> last(am.end() - (size_t)fs, am.end());  // the last second
        expect(std::fabs(10 * std::log10(tone_power(last, 1013.0, fs) / half)) < 1.0, "this station's tone as loud as it was");
        expect(tone_power(last, 4300.0, fs) < tone_power(last, 1013.0, fs) * 1.0e-3, "and the next one's gone");
    }
    // A station alone is heard by both sidebands, whatever its programme: music to the top of the audio.
    {
        std::vector<float> iq = am_station(rate, carrier, 3900.0, 0.5);
        int lean = 7;
        hear_am(rate, carrier, iq, nullptr, &locked, &lean);
        expect(locked && lean == 0, "a station alone is heard by both");
    }
    // The next station's carrier on shortwave, 5 kHz up and as strong as this one's, is not a whistle.
    {
        std::vector<float> iq = am_station(rate, carrier, 1013.0, 0.5);
        add_tone(iq, rate, carrier + 5000.0, 0.01);
        std::vector<float> am = hear_am(rate, carrier, iq, nullptr, &locked);
        expect(locked && tone_power(am, 5000.0, fs) < tone_power(am, 1013.0, fs) * 1.0e-3, "a carrier 5 kHz up is not a whistle");
    }
    // A carrier that fades to a tenth under its sidebands, which an envelope detector turns into the tone's
    // second harmonic: here the tone stays a tone.
    {
        std::vector<float> am = hear_am(rate, carrier, am_station(rate, carrier, 1013.0, 0.5, true));
        expect(tone_power(am, 2026.0, fs) < tone_power(am, 1013.0, fs) * 1.0e-3, "a fading carrier does not distort the audio");
    }
    // With no carrier there is nothing to lock to, and what is heard is the upper sideband against the dial:
    // levelled by its own peak, as a sideband's audio is, and the lower sideband kept out.
    {
        const double want = 0.5 * 0.5;
        std::vector<float> iq(2 * (size_t)rate * 4);
        add_tone(iq, rate, carrier + 1013.0, 0.01);
        add_tone(iq, rate, carrier - 1700.0, 0.01);
        std::vector<float> am = hear_am(rate, carrier, iq, &level, &locked);
        expect(!locked, "a sideband with no carrier is not locked to");
        expect(std::fabs(10 * std::log10(tone_near(am, 1013.0, fs) / want)) < 1.0, "it is heard as the upper sideband, levelled");
        expect(tone_near(am, 1700.0, fs) < tone_near(am, 1013.0, fs) * 1.0e-4, "and the lower one is kept out");
        expect(std::fabs(level - -40.0f) < 0.5f, "its level its own");
    }
    // A carrier whose channel the stream does not hold is refused, and a dial turned keeps the level.
    static listen_audio_t a;
    expect(!listen_audio_init(&a, rate, true, (int32_t)rate / 2 - 4000, LISTEN_SIDE_AM), "AM past the edge is refused");
    expect(!listen_audio_init(&a, rate, true, carrier, 3), "and a side that is not one");
    expect(listen_audio_init(&a, rate, true, carrier, LISTEN_SIDE_AM), "AM starts");
    std::vector<float> iq = am_station(rate, carrier, 1013.0, 0.5);
    iq.resize(2 * (size_t)rate);
    std::vector<uint8_t> ulaw(listen_audio_capacity(&a, iq.size() / 2));
    expect(listen_audio_process(&a, iq.data(), iq.size() / 2, ulaw.data(), ulaw.size()) == 12000, "a second is 12,000 samples");
    const float before = listen_audio_level_db(&a);
    expect(listen_audio_retune(&a, carrier + 200) && a.side == LISTEN_SIDE_AM, "AM's carrier moves");
    expect(std::fabs(listen_audio_level_db(&a) - before) < 0.01f, "and the level carries over");
    expect(!listen_audio_locked(&a), "the loop starts again");
    static listen_audio_t u;
    expect(listen_audio_init(&u, rate, true, carrier, LISTEN_SIDE_UPPER) && !listen_audio_locked(&u), "a sideband is never locked");
}

static void test_ulaw()
{
    expect(listen_ulaw_encode(0) == 0xFF && listen_ulaw_decode(0xFF) == 0, "silence is 0xFF");
    expect(listen_ulaw_encode(32767) == 0x80 && listen_ulaw_encode(-32768) == 0x00, "the extremes");
    bool close = true, monotonic = true;
    int last = -40000;
    for (int v = -32768; v <= 32767; v += 7) {
        const int back = listen_ulaw_decode(listen_ulaw_encode((int16_t)v));
        const int mag = v < 0 ? -v : v;
        // A step is at most 1/16 of its segment's base, and 8 at the bottom.
        close = close && std::abs(back - v) <= (mag > 32635 ? 1200 : mag / 16 + 8);
        monotonic = monotonic && back >= last;
        last = back;
    }
    expect(close, "a sample comes back within its segment's step");
    expect(monotonic, "and the code keeps order");
}

int main()
{
    for (uint32_t rate : {48000u, 192000u, 384000u}) {
        test_spectrum(rate);
        test_audio(rate);
        test_am(rate);
    }
    test_ulaw();
    if (g_fails) {
        fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    printf("listen_dsp: all passed\n");
    return 0;
}
