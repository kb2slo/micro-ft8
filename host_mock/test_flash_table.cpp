// Host test: whether the partition table on flash is the one a build carries, or one it may grow into it
// (components/flash_table; docs/architecture/main_board.md (Flash layout)). The tables are built here as
// ESP-IDF lays them out; the MD5 entry's sum is stood in for by a count of the entries' bytes, since the
// decision reads only whether it differs.

#include "flash_table.h"

#include <cstdio>
#include <cstring>
#include <vector>

static int g_fail = 0;

static void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_fail++;
    }
}

struct Part {
    const char* label;
    uint8_t type, subtype;
    uint32_t offset, size;
};

static void wr32(uint8_t* p, uint32_t v)
{
    for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
}

static std::vector<uint8_t> table(const std::vector<Part>& parts, bool md5 = true)
{
    std::vector<uint8_t> t(kFlashTableBytes, 0xFF);
    size_t at = 0;
    uint32_t sum = 0;
    for (const Part& p : parts) {
        uint8_t* e = t.data() + at;
        memset(e, 0, 32);
        e[0] = 0xAA;
        e[1] = 0x50;
        e[2] = p.type;
        e[3] = p.subtype;
        wr32(e + 4, p.offset);
        wr32(e + 8, p.size);
        strncpy((char*)e + 12, p.label, 16);
        for (int i = 0; i < 32; ++i) sum = sum * 31 + e[i];
        at += 32;
    }
    if (md5) {
        t[at] = 0xEB;
        t[at + 1] = 0xEB;
        wr32(t.data() + at + 16, sum);
    }
    return t;
}

static const uint32_t kFlash = 16u << 20;

// poe_p4/partitions.csv, with `storage` at the size given.
static std::vector<Part> ours(uint32_t storage)
{
    return {
        {"nvs", 1, 0x02, 0x9000, 0x6000},        {"otadata", 1, 0x00, 0xf000, 0x2000},
        {"phy_init", 1, 0x01, 0x11000, 0x1000},  {"ota_0", 0, 0x10, 0x20000, 0x400000},
        {"ota_1", 0, 0x11, 0x420000, 0x400000},  {"storage", 1, 0x83, 0x820000, storage},
    };
}

static FlashTableChange decide(const std::vector<Part>& flash, const std::vector<Part>& carried,
                               uint32_t flash_bytes = kFlash)
{
    return flash_table_decide(table(flash).data(), table(carried).data(), flash_bytes);
}

int main()
{
    const uint32_t small = 0x300000, large = 0x7E0000;

    check(decide(ours(large), ours(large)) == FlashTableChange::SAME, "the carried table on flash is the same");
    check(decide(ours(small), ours(large)) == FlashTableChange::GROW_STORAGE, "a smaller storage grows");
    check(decide(ours(small), ours(small)) == FlashTableChange::SAME, "a build carrying the small table leaves it");

    // Never back: a build carrying a smaller storage than the flash has is not this table's update.
    check(decide(ours(large), ours(small)) == FlashTableChange::FOREIGN, "a larger storage on flash is left");

    // The carried storage must end within the chip.
    check(decide(ours(small), ours(large), 8u << 20) == FlashTableChange::FOREIGN, "storage past the chip's end");
    check(decide(ours(small), ours(large), 0x1000000) == FlashTableChange::GROW_STORAGE, "storage to the chip's end");

    // Anything else that differs is another table.
    auto moved = ours(small);
    moved[5].offset = 0x830000;
    check(decide(moved, ours(large)) == FlashTableChange::FOREIGN, "storage at another offset");
    auto app = ours(small);
    app[3].size = 0x300000;
    check(decide(app, ours(large)) == FlashTableChange::FOREIGN, "an app slot of another size");
    auto renamed = ours(small);
    renamed[5].label = "fatfs";
    check(decide(renamed, ours(large)) == FlashTableChange::FOREIGN, "the last partition under another name");
    auto subtype = ours(small);
    subtype[5].subtype = 0x81;
    check(decide(subtype, ours(large)) == FlashTableChange::FOREIGN, "storage of another subtype");
    auto fewer = ours(small);
    fewer.pop_back();
    check(decide(fewer, ours(large)) == FlashTableChange::FOREIGN, "a table with no storage");
    auto more = ours(small);
    more.push_back({"extra", 1, 0x40, 0xB20000, 0x1000});
    check(decide(more, ours(large)) == FlashTableChange::FOREIGN, "a table with a partition more");

    // Storage grows only as the last partition: one after it would be overlapped.
    auto after_small = ours(small);
    after_small.push_back({"extra", 1, 0x40, 0xB20000, 0x1000});
    auto after_large = ours(large);
    after_large.push_back({"extra", 1, 0x40, 0xB20000, 0x1000});
    check(decide(after_small, after_large) == FlashTableChange::FOREIGN, "storage with a partition after it");

    // The sum must differ exactly when an entry does.
    auto flash = table(ours(small));
    auto carried = table(ours(large));
    auto same_sum = flash;
    memcpy(same_sum.data() + 6 * 32, carried.data() + 6 * 32, 32);
    check(flash_table_decide(same_sum.data(), carried.data(), kFlash) == FlashTableChange::FOREIGN,
          "a smaller storage under the carried table's sum");
    auto bad_sum = carried;
    bad_sum[6 * 32 + 20] ^= 1;
    check(flash_table_decide(bad_sum.data(), carried.data(), kFlash) == FlashTableChange::FOREIGN,
          "the carried entries under another sum");

    // Tables with no sum entry, and what is not a table.
    check(flash_table_decide(table(ours(small), false).data(), table(ours(large), false).data(), kFlash) ==
              FlashTableChange::GROW_STORAGE,
          "a smaller storage, no sums");
    check(flash_table_decide(table(ours(small), false).data(), carried.data(), kFlash) == FlashTableChange::FOREIGN,
          "a sum on one side only");
    std::vector<uint8_t> erased(kFlashTableBytes, 0xFF), zeros(kFlashTableBytes, 0);
    check(flash_table_decide(erased.data(), carried.data(), kFlash) == FlashTableChange::FOREIGN, "an erased sector");
    check(flash_table_decide(zeros.data(), carried.data(), kFlash) == FlashTableChange::FOREIGN, "zeros");
    std::vector<uint8_t> full(kFlashTableBytes);
    for (size_t at = 0; at < kFlashTableBytes; at += 32) memcpy(full.data() + at, carried.data(), 32);
    check(flash_table_decide(full.data(), full.data(), kFlash) == FlashTableChange::FOREIGN, "a table with no end");

    if (g_fail == 0) std::printf("flash_table: all passed\n");
    return g_fail == 0 ? 0 : 1;
}
