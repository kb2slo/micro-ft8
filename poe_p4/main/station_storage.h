#pragma once

#include <string>

#include "station.h"

// The station's settings on flash: station.json through the storage service
// (docs/architecture/main_board.md, The settings file). Board wiring; the file's logic is
// components/station/station_file.cpp.

// Lays the saved settings over *io, which holds the defaults. Logs where they came from.
void station_storage_load(StationSettings* io);

// Saves the settings, to the section of the radio they name.
void station_storage_save(const StationSettings& settings);

// The radio changed from `radio_was` to io->radio: `radio_was`'s section takes the settings in force,
// and the new radio's are laid over *io. Not saved until station_storage_save().
void station_storage_switch_radio(int radio_was, StationSettings* io);

// The settings file as it would be saved now, on one line with its secrets masked, for a reader who
// is not the station (Port A's STATION_FILE). "" when there is none to give.
std::string station_storage_text_masked(const StationSettings& settings);

// Deletes the saved settings. False when a file would not go.
bool station_storage_clear();
