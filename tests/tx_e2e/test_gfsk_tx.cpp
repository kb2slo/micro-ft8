// The GFSK waveform the HL2 is handed (components/gfsk_tx), held to three things:
//
//   1. ft8_lib's own synthesiser, demo/gen_ft8.c's synth_gfsk(), compiled in from the pinned fork: the same
//      message at the same rate, sample by sample. That is the waveform WSJT-X makes; it ties ours to something
//      we did not write.
//   2. The definition, evaluated here in double precision at the HL2's 48 kHz: what the table, the interpolation
//      and the 32-bit phase cost against exact arithmetic, which bounds what they add to the spectrum.
//   3. Our decoder: the 48 kHz stream, cut to audio, decodes to the message that went in, FT8 and FT4.
//
// And its own contract: one stream whatever the size of the reads, a flat envelope between raised-cosine ends,
// an early stop that ramps down, and what gfsk_tx_begin() refuses.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "decode_helper.h"
#include "gfsk_tx.h"

extern "C" {
#include "ft8/constants.h"
#include "ft8/encode.h"
// demo/gen_ft8.c, built with its main() renamed (CMakeLists.txt).
void synth_gfsk(const uint8_t* symbols, int n_sym, float f0, float symbol_bt, float symbol_period, int signal_rate,
                float* signal);
}

namespace {

int g_failed = 0;

void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        ++g_failed;
    }
}

struct Mode {
    const char* name;
    ftx_protocol_t protocol;
    int n_symbols;
    float symbol_period;
    float bt;
};

const Mode kFt8 = {"FT8", FTX_PROTOCOL_FT8, FT8_NN, FT8_SYMBOL_PERIOD, kGfskTxBtFt8};
const Mode kFt4 = {"FT4", FTX_PROTOCOL_FT4, FT4_NN, FT4_SYMBOL_PERIOD, kGfskTxBtFt4};

std::vector<uint8_t> tones_of(const Mode& mode, const char* text)
{
    ftx_message_t msg;
    std::vector<uint8_t> tones(static_cast<size_t>(mode.n_symbols));
    if (ftx_message_encode(&msg, decode_get_hash_if(), text) != FTX_MESSAGE_RC_OK) {
        printf("FAIL  cannot encode \"%s\"\n", text);
        ++g_failed;
        return tones;
    }
    if (mode.protocol == FTX_PROTOCOL_FT4) {
        ft4_encode(msg.payload, tones.data());
    } else {
        ft8_encode(msg.payload, tones.data());
    }
    return tones;
}

// The whole transmission, read `chunk` frames at a time.
std::vector<float> generate(const std::vector<uint8_t>& tones, float base_hz, uint32_t per_symbol, float bt,
                            uint32_t rate, int chunk)
{
    static GfskTx g;
    std::vector<float> iq;
    if (!gfsk_tx_begin(&g, tones.data(), static_cast<int>(tones.size()), base_hz, per_symbol, bt, rate)) {
        return iq;
    }
    std::vector<float> buffer(static_cast<size_t>(2 * chunk));
    int n;
    while ((n = gfsk_tx_read(&g, buffer.data(), chunk)) > 0) {
        iq.insert(iq.end(), buffer.begin(), buffer.begin() + 2 * n);
    }
    return iq;
}

// 1. Against demo/gen_ft8.c at 6 kHz, where its arrays fit any stack. Its signal is sin(phase): our Q. It keeps
// its phase in a float, which over a transmission wanders about a milliradian from exact arithmetic (part 2
// shows ours does not), so that is as close as the two can be held; a wrong pulse is a hundred times further.
double worst_against_ft8_lib(const Mode& mode, float base_hz, float our_bt)
{
    const int rate = 6000;
    const uint32_t per_symbol = static_cast<uint32_t>(lroundf(rate * mode.symbol_period));
    const std::vector<uint8_t> tones = tones_of(mode, "CQ K1ABC FN42");
    std::vector<float> reference(static_cast<size_t>(mode.n_symbols) * per_symbol);
    synth_gfsk(tones.data(), mode.n_symbols, base_hz, mode.bt, mode.symbol_period, rate, reference.data());
    const std::vector<float> iq = generate(tones, base_hz, per_symbol, our_bt, rate, 500);
    if (iq.size() != 2 * reference.size()) {
        return 1e9;
    }
    double worst = 0.0;
    for (size_t k = 0; k < reference.size(); ++k) {
        worst = std::fmax(worst, std::fabs(static_cast<double>(iq[2 * k + 1]) - reference[k]));
    }
    return worst;
}

void against_ft8_lib(const Mode& mode, float base_hz)
{
    const double limit = 5e-3;
    const double worst = worst_against_ft8_lib(mode, base_hz, mode.bt);
    char what[160];
    snprintf(what, sizeof what, "%s at %.0f Hz is ft8_lib's synth_gfsk(), sample by sample (worst %.1e, limit %.0e)",
             mode.name, base_hz, worst, limit);
    check(worst < limit, what);
}

