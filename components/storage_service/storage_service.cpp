#include "storage_service.h"
#include "storage_format_guard.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {

constexpr char kPartitionLabel[] = "storage";
constexpr char kBasePath[] = "/storage";
constexpr char kStationFile[] = "station.json";
constexpr char kStationTemp[] = "station.tmp";
const char* TAG = "storage_service";

StaticSemaphore_t s_mutex_buffer;
SemaphoreHandle_t s_mutex;
StorageOwner s_owner = StorageOwner::UNAVAILABLE;
bool s_lfs_mounted = false;
size_t s_open_streams;

class StorageGuard {
public:
    StorageGuard() : held_(s_mutex && xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY) == pdTRUE) {}
    ~StorageGuard() {
        if (held_) {
            xSemaphoreGiveRecursive(s_mutex);
        }
    }
    bool held() const { return held_; }

private:
    bool held_;
};

// Whether the partition's first two blocks hold a LittleFS superblock (storage_format_guard.h). A partition that
// cannot be read is taken to hold one: unread is not empty.
bool partition_holds_littlefs() {
    const esp_partition_t* part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, kPartitionLabel);
    uint8_t block0[kStorageHeadBytes], block1[kStorageHeadBytes];
    if (!part || esp_partition_read(part, 0, block0, sizeof block0) != ESP_OK ||
        esp_partition_read(part, part->erase_size, block1, sizeof block1) != ESP_OK) {
        return true;
    }
    return storage_holds_littlefs(block0, block1);
}

bool firmware_owns_storage_locked() {
    return s_owner == StorageOwner::FIRMWARE && s_lfs_mounted;
}

bool normalize_name(const std::string& input, std::string& name) {
    name = input;
    const std::string prefix = std::string(kBasePath) + "/";
    if (name.compare(0, prefix.size(), prefix) == 0) {
        name.erase(0, prefix.size());
    }
    if (name.empty() || name.front() == '/' || name.find('\\') != std::string::npos ||
        name.find("..") != std::string::npos) {
        return false;
    }
    return true;
}

bool build_path(const std::string& input, std::string& path) {
    std::string name;
    if (!normalize_name(input, name)) {
        return false;
    }
    path = std::string(kBasePath) + "/" + name;
    return true;
}

bool sync_fd(int fd) {
    if (fd < 0) {
        return false;
    }
    if (fsync(fd) == 0) {
        return true;
    }
    // Some VFS FAT fds report ENOTSUP; caller must still have flushed writes.
    return errno == ENOTSUP || errno == EINVAL;
}

bool sync_file(FILE* file) {
    if (!file) {
        return false;
    }
    if (fflush(file) != 0) {
        return false;
    }
    return sync_fd(fileno(file));
}

// Temp names stay short (legacy FAT 8.3 habit); LittleFS allows longer.
std::string make_temp_name(const std::string& name) {
    if (name == kStationFile) {
        return kStationTemp;
    }
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0 && dot <= 8 &&
        name.size() - dot - 1 <= 3 && name.find('.', dot + 1) == std::string::npos) {
        return name.substr(0, dot) + ".tmp";
    }
    std::string base = name.substr(0, std::min<size_t>(name.size(), 8));
    return base + ".tmp";
}

bool flush_all_locked() {
    errno = 0;
    const int rc = fflush(nullptr);
    const int err_no = errno;
    ESP_LOGI(TAG, "flush: rc=%d errno=%d (%s)",
             rc, err_no, strerror(err_no));
    return rc == 0;
}

bool commit_temp_path(const std::string& final_path, const std::string& temp_path) {
    if (unlink(final_path.c_str()) != 0 && errno != ENOENT) {
        unlink(temp_path.c_str());
        return false;
    }
    if (rename(temp_path.c_str(), final_path.c_str()) != 0) {
        ESP_LOGE(TAG, "rename failed: %s -> %s", temp_path.c_str(), final_path.c_str());
        unlink(temp_path.c_str());
        return false;
    }
    return true;
}

