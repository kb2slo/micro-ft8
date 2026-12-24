// The simulated station's Listen. See sim_listen.h.
//
// The band it hears is made up and always the same, so a test can name what it should find:
//   14,200.0 USB  a strong voice          7,200.0 LSB  a voice
//   14,250.0 USB  a weaker voice          7,030.0      CW
//   14,030.0      CW, sending
//   14,300.0      a steady carrier, which is no signal to suggest
//   21,340.0 USB  a slow-scan picture: every ten seconds a Martin 2 header and the first 32 lines of eight
//                 bars of colour (white, yellow, cyan, green, magenta, red, blue, black), then silence
// A "voice" is tones 200 Hz apart from 300 to 2,500 Hz off its carrier, their loudness rising and falling
// a few times a second as syllables do: nothing like speech to the ear, but as wide, and on one side.
#include "sim_listen.h"

extern "C" {
#include "listen_dsp.h"
#include "listen_ring.h"
#include "porta_proto.h"
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace {

constexpr int kRowBins = 1024;         // hl2_transport.cpp, kListenRowBins
constexpr int kRowsPerSecond = 5;
constexpr size_t kRingBytes = 16384;   // host_link.c, LISTEN_RING_BYTES
constexpr size_t kRowsBytes = 8192;    // host_link.c, LISTEN_ROWS_BYTES
constexpr size_t kReplyBytes = 4096;   // host_link.c, one sender's buffer

struct Signal {
    double hz;     // its carrier, or the signal itself for CW and a carrier
    char kind;     // 'u' upper sideband voice, 'l' lower, 'c' CW, 's' steady carrier, 'p' a slow-scan picture
    float amp;     // of each tone
};
const Signal kBand[] = {
    {14200000.0, 'u', 2.0e-4f}, {14250000.0, 'u', 4.0e-5f}, {14030000.0, 'c', 1.0e-4f}, {14300000.0, 's', 1.0e-4f},
    {7200000.0, 'l', 1.5e-4f},  {7030000.0, 'c', 1.0e-4f},  {21340000.0, 'p', 2.0e-4f},
};

// The picture's tone, in Hz above its carrier, t seconds into the stream; 0 while nothing is sent. Martin 2
// as its published timings give it: a header (1,900 Hz, a break, 1,900 Hz, then a start bit, the code 40
// lowest bit first with 1,100 Hz a one and 1,300 a zero, an even parity bit and a stop bit, 30 ms each), then
// each line a 4.862 ms pulse of 1,200 Hz and green, blue and red scans of 73.216 ms, 1,500 Hz black to 2,300
// white, with 0.572 ms of 1,500 between.
double picture_hz(double t)
{
    const double at = std::fmod(t, 10.0);
    if (at < 0.61) {
        return at >= 0.30 && at < 0.31 ? 1200.0 : 1900.0;
    }
    if (at < 0.91) {
        static const double kBits[] = {1200, 1300, 1300, 1300, 1100, 1300, 1100, 1300, 1300, 1200};
        return kBits[std::min(9, static_cast<int>((at - 0.61) / 0.03))];
    }
    const double ms = (at - 0.91) * 1000.0, line_ms = 4.862 + 4 * 0.572 + 3 * 73.216;
    if (ms >= 32 * line_ms) {
        return 0.0;
    }
    const double in_line = std::fmod(ms, line_ms);
    if (in_line < 4.862) {
        return 1200.0;
    }
    if (in_line < 5.434) {
        return 1500.0;
    }
    const int colour = std::min(2, static_cast<int>((in_line - 5.434) / 73.788));  // green, blue, red
    const double in_scan = in_line - 5.434 - colour * 73.788;
    if (in_scan >= 73.216) {
        return 1500.0;
    }
    // Each bar's red, green and blue, a bit each.
    static const int kBars[] = {7, 6, 3, 2, 5, 4, 1, 0};
    const int bar = kBars[std::min(7, static_cast<int>(in_scan / 73.216 * 8))];
    return (bar >> (colour == 0 ? 1 : colour == 1 ? 0 : 2)) & 1 ? 2300.0 : 1500.0;
}
constexpr float kNoise = 6.0e-5f;

std::mutex g_mu;                 // everything below
bool g_on = false;
porta_listen_t g_want{};
uint32_t g_seq = 0;              // bumped by each change of g_want
std::chrono::steady_clock::time_point g_heard;
uint8_t g_ring_buf[kRingBytes], g_rows_buf[kRowsBytes];
listen_ring_t g_ring, g_rows;  // as the sidekick keeps them: audio and status, and the rows
bool g_started = false;

// One tone of the band, as the stream sees it: a phasor turned once a sample.
struct Tone {
    std::complex<float> at{1.0f, 0.0f}, step;
    float amp;
    float now = 0.0f;  // its loudness at this sample
    int voice;   // which signal's envelope it follows, or -1 for steady
    bool keyed;  // CW: follows the keying
    bool picture = false;  // its frequency is the picture's: `step` is its carrier, turned further each sample
};

void push_frame(const uint8_t* frame, size_t n)
{
    // What the sidekick keeps is each message's payload: decode the frame as it would.
    porta_decoder_t d;
    porta_decoder_init(&d);
    porta_frame_t f;
    for (size_t i = 0; i < n; ++i) {
        if (porta_decoder_push(&d, frame[i], &f)) {
            std::lock_guard<std::mutex> lock(g_mu);
            listen_ring_push(f.len > 0 && f.payload[0] == PORTA_LISTEN_ROW ? &g_rows : &g_ring, f.payload, f.len);
        }
    }
}

uint32_t xorshift(uint32_t* s)
{
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

void run()
{
    using clock = std::chrono::steady_clock;
    static listen_spectrum_t spectrum;
    static listen_audio_t audio_dsp;
    std::vector<float> iq;
    uint8_t gen = 40;
    while (true) {
        porta_listen_t want{};
        uint32_t seq = 0;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_on && clock::now() - g_heard > std::chrono::milliseconds(PORTA_LISTEN_HOLD_MS)) {
                g_on = false;  // the page stopped asking
            }
            if (g_on) {
                want = g_want;
                seq = g_seq;
            }
        }
        if (seq == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        // One stream: a rate, until the rate changes or Listen stops.
        const uint32_t rate = porta_listen_rate_hz(want.rate);
        const uint8_t stream_rate = want.rate;
        listen_spectrum_init(&spectrum, rate, false, kRowsPerSecond);
        std::vector<Tone> tones;
        double tones_center = 0;
        bool audio = false, audio_stale = true, center_moved = false;
        uint16_t row_number = 0;
        uint32_t audio_sent = 0, noise = 0x1234567u + gen;
        uint8_t audio_out[PORTA_LISTEN_AUDIO_BYTES_MAX];
        size_t audio_held = 0;
        uint64_t produced = 0;
        const auto began = clock::now();
        auto next_status = began;
        ++gen;
        while (true) {
            bool on = false;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                if (g_on && clock::now() - g_heard > std::chrono::milliseconds(PORTA_LISTEN_HOLD_MS)) {
                    g_on = false;
                }
                on = g_on;
                if (on && g_seq != seq) {
                    const porta_listen_t now = g_want;
                    seq = g_seq;
                    audio_stale = audio_stale || now.carrier_hz != want.carrier_hz || now.side != want.side ||
                                  now.center_hz != want.center_hz;
                    center_moved = center_moved || now.center_hz != want.center_hz;
                    if (now.center_hz != want.center_hz || now.view_lo_hz != want.view_lo_hz ||
                        now.view_hi_hz != want.view_hi_hz) {
                        ++gen;
                        listen_spectrum_release(&spectrum);
                    }
                    want = now;
                    next_status = clock::now();
                }
            }
            if (!on || want.rate != stream_rate) {
                break;
            }
            if (tones.empty() || tones_center != want.center_hz) {
                // The band's tones that this stream holds, from where it is tuned.
                tones.clear();
                tones_center = want.center_hz;
                int voice = 0;
                for (const Signal& s : kBand) {
                    const int first = s.kind == 'u' || s.kind == 'l' ? 0 : -1;
                    for (int k = first; k < (first == 0 ? 12 : 0); ++k) {
                        double hz = s.hz - tones_center;
                        if (first == 0) {
                            hz += (s.kind == 'u' ? 1.0 : -1.0) * (300.0 + 200.0 * k);
                        }
                        if (std::fabs(hz) > rate * 0.49) {
                            continue;
                        }
                        const double w = 2.0 * M_PI * hz / rate;
                        Tone t;
                        t.step = {static_cast<float>(std::cos(w)), static_cast<float>(std::sin(w))};
                        // A voice is strongest in its low middle.
                        t.amp = s.amp * (first == 0 ? 1.0f / (1.0f + 0.15f * static_cast<float>(k)) : 1.0f);
                        t.voice = first == 0 ? voice : -1;
                        t.keyed = s.kind == 'c';
                        t.picture = s.kind == 'p';
                        tones.push_back(t);
                    }
                    ++voice;
                }
            }
            if (audio_stale) {
                audio_stale = false;
                const int32_t carrier = static_cast<int32_t>(want.carrier_hz) - static_cast<int32_t>(want.center_hz);
                if (audio && want.carrier_hz != 0 && audio_dsp.side == want.side) {
                    audio = listen_audio_retune(&audio_dsp, carrier) || listen_audio_init(&audio_dsp, rate, false, carrier, want.side);
                    if (audio && center_moved) {
                        listen_audio_settle(&audio_dsp);  // as the firmware's task does
                    }
                } else {
                    if (audio_held > 0) {
                        // Another side is another rate: what is held of the last goes before the status says so.
                        uint8_t frame[PORTA_PROTO_MAX_FRAME];
                        push_frame(frame, porta_proto_encode_listen_audio(audio_sent, audio_out, audio_held, frame, sizeof frame));
                        audio_sent += static_cast<uint32_t>(audio_held);
                        audio_held = 0;
                    }
                    audio = want.carrier_hz != 0 && listen_audio_init(&audio_dsp, rate, false, carrier, want.side);
                }
                center_moved = false;
                next_status = clock::now();
            }
            if (clock::now() >= next_status) {
                porta_listen_status_t st{};
                st.gen = gen;
                st.now = want;
                st.bins = kRowBins;
                st.floor_db = static_cast<int16_t>(LISTEN_ROW_FLOOR_DB);
                const float level = audio ? listen_audio_level_db(&audio_dsp) : -200.0f;
                st.level_db = static_cast<int8_t>(level < -128.0f ? -128.0f : level > 0.0f ? 0.0f : level);
                st.lna_db = 20;
                st.flags = static_cast<uint8_t>((audio ? PORTA_LISTEN_FLAG_AUDIO : 0) |
                                                (audio && listen_audio_locked(&audio_dsp) ? PORTA_LISTEN_FLAG_LOCKED : 0) |
                                                (audio && listen_audio_lean(&audio_dsp) > 0 ? PORTA_LISTEN_FLAG_UPPER : 0) |
                                                (audio && listen_audio_lean(&audio_dsp) < 0 ? PORTA_LISTEN_FLAG_LOWER : 0));
                uint8_t frame[PORTA_PROTO_MAX_FRAME];
                push_frame(frame, porta_proto_encode_listen_status(&st, frame, sizeof frame));
                next_status = clock::now() + std::chrono::seconds(1);
            }

            // As many samples as the clock says are due, a fiftieth of a second at a time.
            const double elapsed = std::chrono::duration<double>(clock::now() - began).count();
            uint64_t due = static_cast<uint64_t>(elapsed * rate);
            if (due > produced + rate / 4) {
                produced = due - rate / 4;  // a stall is skipped, as a radio's lost packets are
            }
            const size_t block = rate / 50;
            if (due < produced + block) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            iq.assign(block * 2, 0.0f);
            const double t0 = static_cast<double>(produced) / rate;
            for (Tone& t : tones) {
                // Its loudness for this fiftieth of a second, reached by a ramp of 5 ms: a syllable's rise and
                // fall, or a key going down and up without a click.
                float target = t.amp;
                if (t.voice >= 0) {
                    const double syl = std::sin(2.0 * M_PI * (3.1 + 0.4 * t.voice) * t0 + t.voice);
                    target *= static_cast<float>(syl > -0.3 ? 0.35 + 0.65 * (syl + 0.3) / 1.3 : 0.0);
                } else if (t.keyed) {
                    // Dits and dahs: "CQ" over and over, a unit of 60 ms (20 words a minute).
                    static const char kKey[] = "1110101110100011101110101110000000";
                    target *= kKey[static_cast<size_t>(t0 / 0.06) % (sizeof kKey - 1)] == '1' ? 1.0f : 0.0f;
                }
                const float ramp = t.amp / (0.005f * static_cast<float>(rate));
                for (size_t i = 0; i < block; ++i) {
                    std::complex<float> step = t.step;
                    if (t.picture) {
                        const double hz = picture_hz(static_cast<double>(produced + i) / rate);
                        target = hz > 0.0 ? t.amp : 0.0f;
                        step *= std::polar(1.0f, static_cast<float>(2.0 * M_PI * hz / rate));
                    }
                    t.now += std::max(-ramp, std::min(ramp, target - t.now));
                    iq[2 * i] += t.now * t.at.real();
                    iq[2 * i + 1] += t.now * t.at.imag();
                    t.at *= step;
                }
                t.at /= std::abs(t.at);
            }
            for (size_t i = 0; i < block * 2; ++i) {
                // Four uniforms summed: near enough to the bell of real noise.
                float n = 0;
                for (int k = 0; k < 4; ++k) {
                    n += static_cast<float>(xorshift(&noise) & 0xFFFF) / 65536.0f;
                }
                iq[i] += (n - 2.0f) * kNoise * 1.73f;
            }
            produced += block;

            if (listen_spectrum_feed(&spectrum, iq.data(), block)) {
                uint8_t row[kRowBins];
                if (listen_spectrum_row(&spectrum, static_cast<int32_t>(want.view_lo_hz) - static_cast<int32_t>(want.center_hz),
                                        static_cast<int32_t>(want.view_hi_hz) - static_cast<int32_t>(want.center_hz), row,
                                        kRowBins)) {
                    for (int at = 0; at < kRowBins; at += PORTA_LISTEN_ROW_BYTES_MAX) {
                        const int n = std::min<int>(kRowBins - at, PORTA_LISTEN_ROW_BYTES_MAX);
                        uint8_t frame[PORTA_PROTO_MAX_FRAME];
                        push_frame(frame, porta_proto_encode_listen_row(gen, row_number, static_cast<uint16_t>(at), row + at,
                                                                        static_cast<size_t>(n), frame, sizeof frame));
                    }
                    ++row_number;
                }
                listen_spectrum_release(&spectrum);
            }
            if (audio) {
                uint8_t ulaw[512];
                const int n = listen_audio_process(&audio_dsp, iq.data(), block, ulaw, sizeof ulaw);
                for (int i = 0; i < n; ++i) {
                    audio_out[audio_held++] = ulaw[i];
                    if (audio_held == sizeof audio_out) {
                        uint8_t frame[PORTA_PROTO_MAX_FRAME];
                        push_frame(frame, porta_proto_encode_listen_audio(audio_sent, audio_out, audio_held, frame, sizeof frame));
                        audio_sent += static_cast<uint32_t>(audio_held);
                        audio_held = 0;
                    }
                }
            }
        }
    }
}

}  // namespace