// The comparison above has to be able to fail: FT8 shaped with FT4's pulse is caught by a wide margin.
void wrong_pulse_is_caught()
{
    const double worst = worst_against_ft8_lib(kFt8, 1500.0f, kGfskTxBtFt4);
    char what[160];
    snprintf(what, sizeof what, "FT8 with FT4's pulse is not ft8_lib's FT8 (worst %.1e, over 5e-2)", worst);
    check(worst > 5e-2, what);
}

// 2. Against the definition in double precision at 48 kHz, amplitude and phase apart. Amplitude is the sine
// table's doing: an error there is a spur. Phase carries one more thing, the per-sample step rounded to 2^-32 of
// a turn: up to half a step each sample, 5 microhertz, which over an FT8 transmission's 607,000 samples adds up
// to under a milliradian of slow drift and is no part of the spectrum.
void against_definition(const Mode& mode, float base_hz, uint32_t per_symbol)
{
    const double amplitude_limit = 2e-5, phase_limit = 1e-3;
    const uint32_t rate = 48000;
    const std::vector<uint8_t> tones = tones_of(mode, "K1ABC W9XYZ R-09");
    const std::vector<float> iq = generate(tones, base_hz, per_symbol, mode.bt, rate, 126);
    const int n = mode.n_symbols;
    const size_t total = static_cast<size_t>(n) * per_symbol;
    const double k_gauss = M_PI * std::sqrt(2.0 / std::log(2.0));
    auto pulse = [&](double t) {  // t: symbols from the pulse's centre
        return (std::erf(k_gauss * mode.bt * (t + 0.5)) - std::erf(k_gauss * mode.bt * (t - 0.5))) / 2.0;
    };
    auto tone_at = [&](int i) { return static_cast<double>(tones[static_cast<size_t>(i < 0 ? 0 : i >= n ? n - 1 : i)]); };
    const uint32_t ramp_samples = per_symbol / 8;
    double phase = 0.0, worst_amplitude = 0.0, worst_phase = 0.0;
    const bool same_length = iq.size() == 2 * total;
    for (size_t k = 0; same_length && k < total; ++k) {
        const int at = static_cast<int>(k / per_symbol);
        const double into = static_cast<double>(k % per_symbol) / per_symbol;  // symbols into this one
        double tone = 0.0;
        for (int d = -1; d <= 1; ++d) {
            tone += tone_at(at + d) * pulse(into - d - 0.5);
        }
        double amplitude = 1.0;
        if (k < ramp_samples) {
            amplitude = (1.0 - std::cos(M_PI * k / ramp_samples)) / 2.0;
        } else if (total - 1 - k < ramp_samples) {
            amplitude = (1.0 - std::cos(M_PI * (total - 1 - k) / ramp_samples)) / 2.0;
        }
        const double i = iq[2 * k], q = iq[2 * k + 1];
        worst_amplitude = std::fmax(worst_amplitude, std::fabs(std::hypot(i, q) - amplitude));
        if (amplitude > 0.01) {  // a phase means nothing at the foot of a ramp
            const double off = std::atan2(q * std::cos(phase) - i * std::sin(phase), i * std::cos(phase) + q * std::sin(phase));
            worst_phase = std::fmax(worst_phase, std::fabs(off));
        }
        phase = std::fmod(phase + 2.0 * M_PI * (base_hz + tone * rate / per_symbol) / rate, 2.0 * M_PI);
    }
    char what[200];
    snprintf(what, sizeof what,
             "%s at %.0f Hz and 48 kHz is the definition in double precision (amplitude %.1e of %.0e, phase %.1e of %.0e rad)",
             mode.name, base_hz, worst_amplitude, amplitude_limit, worst_phase, phase_limit);
    check(same_length && worst_amplitude < amplitude_limit && worst_phase < phase_limit, what);
}

// 3. Through our decoder: I is the audio a receiver on the carrier hears; every fourth sample is 12 kHz, and
// nothing in the stream is near its 6 kHz edge.
void decodes(const Mode& mode, const char* text, float base_hz, uint32_t per_symbol)
{
    decode_clear_hashes();
    const std::vector<float> iq = generate(tones_of(mode, text), base_hz, per_symbol, mode.bt, 48000, 126);
    const int rate = 12000;
    std::vector<float> audio(static_cast<size_t>(rate) * (mode.protocol == FTX_PROTOCOL_FT4 ? 6 : 15), 0.0f);
    const size_t lead = rate / 2;  // the half second a transmission starts into its slot
    for (size_t k = 0; 4 * k < iq.size() / 2 && lead + k < audio.size(); ++k) {
        audio[lead + k] = 0.5f * iq[2 * 4 * k];
    }
    const DecodeResult result = decode_pcm(audio.data(), static_cast<int>(audio.size()), rate, mode.protocol);
    char want[64], got[64], what[160];
    normalize_text(text, want, sizeof want);
    normalize_text(result.text, got, sizeof got);
    snprintf(what, sizeof what, "%s \"%s\" at %.0f Hz decodes (got \"%s\")", mode.name, text, base_hz,
             result.found ? got : "nothing");
    check(result.found && strcmp(want, got) == 0, what);
}

