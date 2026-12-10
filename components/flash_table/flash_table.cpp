#include "flash_table.h"

#include <cstring>

namespace {

constexpr size_t kEntryBytes = 32;
constexpr size_t kSizeAt = 8;  // an entry's u32 size, after its magic, type, subtype and offset
constexpr size_t kLabelAt = 12;
constexpr size_t kLabelBytes = 16;
constexpr uint16_t kEntryMagic = 0x50AA;
constexpr uint16_t kMd5Magic = 0xEBEB;
constexpr uint16_t kEndMagic = 0xFFFF;

uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// The carried entry is `storage`, and the one on flash is it with less room: the same but for a smaller size.
bool smaller_storage(const uint8_t* flash, const uint8_t* carried, uint32_t flash_bytes)
{
    char label[kLabelBytes + 1] = {};
    memcpy(label, carried + kLabelAt, kLabelBytes);
    if (strcmp(label, "storage") != 0) return false;
    if (memcmp(flash, carried, kSizeAt) != 0) return false;
    if (memcmp(flash + kLabelAt, carried + kLabelAt, kEntryBytes - kLabelAt) != 0) return false;
    const uint32_t offset = rd32(carried + 4);
    const uint32_t size = rd32(carried + kSizeAt);
    return rd32(flash + kSizeAt) < size && size <= flash_bytes && offset <= flash_bytes - size;
}

}  // namespace

FlashTableChange flash_table_decide(const uint8_t* on_flash, const uint8_t* carried, uint32_t flash_bytes)
{
    bool grows = false;
    for (size_t at = 0; at + kEntryBytes <= kFlashTableBytes; at += kEntryBytes) {
        const uint8_t* f = on_flash + at;
        const uint8_t* c = carried + at;
        if (rd16(f) != rd16(c)) return FlashTableChange::FOREIGN;
        switch (rd16(c)) {
            case kEntryMagic:
                if (memcmp(f, c, kEntryBytes) == 0) break;
                // Only the last partition can take more room without moving another.
                if (grows || at + 2 * kEntryBytes > kFlashTableBytes || rd16(c + kEntryBytes) == kEntryMagic ||
                    !smaller_storage(f, c, flash_bytes)) {
                    return FlashTableChange::FOREIGN;
                }
                grows = true;
                break;
            case kMd5Magic:
                // The sum differs exactly when an entry does.
                if ((memcmp(f, c, kEntryBytes) != 0) != grows) return FlashTableChange::FOREIGN;
                return grows ? FlashTableChange::GROW_STORAGE : FlashTableChange::SAME;
            case kEndMagic:
                return grows ? FlashTableChange::GROW_STORAGE : FlashTableChange::SAME;
            default:
                return FlashTableChange::FOREIGN;
        }
    }
    return FlashTableChange::FOREIGN;  // no end in either: not a table
}
