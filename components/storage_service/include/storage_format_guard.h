#pragma once
// Whether a `storage` partition that would not mount may be formatted (storage_service_init()). Pure, so the
// host test reads it.
//
// A mount can fail on a file system that is whole: on 2026-12-23 one did, on the first start after an update
// over the air, and formatting it took the station's settings and its log of 2,042 QSOs out of reach (they were
// read back off the flash; the same partition mounted at the next start). So a partition is formatted only when
// it holds no LittleFS to lose: a new board's erased flash, or what some other firmware left. LittleFS keeps
// its superblock in the first two blocks, either of which may be the one in use, with the name "littlefs" eight
// bytes in (littlefs SPEC.md, the superblock entry).
#include <stddef.h>
#include <stdint.h>
#include <string.h>

constexpr size_t kStorageHeadBytes = 16;  // of each of the first two blocks: enough to hold the name

// `block0` and `block1`: the first kStorageHeadBytes of the partition's first two blocks.
inline bool storage_holds_littlefs(const uint8_t* block0, const uint8_t* block1)
{
    static const char kName[] = "littlefs";
    return memcmp(block0 + 8, kName, 8) == 0 || memcmp(block1 + 8, kName, 8) == 0;
}
