// storage_holds_littlefs() (components/storage_service): a storage partition that will not mount is formatted
// only when neither of its first two blocks is a LittleFS superblock.
#include <cstdio>
#include <cstring>

#include "storage_format_guard.h"

static int failures = 0;
static void check(const char* what, bool ok)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

int main()
{
    uint8_t erased[kStorageHeadBytes], junk[kStorageHeadBytes], super[kStorageHeadBytes], fat[kStorageHeadBytes];
    memset(erased, 0xFF, sizeof erased);
    for (size_t i = 0; i < sizeof junk; ++i) junk[i] = (uint8_t)(i * 37 + 11);
    // A superblock as LittleFS writes it: a revision count, the name's tag, then the name.
    const uint8_t head[8] = {0x02, 0x02, 0x00, 0x00, 0xF0, 0x0F, 0xFF, 0xF7};
    memcpy(super, head, 8);
    memcpy(super + 8, "littlefs", 8);
    memset(fat, 0, sizeof fat);
    memcpy(fat, "\xEB\x3C\x90MSDOS5.0", 11);

    check("a new board's erased flash holds none", !storage_holds_littlefs(erased, erased));
    check("nor does what is not LittleFS", !storage_holds_littlefs(junk, fat));
    check("a superblock in the first block is one", storage_holds_littlefs(super, erased));
    check("and in the second, with the first erased or torn", storage_holds_littlefs(erased, super) &&
                                                               storage_holds_littlefs(junk, super));
    check("and in both", storage_holds_littlefs(super, super));
    uint8_t shifted[kStorageHeadBytes];
    memset(shifted, 0xFF, sizeof shifted);
    memcpy(shifted, "littlefs", 8);
    check("the name anywhere else is not a superblock", !storage_holds_littlefs(shifted, erased));

    if (failures == 0) printf("storage format guard: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
