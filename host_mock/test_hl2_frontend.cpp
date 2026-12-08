// The HL2's receive front end (components/hl2_proto/include/hl2_rx_frontend.h, through components/iq_frontend):
// with the receiver's NCO on the dial, a signal above the dial, as the HL2 sends it (Q negated, found on the bench
// 2026-11-03), comes out at that audio frequency, and one below it is rejected. Mirrored, nothing decodes.

#include <cmath>
#include <cstdio>
#include <vector>

#include "hl2_rx_frontend.h"

static int g_fails = 0;

static void expect(bool ok, const char* msg)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// Power at hz in the output (Goertzel), after the filters have settled.
static double tone_power(const std::vector<float>& x, double hz, double rate)
{
    const double w = 2.0 * M_PI * hz / rate;
    const double c = 2.0 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (size_t i = x.size() / 4; i < x.size(); ++i) {
        const double s0 = x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}

// A complex tone `offset_hz` from the NCO (negative: below the dial) as the HL2 sends it, I = cos and Q = -sin,
// 1 s at 48 kHz, through the HL2's front end, or one centred center_hz from the NCO.
static std::vector<float> run(double offset_hz, double center_hz = kHl2RxFrontendConfig.center_hz)
{
    static iq_frontend_t fe;
    iq_frontend_config_t config = kHl2RxFrontendConfig;
    config.center_hz = center_hz;
    expect(iq_frontend_init(&fe, &config) == IQ_FRONTEND_OK, "the HL2's configuration is accepted");
    const size_t frames = 48000;
    std::vector<float> iq(2 * frames);
    for (size_t n = 0; n < frames; ++n) {
        const double ph = 2.0 * M_PI * offset_hz * n / 48000.0;
        iq[2 * n] = 0.25f * static_cast<float>(std::cos(ph));      // I
        iq[2 * n + 1] = -0.25f * static_cast<float>(std::sin(ph));  // Q, as the HL2 sends it
    }
    std::vector<float> out(iq_frontend_output_capacity(&fe, frames));
    const int n = iq_frontend_process(&fe, iq.data(), frames, out.data(), out.size());
    out.resize(n > 0 ? n : 0);
    return out;
}

int main()
{
    const double rate = kHl2RxFrontendConfig.output_rate_hz;
    // Above the dial against below it is the whole test of orientation: iq_frontend_nco_hz() includes the front
    // end's own shift into the audio band, so it is not where the dial sits.

    const double up1000 = tone_power(run(1000.0), 1000.0, rate);
    const double down1000 = tone_power(run(-1000.0), 1000.0, rate);
    expect(up1000 > 0, "a tone 1 kHz above the dial comes out");
    const double reject_db = 10.0 * std::log10(up1000 / (down1000 + 1e-30));
    printf("1 kHz above against 1 kHz below the dial: %.1f dB\n", reject_db);
    expect(reject_db > 40.0, "one 1 kHz below the dial is rejected by more than 40 dB");

    // Flat across FT8's band: 500 Hz to 2.5 kHz within 1 dB of 1 kHz.
    for (double hz : {500.0, 1500.0, 2500.0}) {
        const double p = tone_power(run(hz), hz, rate);
        const double db = 10.0 * std::log10(p / up1000);
        printf("%.0f Hz above the dial: %+.2f dB against 1 kHz\n", hz, db);
        expect(std::fabs(db) < 1.0, "flat across 500 Hz to 2.5 kHz");
    }

    // FT4 beside FT8 on one receiver: the NCO stays on FT8's dial where FT4 fits, and goes midway where it does not.
    // FT4's dial minus FT8's, in Hz, from webapp/app/bands.js.
    const int32_t m80 = 2000, m60 = 0, m40 = -26500, m20 = 6000, m2 = -4000, m15 = 66000, m10 = 106000;
    for (int32_t apart : {m80, m60, m20, m2, 3000, 4000, 5000}) {
        expect(hl2_iq_channel_refusal(apart) == nullptr, "a standard pair a few kHz apart is heard together");
        expect(hl2_iq_nco_shift_hz(apart) == 0, "with the NCO on FT8's dial");
    }
    expect(hl2_iq_channel_refusal(m40) == nullptr, "40 m's pair, 26.5 kHz apart, is heard together");
    expect(hl2_iq_nco_shift_hz(m40) == -13250, "with the NCO midway");
    expect(hl2_iq_channel_center_hz(0, -13250) == 14750.0, "FT8's channel 14,750 Hz above it");
    expect(hl2_iq_channel_center_hz(m40, -13250) == -11750.0, "and FT4's 11,750 Hz below");
    expect(hl2_iq_channel_refusal(m15) != nullptr && hl2_iq_channel_refusal(m10) != nullptr,
           "15 m's and 10 m's pairs, 66 and 106 kHz apart, are not");
    expect(hl2_iq_nco_shift_hz(17000) == 0 && hl2_iq_nco_shift_hz(17001) == 8500,
           "FT4 above FT8 stays on FT8's dial until its audio would pass the edge");
    expect(hl2_iq_nco_shift_hz(-20000) == 0 && hl2_iq_nco_shift_hz(-20001) == -10000, "and below it likewise");
    expect(hl2_iq_channel_refusal(34000) == nullptr && hl2_iq_channel_refusal(34001) != nullptr &&
           hl2_iq_channel_refusal(-34000) == nullptr && hl2_iq_channel_refusal(-34001) != nullptr,
           "34 kHz apart either way is the furthest");
    // Every pair heard together has both channels' audio inside the window.
    for (int32_t apart = -kHl2Ft4BesideMaxHz; apart <= kHl2Ft4BesideMaxHz; apart += 1) {
        const int32_t shift = hl2_iq_nco_shift_hz(apart);
        for (int32_t dial : {0, apart}) {
            const double center = hl2_iq_channel_center_hz(dial, shift);
            if (std::fabs(center) + kHl2IqChannelHalfHz > kHl2IqWindowEdgeHz) {
                expect(false, "a channel heard together reaches past the window's edge");
                apart = kHl2Ft4BesideMaxHz;
                break;
            }
        }
    }
    // 40 m through the front ends as the P4 sets them: a station 1 kHz up FT4's channel comes out of FT4's front end
    // at 1 kHz and not of FT8's, and one 1 kHz up FT8's the other way round.
    {
        const int32_t shift = hl2_iq_nco_shift_hz(m40);
        const double ft8_center = hl2_iq_channel_center_hz(0, shift), ft4_center = hl2_iq_channel_center_hz(m40, shift);
        const double on_ft4 = (double)m40 - shift + 1000.0, on_ft8 = -(double)shift + 1000.0;  // against the NCO
        const double ft4_own = tone_power(run(on_ft4, ft4_center), 1000.0, rate);
        const double ft8_own = tone_power(run(on_ft8, ft8_center), 1000.0, rate);
        const double own_db = 10.0 * std::log10(ft4_own / up1000);
        const double ft4_in_ft8 = 10.0 * std::log10(ft4_own / (tone_power(run(on_ft4, ft8_center), 1000.0, rate) + 1e-30));
        const double ft8_in_ft4 = 10.0 * std::log10(ft8_own / (tone_power(run(on_ft8, ft4_center), 1000.0, rate) + 1e-30));
        printf("40 m: FT4's channel %+.2f dB against the dial's; the other channel's station %.1f and %.1f dB down\n",
               own_db, ft4_in_ft8, ft8_in_ft4);
        expect(std::fabs(own_db) < 0.1 && std::fabs(10.0 * std::log10(ft8_own / up1000)) < 0.1,
               "each 40 m channel comes out at the level the dial's does");
        expect(ft4_in_ft8 > 60.0 && ft8_in_ft4 > 60.0, "and the other channel's station is more than 60 dB down");
    }

    if (g_fails) {
        fprintf(stderr, "test_hl2_frontend: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("test_hl2_frontend: ok\n");
    return 0;
}
