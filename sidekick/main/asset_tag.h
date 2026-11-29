#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Which of the web app's files a browser may keep (docs/architecture/sidekick.md, Web root).
//
// The web build names each script and data file by its content: a page asks for
// `callinfo.js?v=<tag>`, the tag being the first ASSET_TAG_HEX hex digits of the SHA-256 of the file
// as shipped (webapp/tools/build.py, stamp_assets()), and the pack carries each file's tag beside
// it (app_pack.h), so nothing is hashed here. A reply to that request can be kept for good, since a
// changed file is asked for under another tag. Everything else is not kept at all, as before: a
// page, a request with no tag, and a tag that is not the one of the bytes being sent, which a page
// left open across an update asks for. Sent as kept, those bytes would be served to a later page of
// the build that tag did belong to.

#define ASSET_TAG_HEX 16
#define ASSET_CACHE_KEPT "public, max-age=31536000, immutable"
#define ASSET_CACHE_NONE "no-store"

// The tag a GET of `uri` carries for the file `name`, or NULL when it carries none: the query is
// `v=` and ASSET_TAG_HEX lower-case hex digits and nothing else, and `name` is not a page (.html),
// which is never kept whatever it is asked with. The tag is not NUL-terminated at its end; it runs
// to the end of `uri`.
const char *asset_tag_asked(const char *name, const char *uri);

// The Cache-Control for an asset whose tag in the pack is `packed` (ASSET_TAG_HEX / 2 bytes, or
// NULL), asked for with `tag` (asset_tag_asked()'s, or NULL): ASSET_CACHE_KEPT when the two are the
// same tag, ASSET_CACHE_NONE otherwise. A packed tag of all zeros is an asset with none, and matches
// nothing, a request for sixteen zeros included.
const char *asset_cache_control(const char *tag, const uint8_t *packed);

#ifdef __cplusplus
}
#endif
