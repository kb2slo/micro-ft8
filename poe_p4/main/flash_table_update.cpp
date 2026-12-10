#include "flash_table_update.h"

#include <cstdlib>
#include <cstring>

#include "esp_flash.h"
#include "esp_flash_internal.h"
#include "esp_flash_partitions.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "flash_table.h"

// This build's table, as the build wrote it for the flasher (CMakeLists.txt).
extern const uint8_t carried_start[] asm("_binary_partition_table_bin_start");
extern const uint8_t carried_end[] asm("_binary_partition_table_bin_end");

namespace {

const char* TAG = "flash_table";

bool s_waiting = false;

// Only a few attempts: a sector that will not take the table three times will not take it a fourth.
constexpr int kAttempts = 3;

// The sector erased and the table written, with the guard on the start of the flash lifted for those two
// calls alone. ESP-IDF lifts it for the whole chip or not at all (esp_flash_set_dangerous_write_protection(),
// as its own partition-table update does, esp_ota_ops.c), so the bootloader and this app are writable for
// as long: nothing else runs yet. A power cut between the erase and the end of the write leaves no table,
// and a board that needs the USB flasher; `storage` is not in the write.
bool write_table(const uint8_t* table, uint8_t* back)
{
    for (int attempt = 1; attempt <= kAttempts; ++attempt) {
        const int64_t start_us = esp_timer_get_time();
        esp_flash_set_dangerous_write_protection(esp_flash_default_chip, false);
        esp_err_t err = esp_flash_erase_region(esp_flash_default_chip, ESP_PARTITION_TABLE_OFFSET, kFlashTableSector);
        if (err == ESP_OK) {
            err = esp_flash_write(esp_flash_default_chip, table, ESP_PARTITION_TABLE_OFFSET, kFlashTableBytes);
        }
        esp_flash_set_dangerous_write_protection(esp_flash_default_chip, true);
        const int64_t took_us = esp_timer_get_time() - start_us;
        if (err == ESP_OK) {
            err = esp_flash_read(esp_flash_default_chip, back, ESP_PARTITION_TABLE_OFFSET, kFlashTableBytes);
        }
        if (err == ESP_OK && memcmp(back, table, kFlashTableBytes) == 0) {
            ESP_LOGW(TAG, "partition table written: erase and write took %lld us (attempt %d)", (long long)took_us,
                     attempt);
            return true;
        }
        ESP_LOGE(TAG, "partition table write failed (attempt %d): %s", attempt,
                 err == ESP_OK ? "read back differs" : esp_err_to_name(err));
    }
    return false;
}

}  // namespace

void flash_table_update_at_boot()
{
    // Heap, and never freed on the one path that restarts: used once, before anything else is allocated
    // (docs/architecture/memory.md, Adding a buffer).
    uint8_t* on_flash = (uint8_t*)malloc(kFlashTableBytes);
    struct Free {
        uint8_t* p;
        ~Free() { free(p); }
    } release{on_flash};
    uint32_t flash_bytes = 0;
    if (on_flash == nullptr || (size_t)(carried_end - carried_start) != kFlashTableBytes ||
        esp_flash_get_size(esp_flash_default_chip, &flash_bytes) != ESP_OK ||
        esp_flash_read(esp_flash_default_chip, on_flash, ESP_PARTITION_TABLE_OFFSET, kFlashTableBytes) != ESP_OK) {
        ESP_LOGE(TAG, "could not read the partition table: left as it is");
        return;
    }
    switch (flash_table_decide(on_flash, carried_start, flash_bytes)) {
        case FlashTableChange::SAME:
            return;
        case FlashTableChange::FOREIGN:
            ESP_LOGW(TAG, "the partition table on flash is not this build's, nor one it grows: left as it is");
            return;
        case FlashTableChange::GROW_STORAGE:
            break;
    }
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        s_waiting = true;
        ESP_LOGW(TAG, "storage grows once this image is kept: the partition table waits for the restart after");
        return;
    }
    ESP_LOGW(TAG, "storage grows: writing the partition table, then restarting");
    if (write_table(carried_start, on_flash)) {
        esp_restart();
    }
    // Whatever the sector now holds, this start goes on with the table it loaded.
    ESP_LOGE(TAG, "the partition table was not written; if the board does not start again, flash it over USB");
}

bool flash_table_update_waiting() { return s_waiting; }
