#pragma once

// Which radio is attached (docs/architecture/main_board.md, The settings file): once a QMX's own
// settings are read at a link-up, the station's settings switch to that radio's section.

// Call from the main loop. `busy`: transmitting, Tune, an amp prime or a sweep, which wait it out.
void radio_identity_tick(bool busy);
