#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"

enum class StorageOwner : uint8_t {
    UNAVAILABLE,
    FIRMWARE,
    TRANSITION,
};

enum class StorageOpenMode : uint8_t {
    READ,
    WRITE_TRUNCATE,
    APPEND,
};

struct StorageStream;

esp_err_t storage_service_init();
StorageOwner storage_service_owner();
bool storage_service_firmware_available();
size_t storage_service_open_stream_count();

bool storage_file_exists(const std::string& name);
bool storage_file_remove(const std::string& name);
bool storage_file_list(std::vector<std::string>& files);
bool storage_file_read_text(const std::string& name, std::string& content);
bool storage_file_write_atomic(const std::string& name, const std::string& content);
// Renames `from` to `to`, replacing a `to` that is there. False when `from` is missing.
bool storage_file_rename(const std::string& from, const std::string& to);
// A file's size in bytes. False when it is missing or storage is not the firmware's.
bool storage_file_size(const std::string& name, size_t* size_out);
// Reads a whole file into `buffer`. False when it is missing, unreadable, or longer than `capacity`.
bool storage_file_read_into(const std::string& name, uint8_t* buffer, size_t capacity, size_t* len_out);
// Cuts a file to its first `size` bytes, and makes that durable.
bool storage_file_truncate(const std::string& name, size_t size);
// Appends `content` to the end of `name`, creating it (with `header_if_new` first) when missing or empty.
// All or nothing: when it fails, the file is cut back to its length before, so a partial write never stays.
bool storage_file_append(const std::string& name,
                         const std::string& content,
                         const std::string& header_if_new = "",
                         bool sync_to_flash = false);

StorageStream* storage_stream_open(const std::string& name, StorageOpenMode mode);
size_t storage_stream_read(StorageStream* stream, void* data, size_t size);
bool storage_stream_read_line(StorageStream* stream, char* line, size_t line_size);
size_t storage_stream_write(StorageStream* stream, const void* data, size_t size);
bool storage_stream_seek(StorageStream* stream, long offset, int whence);
long storage_stream_tell(StorageStream* stream);
long storage_stream_size(StorageStream* stream);
bool storage_stream_sync(StorageStream* stream);
void storage_stream_close(StorageStream* stream);

bool storage_service_flush_all();

// Size of the storage partition and how much of it is in use, in bytes. False when firmware
// does not own storage right now (USB mass storage has it) or the filesystem will not say.
bool storage_service_info(size_t* total_out, size_t* used_out);