bool write_atomic_file(const std::string& final_path,
                       const std::string& temp_path,
                       const std::string& content) {
    FILE* file = fopen(temp_path.c_str(), "wb");
    if (!file) {
        return false;
    }

    bool ok = content.empty() || fwrite(content.data(), 1, content.size(), file) == content.size();
    ok = ok && sync_file(file);
    if (fclose(file) != 0) {
        ok = false;
    }
    if (!ok) {
        unlink(temp_path.c_str());
        return false;
    }

    return commit_temp_path(final_path, temp_path);
}

bool write_atomic_locked(const std::string& input, const std::string& content) {
    if (!firmware_owns_storage_locked()) {
        return false;
    }

    std::string name;
    std::string final_path;
    if (!normalize_name(input, name) || !build_path(name, final_path)) {
        return false;
    }
    const std::string temp_name = make_temp_name(name);
    std::string temp_path;
    if (!build_path(temp_name, temp_path)) {
        return false;
    }

    return write_atomic_file(final_path, temp_path, content);
}

bool list_files_locked(std::vector<std::string>& files) {
    files.clear();
    if (!firmware_owns_storage_locked()) {
        return false;
    }

    DIR* dir = opendir(kBasePath);
    if (!dir) {
        return false;
    }

    while (dirent* entry = readdir(dir)) {
        const char* name = entry->d_name;
        if (!name || name[0] == '.') {
            continue;
        }
        std::string path;
        if (!build_path(name, path)) {
            continue;
        }
        struct stat info {};
        if (stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode)) {
            files.emplace_back(name);
        }
    }
    closedir(dir);
    return true;
}

}  // namespace

struct StorageStream {
    FILE* file = nullptr;
};

esp_err_t storage_service_init() {
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateRecursiveMutexStatic(&s_mutex_buffer);
        if (!s_mutex) {
            return ESP_ERR_NO_MEM;
        }
    }

    StorageGuard guard;
    if (!guard.held()) {
        return ESP_FAIL;
    }
    if (s_owner != StorageOwner::UNAVAILABLE) {
        return ESP_OK;
    }

    // I29: LittleFS on partition label "storage" (was FAT + TinyUSB MSC on "fatfs").
    esp_vfs_littlefs_conf_t conf = {};
    conf.base_path = kBasePath;
    conf.partition_label = kPartitionLabel;
    // Never by the mount itself: a mount that fails on a file system that is whole would erase it
    // (storage_format_guard.h). Formatted below, and only a partition with no LittleFS to lose.
    conf.format_if_mount_failed = false;
    // A partition table that gave `storage` more of the flash (docs/architecture/main_board.md, Flash
    // layout): the file system takes the room at the next mount, and one already that size is left alone.
    conf.grow_on_mount = true;
    conf.dont_mount = false;
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        if (partition_holds_littlefs()) {
            ESP_LOGE(TAG, "LittleFS on '%s' did not mount (%s) and is left as it is: no settings or log until a "
                          "start that mounts it (docs/architecture/main_board.md, Flash layout)",
                     kPartitionLabel, esp_err_to_name(err));
            return err;
        }
        ESP_LOGW(TAG, "'%s' holds no LittleFS: formatting it", kPartitionLabel);
        err = esp_littlefs_format(kPartitionLabel);
        if (err == ESP_OK) {
            err = esp_vfs_littlefs_register(&conf);
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LittleFS mount failed on '%s': %s", kPartitionLabel, esp_err_to_name(err));
        return err;
    }

    s_lfs_mounted = true;
    s_owner = StorageOwner::FIRMWARE;
    size_t total = 0, used = 0;
    if (esp_littlefs_info(kPartitionLabel, &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "initialized LittleFS %s on '%s' (%u / %u bytes used)", kBasePath,
                 kPartitionLabel, (unsigned)used, (unsigned)total);
    } else {
        ESP_LOGI(TAG, "initialized LittleFS %s on '%s'", kBasePath, kPartitionLabel);
    }
    return ESP_OK;
}

