#pragma once

#include <cstddef>
#include <cstdint>

// The partition table a build carries against the one on flash. A table changes over the air in one case
// only: `storage`, the last partition, takes more of the flash after it, everything else as it was
// (docs/architecture/main_board.md, Flash layout). No ESP-IDF and no flash calls: the caller reads the
// table and writes it, so host tests and firmware link the same code.
//
// A table is ESP-IDF's: 32-byte entries (u16 0x50AA, type, subtype, u32 offset, u32 size, a 16-byte label,
// u32 flags, little-endian), then an entry of 0xEBEB holding the MD5 of those before it, then 0xFF.

inline constexpr size_t kFlashTableBytes = 0xC00;   // ESP_PARTITION_TABLE_MAX_LEN
inline constexpr size_t kFlashTableSector = 0x1000; // what is erased to write it

enum class FlashTableChange : uint8_t {
    SAME,          // the table on flash is the one carried
    GROW_STORAGE,  // it is the one carried but for a smaller `storage`: writing the carried one is safe
    FOREIGN,       // anything else: leave it
};

// `on_flash` and `carried` are kFlashTableBytes each; `flash_bytes` is the chip's size, which the carried
// `storage` must end within.
FlashTableChange flash_table_decide(const uint8_t* on_flash, const uint8_t* carried, uint32_t flash_bytes);
