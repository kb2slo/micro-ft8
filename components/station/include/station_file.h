#pragma once

#include <string>

#include "station.h"

// station.json, the station's settings file (docs/architecture/main_board.md, The settings file). No
// ESP-IDF: host tests and firmware both link this.
//
// The file names the app, its format and the build that last wrote it, then the settings every radio
// shares ("station") and a section for each radio ("radios"), named by the radio. The firmware works
// from the flat StationSettings, which is the shared settings with one radio's section laid over them.
// A member this build does not know is kept when the file is written again, so a build rolled back to
// does not drop what a newer one saved.

struct StationFile;  // a parsed station.json, the members this build does not know included

// An empty file, and one read from text: nullptr when the text is not a JSON object.
StationFile* station_file_new();
StationFile* station_file_parse(const std::string& text);
void station_file_free(StationFile* file);

// The name a radio's section goes by: its kind, "qmx" or "hl2" (kStationRadio*).
const char* station_radio_section(int radio);

// Lays the file's settings over *io: the shared ones, then `radio`'s section when the file has one.
// A member that is missing, or holds what the CONFIG write of its key would not take, leaves *io as
// it was, so the caller's defaults stand.
void station_file_get(const StationFile* file, const char* radio, StationSettings* io);

bool station_file_has_radio(const StationFile* file, const char* radio);

// Puts the settings into the file: the shared ones, and `radio`'s section, made when it is not there.
// `written_by` is the build doing it. Members this build does not know are left as they are.
void station_file_put(StationFile* file, const char* radio, const StationSettings& in, const char* written_by);

// The radio changed from `from` to `to`: the settings in *io, which were in force, go to `from`'s
// section, and `to`'s are laid over them. A radio with no section yet keeps them, so it starts from
// the last radio's.
void station_file_switch_radio(StationFile* file, const char* from, const char* to, StationSettings* io,
                               const char* written_by);

// The file as text.
std::string station_file_text(const StationFile* file);

// The file as text for a reader who is not the station: on one line, each secret masked as an open
// read's is (station_mask_secret()), in every place this build knows one.
std::string station_file_text_masked(const StationFile* file);

// Where the file is kept, as four operations, so a host test stands in for flash. `write_atomic`
// leaves the whole new content under `name` or what was there before; `rename` replaces `to`.
struct StationFs {
    bool (*read)(const char* name, std::string* out);
    bool (*write_atomic)(const char* name, const std::string& content);
    bool (*rename)(const char* from, const char* to);
    bool (*remove)(const char* name);
};

constexpr char kStationFileName[] = "station.json";
constexpr char kStationFileLastGood[] = "station.bak";  // the file as it stood before the last write
constexpr char kStationFileOld[] = "Station.txt";       // read once, then deleted (station_store_load())

enum class StationLoad {
    Fresh,      // nothing saved yet: an empty file
    File,       // station.json
    LastGood,   // station.json was missing or would not parse: station.bak
    Converted,  // Station.txt, written out as station.json and deleted
};

// Reads the station's file: station.json, else the last-good copy, else a Station.txt converted over
// `defaults` (by exception to AGENTS.md, Before 1.0; ROADMAP row mtd6: deleted once both P4s have
// converted), else an empty file. Never nullptr.
StationFile* station_store_load(const StationFs& fs, const StationSettings& defaults, const char* written_by,
                                StationLoad* how);

// Writes the file. The one there becomes the last-good copy first, when it parses: a file that does
// not is never put over a copy that does. A power cut at any point leaves the old settings or the
// new, readable by station_store_load().
bool station_store_save(const StationFs& fs, const StationFile* file);

// Deletes the station's settings: the file, its last-good copy, and a Station.txt not yet converted,
// so nothing brings them back at the next start. False when one of them is there and will not go.
bool station_store_clear(const StationFs& fs);
