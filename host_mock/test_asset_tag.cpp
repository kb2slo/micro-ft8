// asset_tag: which of the web app's files the sidekick lets a browser keep (sidekick/main/asset_tag.h).
// The tag is the web build's (webapp/tools/build.py, asset_tag()), carried in the pack; test_app_pack.cpp
// holds this to a pack the builder wrote, and webapp/tools/test_build.py the builder to the same tag as here.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "asset_tag.h"

static int g_fails = 0;
static void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_fails;
    }
}

// The tag of the bytes "abc" as the pack carries it, the start of their SHA-256 (FIPS 180-2's example), and
// as a request writes it.
static const uint8_t kAbc[ASSET_TAG_HEX / 2] = {0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea};
#define ABC_TAG "ba7816bf8f01cfea"
static const uint8_t kNoTag[ASSET_TAG_HEX / 2] = {0};

// The Cache-Control header for GET `uri`, answered with the file `name` whose tag in the pack is kAbc.
static std::string header(const char* name, const char* uri)
{
    return asset_cache_control(asset_tag_asked(name, uri), kAbc);
}

int main()
{
    const std::string kept = "public, max-age=31536000, immutable";
    const std::string none = "no-store";

    check(header("callinfo.js", "/callinfo.js?v=" ABC_TAG) == kept, "a script asked for by its tag is kept");
    check(header("licences.json", "/licences.json?v=" ABC_TAG) == kept, "and a data file");
    check(header("wordmark.css", "/wordmark.css?v=" ABC_TAG) == kept, "and a stylesheet");
    check(header("callinfo.js", "/callinfo.js") == none, "one asked for with no tag is not");

    check(header("callinfo.js", "/callinfo.js?v=ba7816bf8f01cfeb") == none,
          "nor with another build's tag: these are not the bytes that tag names");
    check(header("callinfo.js", "/callinfo.js?v=0000000000000000") == none, "nor all zeros");
    check(header("app.html", "/app.html?v=" ABC_TAG) == none, "a page is never kept, even by its own tag");
    check(header("storage.html", "/storage.html") == none, "nor asked for plainly");
    check(header("noext", "/noext?v=" ABC_TAG) == none, "nor a name with no extension");

    check(header("callinfo.js", "/callinfo.js?v=ba7816bf8f01cfe") == none, "a tag one digit short");
    check(header("callinfo.js", "/callinfo.js?v=" ABC_TAG "0") == none, "one digit long");
    check(header("callinfo.js", "/callinfo.js?v=BA7816BF8F01CFEA") == none, "upper case, which the build never writes");
    check(header("callinfo.js", "/callinfo.js?v=" ABC_TAG "&x=1") == none, "a second parameter");
    check(header("callinfo.js", "/callinfo.js?x=1&v=" ABC_TAG) == none, "the tag not first");
    check(header("callinfo.js", "/callinfo.js?w=" ABC_TAG) == none, "another key");
    check(header("callinfo.js", "/callinfo.js?v=") == none, "an empty tag");
    check(header("callinfo.js", "/callinfo.js?") == none, "an empty query");

    check(asset_tag_asked(nullptr, "/a.js?v=" ABC_TAG) == nullptr && asset_tag_asked("a.js", nullptr) == nullptr,
          "no name or no uri carries no tag");
    check(std::string(asset_cache_control(nullptr, kAbc)) == none, "no tag is not kept");
    check(std::string(asset_cache_control(ABC_TAG, nullptr)) == none, "nor an asset from outside a pack");
    check(std::string(asset_cache_control(asset_tag_asked("a.js", "/a.js?v=0000000000000000"), kNoTag)) == none,
          "an asset the pack has no tag for is not kept, asked for by zeros");
    check(std::string(asset_cache_control(ABC_TAG, kNoTag)) == none, "nor by any other tag");
    static const uint8_t kLowZeros[ASSET_TAG_HEX / 2] = {0, 0, 0, 0, 0, 0, 0, 1};
    check(std::string(asset_cache_control("0000000000000001", kLowZeros)) == kept, "a tag that only starts with zeros is a tag");

    if (g_fails) {
        std::fprintf(stderr, "asset_tag: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("asset_tag: ok\n");
    return 0;
}
