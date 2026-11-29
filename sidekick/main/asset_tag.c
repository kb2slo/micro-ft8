// Which of the web app's files a browser may keep. See asset_tag.h.

#include "asset_tag.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

const char *asset_tag_asked(const char *name, const char *uri)
{
    if (!name || !uri) {
        return NULL;
    }
    const char *dot = strrchr(name, '.');
    if (!dot || strcmp(dot, ".html") == 0) {
        return NULL;
    }
    const char *q = strchr(uri, '?');
    if (!q || q[1] != 'v' || q[2] != '=') {
        return NULL;
    }
    const char *tag = q + 3;
    if (strlen(tag) != ASSET_TAG_HEX) {
        return NULL;
    }
    for (size_t i = 0; i < ASSET_TAG_HEX; ++i) {
        const char c = tag[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return NULL;
        }
    }
    return tag;
}

const char *asset_cache_control(const char *tag, const uint8_t *packed)
{
    if (!tag || !packed) {
        return ASSET_CACHE_NONE;
    }
    bool tagged = false;
    for (size_t i = 0; i < ASSET_TAG_HEX / 2; ++i) {
        tagged = tagged || packed[i] != 0;
    }
    if (!tagged) {
        return ASSET_CACHE_NONE;
    }
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < ASSET_TAG_HEX; ++i) {
        const uint8_t byte = packed[i / 2];
        const uint8_t nibble = (i % 2 == 0) ? (uint8_t)(byte >> 4) : (uint8_t)(byte & 0x0f);
        if (tag[i] != hex[nibble]) {
            return ASSET_CACHE_NONE;
        }
    }
    return ASSET_CACHE_KEPT;
}