StorageOwner storage_service_owner() {
    StorageGuard guard;
    return guard.held() ? s_owner : StorageOwner::UNAVAILABLE;
}

bool storage_service_firmware_available() {
    StorageGuard guard;
    return guard.held() && firmware_owns_storage_locked();
}

bool storage_service_info(size_t* total_out, size_t* used_out) {
    StorageGuard guard;
    if (!guard.held() || !firmware_owns_storage_locked()) {
        return false;
    }
    size_t total = 0, used = 0;
    if (esp_littlefs_info(kPartitionLabel, &total, &used) != ESP_OK) {
        return false;
    }
    if (total_out) *total_out = total;
    if (used_out) *used_out = used;
    return true;
}

size_t storage_service_open_stream_count() {
    StorageGuard guard;
    return guard.held() ? s_open_streams : 0;
}

bool storage_file_exists(const std::string& name) {
    StorageGuard guard;
    std::string path;
    struct stat info {};
    return guard.held() && firmware_owns_storage_locked() && build_path(name, path) &&
           stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

bool storage_file_remove(const std::string& name) {
    StorageGuard guard;
    std::string path;
    return guard.held() && firmware_owns_storage_locked() && build_path(name, path) &&
           unlink(path.c_str()) == 0;
}

bool storage_file_list(std::vector<std::string>& files) {
    StorageGuard guard;
    return guard.held() && list_files_locked(files);
}

bool storage_file_read_text(const std::string& name, std::string& content) {
    StorageGuard guard;
    content.clear();
    std::string path;
    if (!guard.held() || !firmware_owns_storage_locked() || !build_path(name, path)) {
        return false;
    }

    FILE* file = fopen(path.c_str(), "rb");
    if (!file) {
        return false;
    }
    char buffer[512];
    while (true) {
        const size_t count = fread(buffer, 1, sizeof(buffer), file);
        if (count > 0) {
            content.append(buffer, count);
        }
        if (count < sizeof(buffer)) {
            break;
        }
    }
    const bool ok = ferror(file) == 0;
    fclose(file);
    return ok;
}

bool storage_file_write_atomic(const std::string& name, const std::string& content) {
    StorageGuard guard;
    return guard.held() && write_atomic_locked(name, content);
}

bool storage_file_rename(const std::string& from, const std::string& to) {
    StorageGuard guard;
    std::string from_path, to_path;
    if (!guard.held() || !firmware_owns_storage_locked() || !build_path(from, from_path) ||
        !build_path(to, to_path)) {
        return false;
    }
    // LittleFS replaces `to` in one step, so there is no moment with neither file.
    return rename(from_path.c_str(), to_path.c_str()) == 0;
}

bool storage_file_append(const std::string& name,
                         const std::string& content,
                         const std::string& header_if_new,
                         bool sync_to_flash) {
    StorageGuard guard;
    std::string path;
    if (!guard.held() || !firmware_owns_storage_locked() || !build_path(name, path)) {
        ESP_LOGW(TAG, "append skipped %s held=%d owner=%d",
                 name.c_str(), (int)guard.held(), (int)s_owner);
        return false;
    }
    (void)sync_to_flash;  // always sync; durable across power loss

    struct stat before {};
    const bool existed = stat(path.c_str(), &before) == 0 && S_ISREG(before.st_mode);
    const off_t size_before = existed ? before.st_size : 0;
    const bool need_header =
        !header_if_new.empty() && (!existed || size_before == 0);
    const off_t expected_grow =
        static_cast<off_t>((need_header ? header_if_new.size() : 0) + content.size());

    // Empty/missing files: same path as station.json (temp + fsync + rename).
    // fopen("ab") was creating a 0-byte dirent that never grew on this volume.
    if (size_before == 0) {
        std::string payload;
        payload.reserve(static_cast<size_t>(expected_grow));
        if (need_header) {
            payload.append(header_if_new);
        }
        payload.append(content);
        if (!write_atomic_locked(name, payload)) {
            ESP_LOGE(TAG, "append atomic create failed %s", path.c_str());
            return false;
        }
        struct stat after {};
        const bool sized = stat(path.c_str(), &after) == 0 && S_ISREG(after.st_mode);
        const off_t size_after = sized ? after.st_size : -1;
        if (expected_grow > 0 && (!sized || size_after < expected_grow)) {
            ESP_LOGE(TAG, "append atomic size mismatch %s after=%ld expected=%ld",
                     path.c_str(), (long)size_after, (long)expected_grow);
            return false;
        }
        ESP_LOGI(TAG, "append atomic ok %s -> %ld", path.c_str(), (long)size_after);
        return true;
    }

    // Growing an existing file: POSIX append + fsync (avoid stdio "ab").
    const int fd = open(path.c_str(), O_WRONLY | O_APPEND, 0);
    if (fd < 0) {
        ESP_LOGE(TAG, "append open failed %s errno=%d", path.c_str(), errno);
        return false;
    }
    bool ok = true;
    if (need_header && !header_if_new.empty()) {
        ok = write(fd, header_if_new.data(), header_if_new.size()) ==
             static_cast<ssize_t>(header_if_new.size());
    }
    if (ok && !content.empty()) {
        ok = write(fd, content.data(), content.size()) ==
             static_cast<ssize_t>(content.size());
    }
    ok = ok && sync_fd(fd);
    if (close(fd) != 0) {
        ok = false;
    }

    struct stat after {};
    const bool sized = stat(path.c_str(), &after) == 0 && S_ISREG(after.st_mode);
    const off_t size_after = sized ? after.st_size : -1;
    if (ok && expected_grow > 0 && (!sized || size_after < size_before + expected_grow)) {
        ESP_LOGE(TAG, "append size mismatch %s before=%ld after=%ld expected+=%ld",
                 path.c_str(), (long)size_before, (long)size_after, (long)expected_grow);
        ok = false;
    }
    if (!ok) {
        ESP_LOGE(TAG, "append failed %s errno=%d before=%ld after=%ld",
                 path.c_str(), errno, (long)size_before, (long)size_after);
        // A reader that keeps its own copy of the file's length (the QSO store) must find the file as it was.
        if (sized && size_after != size_before) {
            const int cut = open(path.c_str(), O_WRONLY, 0);
            const bool cut_ok = cut >= 0 && ftruncate(cut, size_before) == 0 && sync_fd(cut);
            if (cut >= 0) close(cut);
            ESP_LOGE(TAG, "append cut back %s to %ld: %s", path.c_str(), (long)size_before, cut_ok ? "ok" : "failed");
        }
    } else {
        ESP_LOGI(TAG, "append ok %s %ld -> %ld", path.c_str(), (long)size_before,
                 (long)size_after);
    }
    return ok;
}

bool storage_file_size(const std::string& name, size_t* size_out) {
    StorageGuard guard;
    std::string path;
    struct stat info {};
    if (!guard.held() || !firmware_owns_storage_locked() || !build_path(name, path) ||
        stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) {
        return false;
    }
    *size_out = static_cast<size_t>(info.st_size);
    return true;
}

bool storage_file_read_into(const std::string& name, uint8_t* buffer, size_t capacity, size_t* len_out) {
    StorageGuard guard;
    std::string path;
    struct stat info {};
    if (!guard.held() || !firmware_owns_storage_locked() || !build_path(name, path) ||
        stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) {
        return false;
    }
    const size_t size = static_cast<size_t>(info.st_size);
    if (size > capacity) {
        ESP_LOGE(TAG, "read %s: %u bytes, more than the %u it is read into", path.c_str(), (unsigned)size,
                 (unsigned)capacity);
        return false;
    }
    const int fd = open(path.c_str(), O_RDONLY, 0);
    if (fd < 0) {
        return false;
    }
    size_t got = 0;
    while (got < size) {
        const ssize_t n = read(fd, buffer + got, size - got);
        if (n <= 0) {
            break;
        }
        got += static_cast<size_t>(n);
    }
    close(fd);
    *len_out = got;
    return got == size;
}

bool storage_file_truncate(const std::string& name, size_t size) {
    StorageGuard guard;
    std::string path;
    if (!guard.held() || !firmware_owns_storage_locked() || !build_path(name, path)) {
        return false;
    }
    const int fd = open(path.c_str(), O_WRONLY, 0);
    if (fd < 0) {
        return false;
    }
    const bool ok = ftruncate(fd, static_cast<off_t>(size)) == 0 && sync_fd(fd);
    close(fd);
    return ok;
}

StorageStream* storage_stream_open(const std::string& name, StorageOpenMode mode) {
    StorageGuard guard;
    std::string path;
    if (!guard.held() || !firmware_owns_storage_locked() || !build_path(name, path)) {
        return nullptr;
    }

    const char* open_mode = "rb";
    if (mode == StorageOpenMode::WRITE_TRUNCATE) {
        open_mode = "wb";
    } else if (mode == StorageOpenMode::APPEND) {
        open_mode = "ab";
    }

    StorageStream* stream = new (std::nothrow) StorageStream;
    if (!stream) {
        return nullptr;
    }
    stream->file = fopen(path.c_str(), open_mode);
    if (!stream->file) {
        delete stream;
        return nullptr;
    }
    ++s_open_streams;
    return stream;
}

size_t storage_stream_read(StorageStream* stream, void* data, size_t size) {
    StorageGuard guard;
    if (!guard.held() || !firmware_owns_storage_locked() || !stream || !stream->file) {
        return 0;
    }
    return fread(data, 1, size, stream->file);
}

bool storage_stream_read_line(StorageStream* stream, char* line, size_t line_size) {
    StorageGuard guard;
    return guard.held() && firmware_owns_storage_locked() && stream && stream->file &&
           line && line_size > 0 && fgets(line, static_cast<int>(line_size), stream->file);
}

size_t storage_stream_write(StorageStream* stream, const void* data, size_t size) {
    StorageGuard guard;
    if (!guard.held() || !firmware_owns_storage_locked() || !stream || !stream->file) {
        return 0;
    }
    return fwrite(data, 1, size, stream->file);
}

bool storage_stream_seek(StorageStream* stream, long offset, int whence) {
    StorageGuard guard;
    return guard.held() && firmware_owns_storage_locked() && stream && stream->file &&
           fseek(stream->file, offset, whence) == 0;
}

long storage_stream_tell(StorageStream* stream) {
    StorageGuard guard;
    if (!guard.held() || !firmware_owns_storage_locked() || !stream || !stream->file) {
        return -1;
    }
    return ftell(stream->file);
}

long storage_stream_size(StorageStream* stream) {
    StorageGuard guard;
    if (!guard.held() || !firmware_owns_storage_locked() || !stream || !stream->file) {
        return -1;
    }
    const long current = ftell(stream->file);
    if (current < 0 || fseek(stream->file, 0, SEEK_END) != 0) {
        return -1;
    }
    const long size = ftell(stream->file);
    fseek(stream->file, current, SEEK_SET);
    return size;
}

bool storage_stream_sync(StorageStream* stream) {
    StorageGuard guard;
    return guard.held() && firmware_owns_storage_locked() && stream && stream->file &&
           sync_file(stream->file);
}

void storage_stream_close(StorageStream* stream) {
    if (!stream) {
        return;
    }
    StorageGuard guard;
    if (guard.held()) {
        if (stream->file) {
            fclose(stream->file);
            stream->file = nullptr;
        }
        if (s_open_streams > 0) {
            --s_open_streams;
        }
    }
    delete stream;
}

bool storage_service_flush_all() {
    StorageGuard guard;
    if (!guard.held() || !firmware_owns_storage_locked()) {
        return false;
    }
    return flush_all_locked();
}