void contract()
{
    const std::vector<uint8_t> tones = tones_of(kFt8, "CQ K1ABC FN42");
    const uint32_t per_symbol = 7680;
    const std::vector<float> whole = generate(tones, 1500.0f, per_symbol, kGfskTxBtFt8, 48000, 1 << 20);
    check(whole.size() == 2u * FT8_NN * per_symbol, "a transmission is its symbols times the samples in each, and then ends");
    check(generate(tones, 1500.0f, per_symbol, kGfskTxBtFt8, 48000, 126) == whole &&
              generate(tones, 1500.0f, per_symbol, kGfskTxBtFt8, 48000, 1) == whole,
          "the stream is the same read 126 frames at a time, or one, or all at once");

    const size_t frames = whole.size() / 2;
    const size_t ramp_samples = per_symbol / 8;
    double flat_worst = 0.0;
    bool rising = true, falling = true;
    auto magnitude = [&](size_t k) { return std::hypot(static_cast<double>(whole[2 * k]), whole[2 * k + 1]); };
    for (size_t k = ramp_samples; k < frames - ramp_samples; ++k) {
        flat_worst = std::fmax(flat_worst, std::fabs(magnitude(k) - 1.0));
    }
    for (size_t k = 1; k < ramp_samples; ++k) {
        rising = rising && magnitude(k) > magnitude(k - 1);
        falling = falling && magnitude(frames - 1 - k) > magnitude(frames - k);
    }
    check(flat_worst < 1e-5, "the envelope is flat between the ramps");
    check(magnitude(0) == 0.0 && magnitude(frames - 1) == 0.0 && rising && falling &&
              std::fabs(magnitude(ramp_samples / 2) - 0.5) < 1e-3,
          "the first and last eighth of a symbol ramp from and to nothing");

    static GfskTx g;
    float iq[2 * 400];
    gfsk_tx_begin(&g, tones.data(), FT8_NN, 1500.0f, per_symbol, kGfskTxBtFt8, 48000);
    for (int i = 0; i < 100; ++i) {
        gfsk_tx_read(&g, iq, 126);
    }
    gfsk_tx_stop(&g, 96);
    gfsk_tx_stop(&g, 5000);  // a second stop changes nothing
    const int tail = gfsk_tx_read(&g, iq, 400);
    bool down = tail == 96;
    for (int k = 1; k < tail; ++k) {
        down = down && std::hypot(iq[2 * k], iq[2 * k + 1]) < std::hypot(iq[2 * k - 2], iq[2 * k - 1]);
    }
    check(down && std::hypot(iq[2 * 95], iq[2 * 95 + 1]) < 1e-6 && gfsk_tx_read(&g, iq, 400) == 0 &&
              gfsk_tx_remaining(&g) == 0,
          "a stop ramps down over the samples asked for, then the stream is over");

    const uint8_t bad_tone[] = {0, 8, 1};
    GfskTx* r = &g;
    check(!gfsk_tx_begin(r, tones.data(), 0, 1500.0f, per_symbol, 2.0f, 48000) &&
              !gfsk_tx_begin(r, tones.data(), kGfskTxMaxSymbols + 1, 1500.0f, per_symbol, 2.0f, 48000) &&
              !gfsk_tx_begin(r, bad_tone, 3, 1500.0f, per_symbol, 2.0f, 48000) &&
              !gfsk_tx_begin(r, tones.data(), FT8_NN, 1500.0f, 4, 2.0f, 48000) &&
              !gfsk_tx_begin(r, tones.data(), FT8_NN, 1500.0f, per_symbol, 0.0f, 48000) &&
              !gfsk_tx_begin(r, tones.data(), FT8_NN, 23990.0f, per_symbol, 2.0f, 48000) &&
              !gfsk_tx_begin(r, tones.data(), FT8_NN, -24000.0f, per_symbol, 2.0f, 48000) &&
              !gfsk_tx_begin(r, nullptr, FT8_NN, 1500.0f, per_symbol, 2.0f, 48000) &&
              gfsk_tx_read(r, iq, 400) == 0,
          "no symbols, too many, a tone over 7, a symbol under 8 samples, no BT and a tone past the band edge are refused");
}

}  // namespace

int main()
{
    against_ft8_lib(kFt8, 1500.0f);
    against_ft8_lib(kFt4, 1500.0f);
    against_ft8_lib(kFt8, 2400.0f);
    wrong_pulse_is_caught();
    against_definition(kFt8, 1500.0f, 7680);
    against_definition(kFt4, 1500.0f, 2304);
    against_definition(kFt4, 7500.0f, 2304);   // FT4 beside FT8 on 20 m, sent from FT8's dial
    against_definition(kFt8, -11750.0f, 7680); // a channel below the carrier
    decodes(kFt8, "CQ K1ABC FN42", 1500.0f, 7680);
    decodes(kFt8, "K1ABC W9XYZ RR73", 2400.0f, 7680);
    decodes(kFt4, "CQ K1ABC FN42", 1500.0f, 2304);
    decodes(kFt4, "W9XYZ K1ABC -11", 600.0f, 2304);
    contract();
    printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
