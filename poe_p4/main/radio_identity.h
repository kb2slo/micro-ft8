#pragma once

// Which radio is attached (docs/architecture/main_board.md, The settings file): once a QMX's own
// settings are read at a link-up, or an HL2 has answered discovery, the station's settings switch to
// that radio's section.

// Call from the main loop. `busy`: transmitting, Tune, an amp prime or a sweep, which wait it out.
void radio_identity_tick(bool busy);

// True once the attached radio's own section is the one in force: it has said who it is, the station's
// radio is not a QMX, or it has been linked five seconds without its settings being read. The dial is
// not set at a link-up before this, so it is never set from another radio's band
// (docs/architecture/radio.md, The radio's identity).
bool radio_identity_settled();
