// Writes a message as our encoder packs it, as FT8 audio, so WSJT-X's own decoder can be asked what it makes of it:
//
//     tests/tx_e2e/build/ours_wav "CQ 3DA0XYZ KG53" /tmp/260101_000000.wav && jt9 -8 /tmp/260101_000000.wav
//
// Not a test: it needs WSJT-X. It is how the "WSJT-X reads ours as" lines in test_ft8code_golden.cpp's
// exceptions were found, and how to check them against another WSJT-X.

#include <cstdio>
#include <cstring>
#include <vector>

#include "callsign_hashtable.h"
#include "decode_helper.h"
#include "synth.h"

extern "C" {
#include "ft8/constants.h"
#include "ft8/encode.h"
}

int main(int argc, char** argv)
{
    if (argc != 3) {
        printf("usage: %s \"<message>\" <out.wav>\n", argv[0]);
        return 2;
    }
    hashtable_init();
    ftx_message_t msg;
    if (ftx_message_encode(&msg, &hash_if, argv[1]) != FTX_MESSAGE_RC_OK) {
        printf("our encoder refuses \"%s\"\n", argv[1]);
        return 1;
    }
    uint8_t tones[FT8_NN];
    ft8_encode(msg.payload, tones);
    const int rate = 12000;
    std::vector<float> slot(rate * 15, 0.0f), signal(rate * 13);
    int n = 0;
    synth_fsk(tones, FT8_NN, FT8_SYMBOL_PERIOD, 1500.0f, 1.0f / FT8_SYMBOL_PERIOD, rate, 0.3f, signal.data(), &n);
    memcpy(slot.data() + rate / 2, signal.data(), static_cast<size_t>(n) * sizeof(float));
    return write_wav(argv[2], slot.data(), static_cast<int>(slot.size()), rate) == 0 ? 0 : 1;
}
