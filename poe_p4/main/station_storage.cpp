#include "station_storage.h"

#include <string>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "station_file.h"
#include "storage_service.h"

namespace {

const char* TAG = "station_storage";

// station.json as it was read, kept so a save puts back the members this build does not know and the
// sections of the radios not in use.
StationFile* s_file;

// The section in use: the one named for the radio attached, once it has said who it is. "" until read.
std::string s_section;

const std::string& section(const StationSettings& settings)
{
    if (s_section.empty()) {
        s_section = station_file_section_in_use(s_file, settings.radio);
    }
    return s_section;
}

bool fs_read(const char* name, std::string* out)
{
    return storage_file_read_text(name, *out) && !out->empty();
}

bool fs_write_atomic(const char* name, const std::string& content)
{
    return storage_file_write_atomic(name, content);
}

bool fs_rename(const char* from, const char* to)
{
    return storage_file_rename(from, to);
}

bool fs_remove(const char* name)
{
    return storage_file_remove(name);
}

const StationFs kFs = {fs_read, fs_write_atomic, fs_rename, fs_remove};

const char* build()
{
    return esp_app_get_description()->version;
}

}  // namespace

void station_storage_load(StationSettings* io)
{
    if (!storage_service_firmware_available()) {
        ESP_LOGW(TAG, "storage not ready; using the default settings");
        return;
    }
    StationLoad how = StationLoad::Fresh;
    station_file_free(s_file);
    s_file = station_store_load(kFs, *io, build(), &how);
    // The shared settings name the radio and the radio names the section, so the file is read twice:
    // the second time with the section of the radio it says.
    station_file_get(s_file, nullptr, io);
    s_section.clear();
    station_file_get(s_file, section(*io).c_str(), io);
    switch (how) {
        case StationLoad::Fresh:
            ESP_LOGI(TAG, "no settings yet; using defaults");
            break;
        case StationLoad::File:
            ESP_LOGI(TAG, "loaded %s", kStationFileName);
            break;
        case StationLoad::LastGood:
            ESP_LOGW(TAG, "%s missing or unreadable: loaded the last-good copy", kStationFileName);
            break;
        case StationLoad::Converted:
            ESP_LOGI(TAG, "converted %s to %s", kStationFileOld, kStationFileName);
            break;
    }
}

void station_storage_save(const StationSettings& settings)
{
    if (!storage_service_firmware_available()) {
        ESP_LOGW(TAG, "save skipped: storage not ready");
        return;
    }
    if (!s_file) {
        // Storage was not ready at start: read the file now, so the save keeps what it holds beside this.
        s_file = station_store_load(kFs, settings, build(), nullptr);
    }
    station_file_put(s_file, section(settings).c_str(), settings, build());
    if (!station_store_save(kFs, s_file)) {
        ESP_LOGE(TAG, "%s write failed", kStationFileName);
        return;
    }
    ESP_LOGI(TAG, "%s saved", kStationFileName);
}

void station_storage_switch_radio(int radio_was, StationSettings* io, const StationSettings& defaults)
{
    if (!s_file) {
        return;
    }
    if (s_section.empty()) {
        s_section = station_file_section_in_use(s_file, radio_was);
    }
    const std::string to = station_file_section_in_use(s_file, io->radio);
    station_file_use_section(s_file, s_section, to, io, defaults, build());
    s_section = to;
}

bool station_storage_identify(const char* identity, StationSettings* io, const StationSettings& defaults)
{
    const std::string to = station_radio_section_of(io->radio, identity ? identity : "");
    if (!s_file || to.empty() || to == section(*io)) {
        return false;
    }
    ESP_LOGI(TAG, "radio %s: its settings are section %s (was %s)", identity, to.c_str(), s_section.c_str());
    station_file_use_section(s_file, s_section, to, io, defaults, build());
    s_section = to;
    station_storage_save(*io);
    return true;
}

const char* station_storage_section(const StationSettings& settings)
{
    return s_file ? section(settings).c_str() : station_radio_section(settings.radio);
}

std::string station_storage_text_masked(const StationSettings& settings)
{
    if (!s_file) {
        s_file = station_file_new();
    }
    // What is in force, a default never yet saved included: the reader sees the station as it is.
    station_file_put(s_file, section(settings).c_str(), settings, build());
    return station_file_text_masked(s_file);
}

bool station_storage_clear()
{
    if (!station_store_clear(kFs)) {
        return false;
    }
    station_file_free(s_file);
    s_file = station_file_new();
    s_section.clear();
    return true;
}
