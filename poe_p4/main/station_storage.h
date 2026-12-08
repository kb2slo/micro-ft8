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

// The other kind of radio was chosen (io->radio, from `radio_was`): the section in use takes the settings in force, and
// those of the last radio of the new kind are laid over *io, or `defaults`' bands and amplifier
// settings when there has been none. Not saved until station_storage_save().
void station_storage_switch_radio(int radio_was, StationSettings* io, const StationSettings& defaults);

// The radio said who it is (radio_control_get_identity(), or its model when it gives none). True when
// that changed the section in use, and so the settings in *io: saved, and the caller applies them.
bool station_storage_identify(const char* identity, StationSettings* io, const StationSettings& defaults);

// The name of the section in use, "qmx:<identity>", or the radio's kind before one has said who it is.
const char* station_storage_section(const StationSettings& settings);

// The settings file as it would be saved now, on one line with its secrets masked, for a reader who
// is not the station (Port A's STATION_FILE). "" when there is none to give.
std::string station_storage_text_masked(const StationSettings& settings);

// Deletes the saved settings. False when a file would not go.
bool station_storage_clear();