std::string sim_listen_post(const std::string& body, bool radio_is_hl2)
{
    porta_listen_t want{};
    bool on = false, ok = false;
    if (body.compare(0, 3, "off") == 0) {
        ok = true;
    } else {
        unsigned long rate = 0, center = 0, lo = 0, hi = 0, carrier = 0;
        char side[4] = {0};
        if (sscanf(body.c_str(), "on %lu %lu %lu %lu %lu %3s", &rate, &center, &lo, &hi, &carrier, side) == 6 &&
            (std::strcmp(side, "usb") == 0 || std::strcmp(side, "lsb") == 0 || std::strcmp(side, "am") == 0)) {
            for (uint8_t r = PORTA_LISTEN_RATE_48K; r <= PORTA_LISTEN_RATE_384K; ++r) {
                if (porta_listen_rate_hz(r) == rate) {
                    want.rate = r;
                    ok = true;
                }
            }
            want.center_hz = static_cast<uint32_t>(center);
            want.view_lo_hz = static_cast<uint32_t>(lo);
            want.view_hi_hz = static_cast<uint32_t>(hi);
            want.carrier_hz = static_cast<uint32_t>(carrier);
            want.side = side[0] == 'l' ? PORTA_LISTEN_SIDE_LOWER : side[0] == 'a' ? PORTA_LISTEN_SIDE_AM : PORTA_LISTEN_SIDE_UPPER;
            on = true;
        }
    }
    // Through the wire's own codec, which refuses what the main board would.
    uint8_t frame[PORTA_PROTO_MAX_FRAME];
    if (!ok || porta_proto_encode_listen(on, &want, frame, sizeof frame) == 0) {
        return "{\"ok\":false,\"why\":\"malformed\"}";
    }
    if (on && !radio_is_hl2 && want.rate != PORTA_LISTEN_RATE_48K) {
        return "{\"ok\":false,\"why\":\"not a frequency this radio hears\"}";  // a QMX's audio is 48 kHz
    }
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_started) {
        g_started = true;
        listen_ring_init(&g_ring, g_ring_buf, kRingBytes, 0);
        listen_ring_init(&g_rows, g_rows_buf, kRowsBytes, 0);
        std::thread(run).detach();
    }
    if (on && (!g_on || std::memcmp(&want, &g_want, sizeof want) != 0)) {
        g_want = want;
        ++g_seq;
        if (g_seq == 0) {
            ++g_seq;
        }
    }
    g_on = on;
    g_heard = std::chrono::steady_clock::now();
    return "{\"ok\":true}";
}

std::string sim_listen_data(uint32_t since, uint32_t rows_since)
{
    std::string out(kReplyBytes, '\0');
    size_t n = 0;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_started) {
            listen_ring_init(&g_ring, nullptr, 0, 0);
            listen_ring_init(&g_rows, nullptr, 0, 0);
        }
        n = listen_reply(&g_ring, &g_rows, since, rows_since, reinterpret_cast<uint8_t*>(&out[0]), kReplyBytes);
    }
    out.resize(n);
    return out;
}

bool sim_listen_on()
{
    std::lock_guard<std::mutex> lock(g_mu);
    return g_on;
}
