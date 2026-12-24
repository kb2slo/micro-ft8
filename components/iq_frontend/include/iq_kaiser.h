// Kaiser-windowed sinc design, as iq_frontend's filters are designed, for a second front end to design its own
// by (components/listen_dsp's wide channel). Not real-time: these call libm.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Kaiser's estimate of the taps for a given attenuation and transition (as a fraction of fs).
int iq_kaiser_taps(double attenuation_db, double transition);

// The window's shape for that attenuation.
double iq_kaiser_beta(double attenuation_db);

// Windowed sinc, cutoff `cutoff` as a fraction of fs, at offset n from the middle of `taps`. Not normalised.
double iq_kaiser_sinc(int n, int taps, double cutoff, double beta);

#ifdef __cplusplus
}
#endif
