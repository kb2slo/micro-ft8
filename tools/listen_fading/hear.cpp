// Listen's AM audio of a file of I/Q, with how long the loop was locked and how long one sideband was heard
// alone: fading.py builds and runs this.
//
//   hear in.iq out.s16
//
// in.iq is float32 I and Q at 48 kHz, the station's carrier 3 kHz above the centre; out.s16 is the audio, 16-bit
// at 12 kHz.
#include <cstdint>
#include <cstdio>

extern "C" {
#include "listen_dsp.h"
}

int main(int argc, char** argv)
{
    if (argc != 3) {
        return 2;
    }
    FILE* in = fopen(argv[1], "rb");
    FILE* out = fopen(argv[2], "wb");
    static listen_audio_t audio;
    if (!in || !out || !listen_audio_init(&audio, 48000, false, 3000, LISTEN_SIDE_AM)) {
        return 1;
    }
    float iq[2 * 126];
    uint8_t ulaw[256];
    long packets = 0, locked = 0, upper = 0, lower = 0;
    size_t n;
    while ((n = fread(iq, 2 * sizeof(float), 126, in)) > 0) {
        const int made = listen_audio_process(&audio, iq, n, ulaw, sizeof ulaw);
        for (int i = 0; i < made; ++i) {
            const int16_t v = listen_ulaw_decode(ulaw[i]);
            fwrite(&v, sizeof v, 1, out);
        }
        packets++;
        locked += listen_audio_locked(&audio);
        upper += listen_audio_lean(&audio) > 0;
        lower += listen_audio_lean(&audio) < 0;
    }
    printf("%.0f %.0f %.0f\n", 100.0 * locked / packets, 100.0 * upper / packets, 100.0 * lower / packets);
    fclose(out);
    return 0;
}
