# Sidekick architecture

The sidekick is the station's WiFi and web server. It serves the web app, the pages in a phone's browser that are the station's only user interface, guards the control API with the pairing token, and relays between the browser and the main board. This document covers the board, how the app is stored and served, how firmware reaches both boards, the sidekick's WiFi network and name, the link to the main board, and how its tasks share a small heap. Why the system is shaped this way, with no TLS on the device and the phone as the one that reaches the internet, is in [system.md](system.md).

Three ideas organise this area:

1. **The app and the firmware are one image.** The web app is built into the sidekick's firmware image and served straight from flash, so an update, a trial and a rollback move both together.
2. **The sidekick relays and keeps almost nothing.** Everything the app shows comes from the main board over a serial link. The sidekick holds only a short ring of recent events, a snapshot of the current state, its WiFi settings and the pairing token.
3. **A small board with no extra RAM and no TLS.** Anything large is staged in flash, replies are sent from flash or from one small buffer, and a downloaded image is trusted by a hash the browser read over HTTPS.

**Terms.** The main board, the sidekick, Port A, the pairing token, a slot, a channel, and the QMX and HL2 radios are defined in [system.md](system.md), **Terms**, with the other terms every document uses. This document adds the terms below; a term one section alone uses is defined there.

- In **station mode** the sidekick has joined a WiFi network. In **AP mode** it runs its own network, the only route to it where there is no router (**The access point**).
- A **firmware slot** is one of the two flash partitions that can hold a bootable image, and is unrelated to an FT8 slot. The **spare slot** is the one the running image is not in.
- **NVS** is ESP-IDF's key-value store in flash, where the sidekick keeps its settings.
- The **pack** is the web app as the web build ships it: every file of the app in one binary file with an index ([webapp.md](webapp.md), **Build**).
- The **bootstrap pages** are the few pages built into the firmware apart from the app: WiFi setup, the update page, the pairing script and the error pages.
- A **bench push** is a pack sent from a workstation and served in place of the image's app, for development only.
- A new image runs **on trial**: the bootloader returns to the previous image at the next restart unless the new one is marked valid. Returning is a **rollback**.
- A **HELLO** is the Port A message each board sends every few seconds, naming its build and its protocol version.
- The **event ring** is the sidekick's short buffer of the main board's most recent events, which every page polls. The **state snapshot** is the station as it is now, kept beside the ring for a page that has just loaded.
- The **bench** is the maintainer's test station, where the measurements and checks in this document were made.

The flow, end to end: a phone joins the sidekick's network, or the network the sidekick has joined, and loads the web app from the sidekick over plain HTTP. The page then polls the sidekick's API. Reads are open, and every write carries the pairing token. The sidekick turns a request that concerns the station into a Port A message and waits for the main board's reply. The main board also sends events as they happen, and the sidekick keeps the most recent in the event ring, with the state snapshot.

Firmware travels a second path. The browser reads a list of published images from the release host over HTTPS and hands the sidekick an image's URL and hash. The sidekick downloads the image over plain HTTP into its spare firmware slot, checks it, and either restarts into it or sends it on to the main board over Port A. A workstation uses the same API to install a local build, and to push an app during development.

```mermaid
flowchart LR
    subgraph phone["Phone"]
        page["Web app<br/>in the browser"]
    end
    host["Release host<br/>the list over HTTPS,<br/>images over HTTP"]
    ws["Workstation<br/>a local build, a pushed app"]
    subgraph sk["Sidekick"]
        http["HTTP server<br/>the app's files and the API"]
        ring["Event ring and<br/>state snapshot"]
        spare["Spare firmware slot<br/>a staged image, or a pushed app"]
    end
    subgraph main["Main board"]
        p4["Radio, decoder,<br/>autoseq, log"]
    end
    page -- "loads pages, polls the API,<br/>writes with the pairing token" --> http
    http -- "requests over Port A" --> p4
    p4 -- "replies and events over Port A" --> ring
    ring --> http
    page -- "reads the list of images" --> host
    page -- "URL and hash of an image" --> http
    host -- "the image" --> spare
    spare -- "a main board's image,<br/>in chunks over Port A" --> p4
    ws -- "a pack, or an update request" --> http
```

## Hardware

The sidekick is an **M5Stack AtomS3 Lite**. This section covers what the board has, what it lacks, and how its flash is divided by the partition table, `sidekick/partitions.csv`.

### The board

The AtomS3 Lite replaced a NanoC6 on 2026-09-05. It was chosen for its two cores: WiFi, lwIP (the TCP/IP stack ESP-IDF uses) and an HTTP server run beside the Port A UART work, where the C6 has one 160 MHz core.

- **The chip is an ESP32-S3FN8**, with 8 MB of embedded flash and no PSRAM (confirmed with `esptool.py flash_id`, 2026-09-04). Because there is no PSRAM, anything large is staged in flash, not in RAM.
- **The Grove connector is Port A.** Its pins are `GND / 5V / G2 / G1`.
- **USB-C is device mode only.** It is used for flashing and a console, and never as a USB host ([system.md](system.md), **Why not**).
- **The user button is GPIO41, active low.** A press discloses the pairing token.

Everything an operator reads calls the button **the button on the sidekick**, saying where it is. "The pairing button" left operators asking which box it was on, with the QMX's buttons beside it. Getting started names the sidekick as the AtomS3 cube (maintainer, 2026-12-05).

Over USB the board enumerates as Espressif's generic `303A:1001` with no board string, like any ESP32-S3 on native USB. The MAC address is the only reliable way to tell one unit from another. A differing flash vendor is a production-batch artifact, not a model identifier.

Building, flashing, and backing up a unit's stock firmware are in [`sidekick/README.md`](../../sidekick/README.md).

### Flash layout

The table holds `nvs` at 0x9000, `otadata`, `phy_init`, and two firmware slots of 4,032 KB each, `ota_0` at 0x20000 and `ota_1` at 0x410000. The two slots fill the rest of the flash.

There is no factory slot and no filesystem. The app is in the firmware image (**Web root**), and the station's data is the main board's ([updates.md](updates.md), **Decided**).

The layout is final for 1.0 ([release-1-0.md](../roadmap/release-1-0.md#n75z)). A change costs every unit a flash over USB, which erases the unit (**First install**).

No code holds an offset. The slots are found through ESP-IDF's partition calls, and only the script that builds the merged image names offsets. A sidekick on the earlier table, which had two 3 MB slots and a `web` partition that nothing mounts, therefore still takes an image over the air while the image fits 3 MB, and refuses a larger one with `size`. This was checked on 2026-11-15: a unit on the earlier table took this build's image, and on the current table an update booted from `ota_1` and a broken image rolled back.

**In the code**

| What | Where |
| --- | --- |
| The partition table | `sidekick/partitions.csv` |
| Finding the spare slot | `esp_ota_get_next_update_partition()`, called from `sidekick/main/fw_update.c` and `sidekick/main/app_serve.c` |
| Finding the running slot | `esp_ota_get_running_partition()`, called from `fw_update.c` |
| The only offsets written down | `tools/merge_sidekick_bin.sh` |
| The button's pin | `BUTTON_PIN`, `sidekick/main/main.c` |

## Web root

**The web app is part of the sidekick's firmware image, and is served from it** (maintainer, 2026-11-15; [updates.md](updates.md), **Decided**). This section covers why, how the app gets into the image, and how one handler, `get_static()`, serves every file of it.

### Why the app is served by the sidekick

The app is served locally, not loaded from the internet, for two reasons. An HTTPS page cannot reach `http://micro-ft8.local`, because browsers block active mixed content and make no exception for private addresses. And an app fetched from the internet each session does not exist on a summit. Served from the sidekick, the app and the API are the same origin.

### Why the app is inside the firmware image

The app and the firmware are one artifact. An update moves both, a rollback brings both back, and a sidekick flashed over USB serves the app with no internet.

The alternative was tried: the app kept apart, on a filesystem the phone installed it to. A failed step or a rollback could then leave the two on different builds, and on 2026-11-15 a station ran a dev app on release firmware until the operator tapped Retry. A newly flashed sidekick also had no app until it found internet.

### The pack and how it is built

The sidekick's build runs the web build, which writes the app as one pack ([webapp.md](webapp.md), **Build**), and embeds that file as it is.

A build target that runs on every build writes the pack, and rewrites the file only when its bytes change. The embed depends on that target. An image therefore cannot link with a pack older than the sources, and an unchanged app relinks nothing.

Nothing of the app is read when the build is configured. A size read at configure time once went stale and truncated every page served (2026-09-20). The pack's length at run time is therefore the linker's: the pack's end symbol minus its start symbol.

The build needs Node and the web build's packages (`npm ci --prefix webapp/tools`). ESP-IDF's container has no Node, so CI builds the pack on the runner and hands it to the build in the container through the `MICROFT8_APP_PACK` environment variable.

### One version

The build stamps the app with the version the image reports. One string, `PROJECT_VER`, is handed to both ([webapp.md](webapp.md), **Build**).

`/api/config` names the app the sidekick serves as `sk_app`. Its value is that version, or the build ID of a bench push. A page whose stamp differs from `sk_app` is not what a reload would fetch, so the page offers a reload ([webapp_settings.md](webapp_settings.md), **Settings › Software update**). The comparison comes from the page's regular config poll, with no fetch of `app.html`.

### Served from mapped flash

The embedded pack is read-only data that the chip maps from flash, and it is never copied.

1. At boot the sidekick checks the whole pack.
2. `GET /<name>` finds the name in the pack's index.
3. The asset's bytes are sent from where they lie, in one call with their length.

There is no file, no staging and nothing that can be half-written, and no heap is used. A whole-file read of `app.html` once failed for lack of one contiguous block (2026-09-21), and the 16 KB buffer that followed it has also been removed.

A name is looked up, never opened, so a name with a slash or dots in it matches nothing. On the bench a pushed pack can take the place of the image's (**The bench push**).

### The bootstrap pages

The bootstrap pages are the files in `sidekick/main/web/`: provisioning, `/update`, `pairing.js` and the error pages. A CMake glob embeds them, and they are served from their embed in the same way as an asset. A name that is neither an asset nor a bootstrap page is a 404.

`error.html` and `provision.html` go out through a `{{...}}` substitution. `saved.html` and `update.html` go through the same call with nothing to substitute.

### Gzipped assets

A gzipped asset is served as one. The web build gzips each asset where that shrinks it, under the asset's ordinary name ([webapp.md](webapp.md), **Build**), and refuses a plain asset that starts with gzip's magic bytes. The handler can therefore read an asset's first two bytes: `1f 8b` adds `Content-Encoding: gzip`.

`Accept-Encoding` is not consulted, because every browser takes gzip. The bootstrap pages are plain.

### What a browser may keep

A browser keeps a script or a data file, and never a page. Every reply is `Cache-Control: no-store` except one kind: an asset of the app that is asked for by the tag of its content. Such a request looks like `GET /callinfo.js?v=<16 hex digits>`, and the web build writes these addresses into the pages ([webapp.md](webapp.md), **Build**). The reply to it is `public, max-age=31536000, immutable`.

**Where the tag comes from.** The pack carries each such asset's tag in its index entry. The tag is the first 8 bytes of the SHA-256 of the asset's bytes as shipped. The web build's packer writes it, and refuses a tag that does not match its bytes. Pack format 2 is the format that carries tags.

**When the long-lived header is sent.** The handler sends it only when the tag in the request equals the tag in the entry. It hashes nothing, and it looks the name up without the query. An asset the build did not tag carries zeros, which match no request.

**A page is never kept.** A page (`.html`) is `no-store` whatever it is asked with, for three reasons. Nothing may keep a copy of a page across an update. There is no `ETag` to revalidate against. And `no-store` is one of the signals a browser checks before keeping a page in its back-forward cache.

**A request with no tag, or the wrong tag, is `no-store`.** A page left open across an update or a bench push sends the wrong tag when it fetches data late. If that reply were marked as kept, the new file would sit in that browser under the old build's address. It would then be served to the old build's page if the station went back to that build, after a dropped push or a rollback. The file is still sent, so the open page works.

The bootstrap pages have no tag. They and everything under `/api/` are `no-store`.

### Factory reset

`POST /factory-reset` resets the main board's Station settings and then makes the sidekick a new unit. It is guarded by the pairing token and works in both WiFi modes. The QSO log is kept unless the request asks otherwise.

**The main board is reset first.** The sidekick sends the `FACTORY_RESET` Port A action, added in protocol version 7. The main board then:

- reseeds its Station settings to defaults in place. It does not restart, because a restart of the main board can leave the QMX unenumerated (row [qdcm](../roadmap/declined.md#qdcm));
- cancels any transmission and clears the queue, the CQ with it;
- with `?logs=1`, also clears the QSO log ([logging.md](logging.md), **Deletes**).

**The sidekick wipes itself only if the main board acknowledged.** With no link, a transmission on the air or a storage fault, the answer is `{"ok":false,"why":"main board: …"}` and nothing changes. A sidekick with no main board attached therefore cannot be reset from the app; `idf.py erase-flash` does it.

**Then the sidekick erases its settings and restarts.** It erases the `sidekick` NVS namespace, which holds the WiFi credentials, the AP-mode flag and the pairing token, and it drops a bench push. It restarts as a new unit serving its image's app.

**The page that asked waits for the restart** and opens the app at `http://192.168.4.1/app.html`, the address the QR code in `webapp/getting-started.md` points to. Opening `/`, the WiFi form, made the app look erased (maintainer, 2026-11-20). The page's confirmation says that the sidekick keeps the app.

### The size budget

The web build holds the app to 800 KB as shipped ([webapp.md](webapp.md), **Build**). The pack is part of an image that must fit one firmware slot (**Hardware**), and the sidekick's code is about 1.1 MB of that image.

Measured on 2026-11-15: an image of 1,288,160 bytes in a 3 MB slot, of which the pack was 186,869 bytes.

**In the code**

| What | Where |
| --- | --- |
| Running the web build and embedding the pack | the `app_pack` target, `sidekick/main/CMakeLists.txt` |
| A pack built beforehand, for CI | `MICROFT8_APP_PACK`, read by `webapp/tools/build.py` |
| The app the sidekick serves, for `sk_app` | `app_serve_build()`, `sidekick/main/app_serve.c` |
| Checking the pack at boot | `app_serve_init()`, `app_serve.c`; `app_pack_open()`, `sidekick/main/app_pack.c` |
| Serving a name | `get_static()` and `serve_from()`, `app_serve.c`; `app_pack_find()`, `app_pack.c` |
| The pack's format and an entry's tag | `APP_PACK_FORMAT`, `sidekick/main/app_pack.h` |
| The pack reader's host test, on a pack the web build's packer wrote | `host_test_app_pack` |
| The bootstrap pages' table | `app_serve_seed()`, `app_serve.c`; the glob in `sidekick/main/CMakeLists.txt` |
| The `{{...}}` substitution | `web_page_send_file()`, `sidekick/main/web_page.c`, called from `sidekick/main/wifi_prov.c` |
| Which reply a browser may keep | `asset_tag_asked()` and `asset_cache_control()`, `sidekick/main/asset_tag.c`; host-tested by `host_test_asset_tag` and `host_test_app_pack` |
| The factory reset route | `post_factory_reset()`, `wifi_prov.c` |
| Asking the main board to reset | `host_link_factory_reset()`, `sidekick/main/host_link.c` |
| The main board's half | `porta_host_factory_reset()`, `poe_p4/main/porta_host.cpp` |
| Erasing the namespace and restarting | `wifi_prov_factory_reset_and_restart()`, `wifi_prov.c` |
| The page's wait | `waitForSetupPage()`, `webapp/app/settings_ui.js` |

## The bench push

For work on the app at the bench, `python3 webapp/tools/install_app.py` builds the app and sends its pack to the sidekick in one request. The sidekick's handler, `post_push()`, stores the pack and serves it in place of the image's app. An edit to the app is on the phone in seconds, with no firmware build.

It is a bench tool and not a way to ship. No page of the app sends a push.

### Receiving a push

The request is `POST /api/app/push`, with the pairing token, and its body is a pack ([webapp.md](webapp.md), **Build**). The sidekick stores it in its spare firmware slot, the slot where a firmware update stages its image:

1. The header's sector, the slot's first flash sector, is erased.
2. The pack is written from the slot's second sector on, and each sector is erased as the write reaches it.
3. The sidekick maps the pack and checks its SHA-256 where it lies, which is a read back of what was written.
4. It checks the bytes as a pack.
5. Only then does it write the header into the first sector.

Because the header is erased first and written last, the slot holds a whole push or none. A push cut short leaves the image's app served. The answer is `{"ok":true,"build":…}`, giving the build ID of the pack that is served from then on.

### Pinned to the image it was pushed onto

The header names the running image by the SHA-256 of its ELF, the `app_elf_sha256` field of the image's app description. It does not use the version, because two builds of one changed tree report the same `-dirty` version and are different images.

At boot the sidekick serves a push only when the header in its spare slot names the image that is running, and the pack's hash and form still check. Any firmware change therefore returns a station to its image's app:

- After an update or a rollback, the spare slot holds a firmware image.
- After a USB flash of another build, the header names an image that is not running.

The same image flashed again is no change, and a push onto it is still served.

**A release serves no push, whatever its slot holds.** A release is a build published under a three-number version, as against a dev build that CI publishes from `main` or a bench build made on a workstation ([updates.md](updates.md), **Decided**). The same boot check decides this, from the running version. The slot has other writers, such as a main board's image staged there as plain bytes. The rule is therefore enforced where a push is served, and not only where one is accepted.

### The push, and only the push

While a push is served, `GET /<name>` looks only in the pushed pack. A name it lacks is a 404 even though the image's pack has it, so a page is never one build's HTML with another build's script. The bootstrap pages come from the image in either case.

### Refusals

A push that may not be written is refused with 409 and `{"ok":false,"why":…}`:

| `why` | When | Reason |
| --- | --- | --- |
| `release` | The running image's version is a release's, such as `0.1.0+0c5ccec` | A release serves only the app it was built with. The check is made at run time and not compiled out, so a release is the same code its dev build was. |
| `busy` | A firmware update is running | The update stages its image in the same slot. |
| `confirming` | The running image is on trial | The slot holds the image to go back to. |
| `size` | The body is not a pack, or does not fit the slot | |

Two failures come after the write has begun. A pack that fails its checks is a 400 `pack`, and a flash write that fails is a 500 `flash`. Either leaves no push.

### What ends a push

**Any update ends it.** An accepted `POST /api/fw/start` stops serving a push and erases its header before the image is fetched. This holds for a main board's update too, and for an update that fails before its first byte, which would otherwise write nothing to the slot. The pack is unmapped only once no task is sending a file from it (**Every reply has a send deadline**).

A factory reset drops a push too.

### What a push costs

A push costs the spare slot's contents. After a push, the slot does not hold the firmware image that the running one replaced. The same is true after a main board's update, which stages there too. A confirmed image is never rolled back, so that older image was only what the bootloader would fall back to if the running one stopped being bootable.

### The pack format must match

The sidekick must be able to read the pack format the checkout writes. A pack names its format, and a reader refuses any format but the one it was built for, `APP_PACK_FORMAT`. The value is 2, the format in which an entry carries its asset's tag.

A sidekick on firmware from before a format change takes the push, fails to open it, answers 400 `pack`, and goes on serving its image's app. The tool then says that the sidekick's firmware may read an older format, and to flash it from the checkout (`cd sidekick && idf.py build flash`). Flash first, then push.

### The tool

`install_app.py` builds, asks, sends, and checks that the sidekick answers with the build it sent.

**It asks first, with a request that carries no pack.** A sidekick that would take a push answers `size` to that empty request. The tool asks first because a refusal sent ahead of a pack that is still arriving can be lost. Firmware from before the bench push existed answers 405 and closes the connection, which the tool turns into "flash it".

**Each refusal has words of its own.** `tools/test_sidekick_http.py` checks them, and fails when the sidekick can refuse with a code the tool has no words for.

**The app it builds is stamped with a build ID, not a version.** The stamp is the web build's ID and the time: `<sha>[-dirty] <UTC date> <time>`. Settings shows it on a separate line, **App, pushed from the bench**. A page is offered Reload by comparing build IDs, so each push must have a different one.

### What is checked only on a device

Mapping a pack from the spare slot, and unmapping it as an update starts, are checked only on a device. The test plan's row that exercises a push is the factory reset's ([TEST_PLAN.md](../TEST_PLAN.md), **Pending**).

**In the code**

| What | Where |
| --- | --- |
| The rules of a push, and the header's layout | `sidekick/main/app_push.h` |
| Receiving a push | `post_push()` and `push_receive()`, `sidekick/main/app_serve.c` |
| Mapping the pack and checking its hash and form | `push_map()`, `app_serve.c` |
| Whether a header names the running image, and the release rule | `app_push_head_read()`, `sidekick/main/app_push.c`, called from `push_load()`, `app_serve.c` |
| The refusals | `app_push_refusal()`, `app_push.c`; host-tested by `host_test_app_push` |
| Dropping a push | `app_serve_drop_push()`, `app_serve.c`, called from `post_start()`, `sidekick/main/fw_update.c` |
| Waiting for senders before unmapping | `push_unmap()`, `app_serve.c` |
| The tool's stamp | `push_stamp()`, `webapp/tools/install_app.py` |
| The tool's words for each refusal | `refusal_text()`, `install_app.py`; `tools/test_sidekick_http.py` |

## Firmware updates

The sidekick downloads firmware images itself, from the release host over plain HTTP. The release host is the server that publishes the images and their manifests, the files that list each image's URL, size, hash and version. The sidekick refuses any image whose SHA-256 differs from the one the web app read over HTTPS and handed over behind the pairing token. The trust argument is in [system.md](system.md), **The inversion**. The image never passes through the browser, and the update carries on with the page closed.

**The sidekick's own image carries the web app** (**Web root**). The app is therefore updated, put on trial and rolled back with the firmware, and an update has no separate step for the app.

Because the sidekick has no PSRAM, an image is staged in flash, in the spare firmware slot. The image is either the sidekick's next one or a main board's, which the sidekick then sends down Port A (**A main board's image**). The main board's side is in [main_board.md](main_board.md), **Firmware updates**. One image is staged at a time, so two boards are updated one after the other.

Every decision is in `fw_policy.c`, which is host-tested by `host_test_fw_policy`. That includes the transfer to a main board, which the test runs against the main board's real receiver over a link that loses frames. `fw_update.c` does the download, the flash writes and the restart.

### Starting an update

The request is `POST /api/fw/start`, with the pairing token. Its body is one `key=value` per line, each key once, as the manifest's `ota` entry gives them ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **Public Cloudflare mirror**):

| Key | Value |
| --- | --- |
| `board` | `sidekick` or `main` |
| `url` | where to fetch the image |
| `size` | the image's length in bytes |
| `sha256` | 64 lowercase hex digits |
| `version` | the version the image must report |

**A body may hold two images,** separated by a line reading `next`. The sidekick carries them out in order with no page needed in between. Each board appears once, and the sidekick's image is last, because installing it restarts the sidekick.

A malformed field is a 400 that names the field, and a plan that breaks those rules is a 400 `plan`. A request that cannot start is a 409 with `{"ok":false,"why":...}`:

| `why` | Meaning |
| --- | --- |
| `busy` | An update is running. |
| `confirming` | The running image is on trial, and the spare slot holds the image to go back to. |
| `offline` | The sidekick has not joined a WiFi network. On its own access point it has no internet. |
| `size` | The image is larger than the slot. |
| `no_host` | The image is a main board's, and no main board is answering. |

Otherwise the sidekick answers at once and a task does the rest.

### Plain HTTP only

The URL must be plain HTTP, and may name any host. The hash is what is trusted, and whoever holds the pairing token could already do anything.

Two things enforce the rule. The API refuses any other URL. And the client is ESP-IDF's `esp_http_client`, built with `CONFIG_ESP_HTTP_CLIENT_ENABLE_HTTPS` off, so it cannot open an HTTPS URL either.

The library links its TLS code all the same, and nothing calls it (**Measured**). A proven client was judged worth more than the flash, and linked code costs no heap. The rule is about what the sidekick calls, not what is in its image (**Why the sidekick has no TLS**).

### Download, then four checks, then restart

The image is written to the spare slot as it arrives, with the slot erased sequentially as the write advances. The image is refused, and the running image left as it was, unless all four checks pass:

1. The byte count is `size`.
2. The SHA-256 is `sha256`.
3. ESP-IDF accepts it as an app image for this chip.
4. The project name built into it is this project's, and its version is the requested `version`.

Only then is it made the boot image, and the sidekick restarts 2.5 s later.

### Progress, failures and cancelling

`GET /api/fw/status` is the progress. It is an open read, and it is held on the sidekick, so every phone sees the same.

| Field | Meaning |
| --- | --- |
| `state` | `idle`, `downloading`, `verifying`, `transferring`, `restarting`, `done` or `failed` |
| `plan` | each image's `board`, `version` and `size`, in order |
| `step` | which image of the plan is in hand |
| `board`, `version`, `got`, `size` | the image in hand; `got` is the bytes downloaded, or sent to the main board |
| `why`, `at`, `detail` | for a failure: the reason, the state it failed in, and a detail |
| `running` | the sidekick's version |
| `host` | the main board's version, from its HELLO |
| `host_linked` | whether the main board's HELLO is fresh (**Port A: the link to the main board**) |
| `online` | whether the sidekick has joined a WiFi network |

A failure's `why` is one of these:

| `why` | Meaning |
| --- | --- |
| `connect` | No DNS answer or no route: most often a network with no internet. |
| `download` | The download failed. |
| `http` | The server answered with an error status, which is in `detail`. |
| `size`, `hash`, `image`, `version` | The check of that name failed. |
| `flash` | A flash operation failed. |
| `cancelled` | The update was cancelled. |
| `link`, `no_slot`, `host_restarted`, `host_flash`, `host`, `rolled_back`, `no_host` | From a main board's update (**A main board's image**). |

`POST /api/fw/cancel`, with the pairing token, stops an update at any point until the image is fully handed over.

### A new image runs on trial

A new image must earn its place. The bootloader goes back to the image before it at the next restart unless the new one is marked valid (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`).

The image is marked valid once it has done both of these, which together show that it can take the next update:

- It has sent three Port A beacons, the HELLOs the sidekick sends the main board.
- It is reachable: it has joined the WiFi network again, or, on its own access point, it has answered a `GET /api/fw/status`.

Joining is enough, with no client heard from, because the phone that started the update may be locked by then.

An image that is not reachable within 300 s restarts itself, and that restart is the rollback. So an image that boots but cannot get on the network undoes itself, with no cable. One that crashes at boot is rolled back by the bootloader at once. An image written over USB is never on trial.

### The result survives the restart

Before restarting, the sidekick stores the target version and the version it came from in NVS, under the key `fw_last`. After the restart, `/api/fw/status` carries `last`: the `board`, the `version`, `from`, and a `result`. The result is `confirming`, `ok`, or `rolled_back` when what is running is not the target.

### An update stops transmission first

An update stops transmission before anything else, and nothing checks for a radio.

1. On an accepted start, the sidekick tells the main board that an update is running, with the `UPDATE_MODE` action, before it fetches a byte. It also drops a bench push, which lies where the image is about to be staged (**The bench push**).
2. It says so again every 20 s while the update runs.
3. It says the update is over when it fails or is cancelled.

The main board holds transmit off in between ([main_board.md](main_board.md), **Firmware updates**).

The message is sent and not waited on. A lost "on" is said again by the next repeat, and a lost "off" is covered by the main board's 90 s timeout. A sidekick that has just started says "over" once, at the main board's first HELLO. That ends the hold of the sidekick's own update, and of one it lost power in.

This holds for every update, the sidekick's included, though only a main board's update restarts the board that keys the radio. An operator sees one update, and it behaves one way (maintainer, 2026-11-12). The main board switches the radio off before its restart ([main_board.md](main_board.md), **Firmware updates**).

### Installing a sidekick build from a workstation

`python3 webapp/tools/install_firmware.py` installs a local build the same way. It serves `sidekick/build/sidekick.bin` on the LAN, posts the request with the cached pairing token and follows the status to the result. It is how a build that is not on `main` is installed over the air, a deliberately broken one included.

### `/update`, the way back when the app will not load

`/update` is a bootstrap page, `sidekick/main/web/update.html`. The page is open, and the request it makes needs the pairing token. It works in these steps:

1. It reads `/api/fw/status`.
2. It takes the station's release channel, the stream of builds the station follows (stable or dev), from the main board's version, as the app does ([updates.md](updates.md), **Decided**).
3. It reads that channel's manifest over HTTPS.
4. It posts every board whose version differs from the manifest's to `/api/fw/start`, the main board first. An older build is included, because the page restores a station and does not only update it.
5. It follows the status to the result.

Like the app's **Update**, it needs a main board linked and the sidekick on WiFi. Otherwise the way out is USB (**First install**).

The page is served from the image and needs nothing of the app. That is why it stays, though the app is in the image too: the trial does not notice an app that fails to load.

Once the page has seen the update running, it takes the sidekick's `idle` for the end, with `last` for what came of it. A restart can fall between two of its polls with none of them failing (2026-11-15). Its script is host-tested by `webapp/tests/test_update_page.js`.

### What the release host must provide

The release host must provide two things:

- **The manifests over HTTPS with a publicly trusted certificate.** Their hashes are what each image is checked against.
- **An `Access-Control-Allow-Origin` header** that lets the sidekick's plain-HTTP page read them. This is a capability and not a security control. The host's worker sets it on `/download/*`.

The fetch stays a simple request, a `GET` with no custom headers, so there is no CORS preflight.

Measure any new host before adopting it, with the `curl` in [system.md](system.md), **Third-party services**. GitHub Releases, for one, sends no CORS header.

### A main board's image

A main board's image is downloaded and staged by the sidekick like its own, then sent down Port A by one function, `fw_transfer_run()`.

#### Staged as plain bytes

ESP-IDF's check, `esp_ota_end()`, refuses an image built for another chip. A main board's image is therefore written to the spare slot with the partition calls, each sector erased as the write reaches it. The size and hash are checked as for the sidekick's own image, and the version is read from the image's app description. The main board checks the rest when it has the image.

#### Sent a chunk and its answer at a time

The transfer is three kinds of message, defined in `porta_proto.h` under **Firmware update**:

1. `FW_BEGIN` carries the size, the SHA-256 and the version.
2. `FW_CHUNK`s carry 240 bytes each. Each is answered with the next offset the main board wants.
3. `FW_END` makes the main board check the image, make it the boot image and restart.

A message that gets no answer is sent again:

| Message | Wait for an answer | Tries |
| --- | --- | --- |
| `FW_BEGIN` | 10 s | 3 |
| `FW_CHUNK` | 3 s | 5 |
| `FW_END` | 30 s, because the main board reads the whole image back | 2 |

When the tries run out, the update fails with `link`.

#### Filler before a retry

Before a message is sent again, the sidekick sends filler: 259 zero bytes (`PORTA_PROTO_RESYNC_LEN`). No decoder can take the filler for a frame's start, and it is longer than any frame a decoder can be in the middle of.

Without the filler, a retry can be lost the way the first try was. On the bench (2026-11-10) the sidekick's HELLO lost bytes on its way to a main board that was writing flash. The decoder took the next chunk for the rest of that frame, then found a sync byte in the image's bytes, and five tries in a row went unanswered. The update stopped 308,400 bytes in, with "stopped answering during the transfer".

`host_test_fw_policy` reproduces that with the real decoder and an image that is the worst case, and shows the filler getting the first retry through.

#### An interrupted transfer resumes

Every answer says where the main board is, so a lost frame costs one resend.

A `FW_BEGIN` for an image the main board already holds part of is answered with the bytes it has. After a failure, starting the same update again therefore downloads the image again and sends only the rest. A main board that restarted has forgotten the transfer, and it starts from 0.

Seen on the bench (2026-11-10): the sidekick lost power 199,680 bytes in, and the next run sent the rest and the image booted.

#### Replies are read as they arrive

`uart_read_bytes()` waits out its timeout unless its whole buffer fills. That would add 50 ms to each chunk's 9-byte answer. While a transfer runs, the receive task therefore waits for one byte and takes what came with it.

#### Done means the new version reported in and was kept

After `FW_END` the state is `restarting` until two things are true. The main board's HELLO carries the requested version, and the main board says it has kept the image.

The sidekick asks the second with an `FW_END` abort. With nothing to abort, the main board answers OK, or `TRIAL` while the image is still on trial ([main_board.md](main_board.md), **Firmware updates**). Normally that is within 5 s of the restart.

The version alone is not enough. On the bench an image that never counted the sidekick as heard said HELLO for 120 s and then went back (2026-11-10).

The two failures are:

- `rolled_back`: a HELLO with another version, later than 4 s after `FW_END`. An earlier one does not count, because the old image is still running for the first moments.
- `no_host`: neither outcome within 240 s.

#### Installing a main-board build from a workstation

`python3 webapp/tools/install_firmware.py --board main` sends `poe_p4/build/poe_p4.bin` the same way. `--both` posts both images in one request, as the app does.

### Measured

**The TLS code the HTTP client links** (2026-11-10):

| What | Size |
| --- | --- |
| The image with `esp_http_client` | 1,102,368 bytes |
| The image with a client of our own over a socket | 1,011,232 bytes |
| The TLS code that nothing calls | 91 KB |

**A transfer to the main board** (2026-11-10, main board and sidekick at `7fdc14c`):

| What | Result |
| --- | --- |
| An 872,384-byte image | 74.4 s |
| Rate | about 11.7 KB/s, or 20 ms a chunk |
| Chunks refused or resent, and CRC errors | none |
| A whole update of the main board | 98 s |

The transfer is stop-and-wait at `PORTA_BAUD`, and the main board answers from its 10 ms loop.

The sidekick logs each run to its console and to the app's log: `SK firmware transfer: <sent> of <size> bytes in <s>`. Less than the image is sent when the main board already held part of it.

**In the code**

| What | Where |
| --- | --- |
| The decisions, and their host test | `sidekick/main/fw_policy.c`, `sidekick/main/fw_policy.h`; `host_test_fw_policy` |
| The start route | `post_start()`, `sidekick/main/fw_update.c` |
| Parsing a request, or a plan of two | `fw_request_parse()` and `fw_plan_parse()`, `fw_policy.c` |
| Whether an update may start | `fw_start_refusal()`, `fw_policy.c` |
| The plain-HTTP rule | `fw_url_ok()`, `fw_policy.c`; `CONFIG_ESP_HTTP_CLIENT_ENABLE_HTTPS=n`, `sidekick/sdkconfig.defaults` |
| The download | `download_into()`, `fw_update.c` |
| The sidekick's own image: sequential erase, ESP-IDF's check, the restart | `esp_ota_begin()` in `run_step()`; `esp_ota_end()` in `install_own()`; `RESTART_DELAY_MS`, `fw_update.c` |
| The status and cancel routes | `get_status()`, `post_cancel()`, `fw_update.c` |
| Keeping or rolling back a new image | `fw_confirm_decide()`, `fw_policy.c`; `fw_update_tick()`, `fw_update.c` |
| The record kept across the restart | `NVS_KEY_LAST` (`fw_last`), `fw_update.c`; `fw_last_result()`, `fw_policy.c` |
| Telling the main board an update is running | `host_link_update_mode()`, `sidekick/main/host_link.c` |
| Saying so again | `fw_hold_refresh_due()`, `fw_policy.c` |
| The workstation tool | `webapp/tools/install_firmware.py` |
| The release host's CORS header | `webapp/worker.js` |
| A main board's image: its version | `fw_image_version()`, `fw_policy.c` |
| The transfer | `fw_transfer_run()`, `fw_policy.c`; `transfer_to_host()`, `fw_update.c` |
| The messages, the chunk size and the filler's length | `PORTA_FW_CHUNK_MAX`, `PORTA_PROTO_RESYNC_LEN`, `components/porta_proto/include/porta_proto.h` |
| Sending the filler | `host_link_resync()`, `host_link.c` |
| Reading replies as they arrive | `host_link_fw_active()`, `host_link.c` |
| What the main board's HELLO means after `FW_END` | `fw_host_result()`, `fw_policy.c`; `install_on_host()`, `fw_update.c` |

## Why the sidekick has no TLS

The sidekick speaks plain HTTP in both directions: it serves the web app over HTTP, and it fetches firmware over HTTP. "TLS on the sidekick" is therefore two questions, one for each direction, and they have different answers. This section records both answers, and what would reopen each.

### As a client: not needed, and not free

The first question is whether the sidekick should call out over HTTPS.

**Nothing needs it.** The phone reaches every internet service ([system.md](system.md), **The inversion**). The one thing the sidekick fetches is firmware, and it checks each image against a SHA-256 that the browser read over HTTPS. That proves the image's integrity as well as TLS would. TLS would add only confidentiality, for a file that is public.

**Its costs, weighed honestly.** Some are weaker than they first looked:

| Cost | What it is | How much it weighs |
| --- | --- | --- |
| Flash | About 116 KB, measured on this target | Affordable: the image is about 1.25 MB in a 4 MB slot |
| CA bundle | It must track root-certificate rotation | Weak: the device updates itself, so only a device offline for years falls behind |
| Clock | Checking certificate dates needs the right time | Weak: ESP-IDF's mbedTLS skips the date check by default |
| RAM | A handshake needs tens of KB of heap, on a board with no PSRAM that is already running WiFi and the HTTP server | **Unmeasured**, and the one cost that could decide it outright |

**The cost that holds is architectural.** Once the device can speak HTTPS, the easy path for every new online feature becomes "have the sidekick call it". That erodes the inversion. Those features would also fail in AP mode, where the sidekick has no uplink, while the phone often still has cellular.

### As a server: it would fix the one real security limit, but it cannot be done properly

The second question is whether the browser should reach the sidekick over HTTPS.

**What it would fix.** The pairing token and all control traffic cross the LAN in clear ([system.md](system.md), **Who may key the transmitter**). HTTPS would close that. It would also make the app a secure context, which browsers require for geolocation, a service worker and an offline cache ([webapp.md](webapp.md), **A non-secure origin**).

**Why it cannot be done properly.** Browsers trust a certificate only for a name a public CA can verify, and `micro-ft8.local` resolves on one LAN. Each way round that fails:

- A **self-signed** certificate means a full-page warning to click through on every new phone and browser.
- A **private CA** means installing a root certificate on every phone.
- The scheme that works is a public domain name that resolves to the device's LAN address, with a CA-issued certificate. It puts the private key on the device and needs renewal every few months. Renewal needs internet and a correct clock, which is exactly what a summit in AP mode lacks.

**So the limit is accepted and scoped**: a nuisance control, on WPA2/WPA3 networks.

### What would reopen each

**Reopen TLS as a client** if the release host stops serving plain HTTP, or if a feature needs the sidekick itself to reach an HTTPS-only service with no phone present. Measure the handshake's heap first.

**Reopen TLS as a server** if a way appears to give a LAN device a browser-trusted certificate without renewal or a clock, or if the station will be operated on networks its owner does not trust.

## The access point

The sidekick runs its own WiFi network when it has no other way to be reached: with no WiFi credentials, after a sustained loss of its network, or when the operator picks AP mode. One function, `start_ap()`, brings that network up at `192.168.4.1`, where the sidekick answers to `micro-ft8.local` over mDNS. This section covers that network. It also covers the other side of WiFi: how the sidekick picks among a network's access points when it joins one in station mode, as a client.

### Eight clients

The access point takes at most eight clients. An operator's phone joins with its watch, and an iPad or Mac on the same iCloud account joins too when awake, because iCloud shares a joined network. Each holds a place while silent. With two places, a phone and its watch locked a laptop out (2026-11-18).

Eight devices can join, but not eight busy apps. What the clients' requests can hold is bounded by TCP slots, the connection records of lwIP, not by the number of clients (**Connections that are never accepted**). **Measured on the access point**, has what a client and a busy page cost.

### A 20 MHz channel

The access point uses a 20 MHz channel, not ESP-IDF's default of 40. On 2.4 GHz a 40 MHz access point takes two of the three channels that do not overlap, which crowds every network near a club station or a field day. Phones join at 20 MHz there anyway: an iPhone and its watch did when offered 40 (2026-11-18).

The narrower channel is not a cure for a client that drops. A laptop with a Qualcomm WCN6855 radio, the `ath11k` driver, left the access point every 30 s under load at 20 MHz and at 40 alike.

### Joining the strongest access point

When the sidekick joins a network that has several access points, it takes the strongest. The join scans every channel and sorts what it hears by signal, which makes a join two or three seconds longer.

The driver's default is to join the first access point of that name a scan meets. On a mesh of three nodes that left the sidekick at -88 dBm on the node a floor away, with a node in the same room, losing pings by the burst (2026-12-10).

### Moving off a weak access point

A sidekick left on a weak access point moves to a stronger one. The correction is needed because the strongest node does not always answer a join: of twelve joins on that mesh, two landed on a far node, one of them after an auth attempt went unanswered for a second (2026-12-10). The driver never leaves an access point it holds.

Once a second the main loop runs the rule, which uses these numbers:

| What | Value |
| --- | --- |
| A weak signal | under -80 dBm |
| Time on a weak signal before the first look | 10 minutes |
| How much stronger another access point must be | at least 15 dB |
| The longest wait between looks | 10.7 hours |
| What a look costs | 3 s off the channel |
| What a move costs | 5 s off the network |

While the signal is weak, each time the weak time reaches the wait, the main loop looks: it scans for the network's name. When another access point is stronger by the margin, the sidekick writes `SK wifi move: <dBm> here, <address> at <dBm>` into the event ring and disconnects. The rejoin takes the strongest. The sidekick never looks at a usable signal, on the sidekick's own network, or during a firmware update.

**Each look that leaves the link weak doubles the wait before the next,** from the first wait up to the longest. Ten minutes on end at a usable signal start it over. The wait grows because a look and a move both take the sidekick off the air, and a stronger node that answers no join is found again by every look. The bench run that showed this is in **Measured on the access point**.

**Not roaming.** ESP-IDF's roaming app is marked experimental, and by default it scans every 30 s under -50 dBm, which here is always. Each scan takes the radio off the channel the app polls on. The standard alternative, 802.11k/v, leaves the move to the mesh. A station that sits still needs only the one correction.

### The network's name and password

The name and password of the sidekick's network are the operator's to set, in Settings > Network. The app saves them with `POST /ap-config`, which requires the pairing token.

**The default name** is the open SSID `micro-ft8.local`, a space, and four hex digits. The digits are the last two bytes of the access point's MAC, which are also the end of its BSSID. `/api/config` carries the default as `sk_ap_default`, so the app's reset cards name this unit's network. A name the operator saves replaces the default. Saving no name, or **Reset to default**, stores no name, so the default always follows the MAC.

**A password** makes the network WPA2-PSK, and is 8 to 63 characters. The name and password are kept in NVS under the keys `ap_ssid` and `ap_pass`, and no route returns the password. Saving in AP mode answers the request and then restarts the sidekick, which brings the access point up under the new settings. Saving in station mode only saves.

The reasons behind those choices:

- **Why a password:** an open access point is what a phone with no internet offers to join, and on 2026-10-09 at a park that drew people to it.
- **Why the suffix:** without it every sidekick's network has the same name, and a phone takes two in range for one network. That happens at a club, at a field day, and to a tester with two units. The phone joins and roams between them unseen, the page then reads the other station, its pairing token is refused and its events resync.
- **Why the default is settled before 1.0:** the default is what every phone saves.
- **What the suffix costs:** the setup sheet loses its join-WiFi QR code, since a printed sheet cannot know the suffix, and a headless station cannot show the suffix before a phone joins.
- **What the suffix does not do:** it is no defence against an impostor, who can copy it. A password is.
- **Why a space, not a hyphen:** `micro-ft8.local-3FA2` reads as a host name to type.
- **Why not a hidden SSID:** a phone must then be told the name by hand, and with a password a hidden name adds nothing.

**Not yet verified on a phone:** [TEST_PLAN.md](../TEST_PLAN.md), the AP name and password row.

### Resetting the name and password with the button

Holding the button on the sidekick for about ten seconds erases the name and password and restarts the sidekick, so a forgotten password needs no WiFi to undo. A factory reset erases both as well.

The page counts the hold with the operator:

1. Every `GET /api/events` reply carries the seconds held so far as `hold`, and the total needed as `hold_of`.
2. The page shows a card from the second second of the hold.
3. The restart waits 1.5 s after the last second, so that the card can say the sidekick is resetting.

The press at the start of a hold also opens the pairing-token window, as any press does.

### The lease is address-only: no router, no DNS server

The DHCP lease the access point gives a client is address-only: it offers neither a router nor a DNS server. Without a route out, the access point is a local link, and a phone's internet can only go over cellular.

The sidekick has no uplink, so an offered router is a default route to nowhere, and the phone may try it before cellular. On the 2026-10-09 activation, with a lease that offered both, the phone had internet only some of the time, while with WiFi off it had internet throughout ([system.md](system.md), **Connectivity**).

The build setting `CONFIG_LWIP_DHCPS_ADD_DNS=n` is part of the mechanism. With it on, ESP-IDF offers the sidekick's address as the DNS server whatever the code asks, so the sidekick's WiFi code refuses to build with it on.

The address-only lease was field-checked on 2026-10-10, with sidekick build `2e3e323-dirty` and an iPhone: the lease showed no router, and over 30 minutes on the access point every internet use worked.

### Why not a captive portal

A captive portal cannot coexist with an address-only lease. iOS raises the portal sheet only when its probe goes out over the WiFi, which needs an offered router and a DNS server that answers every name with `192.168.4.1`. The sheet reaches "Done" only when that probe gets Apple's success page, and from then on iOS treats the WiFi as its internet.

A portal was tried with DHCP option 114 on 2026-09-20 and 21. The sheet never reliably reached "Done", iOS kept re-intercepting page loads in Safari, and the captive state fought cellular. The standard API for option 114, RFC 8908, also needs an HTTPS URL, which the sidekick cannot serve (**Why the sidekick has no TLS**).

Instead, the SSID names the address to open, and the setup sheet's QR code opens it.

### Measured on the access point

**Clients on the access point:**

| What | Result |
| --- | --- |
| Heap for one joined client | about 1.2 KB |
| Six app pages and a phone at once | 14 of the 16 TCP slots in use, and a page load on the phone failed once |

**A stronger node that answers no join** (bench, 2026-12-23). The run is the reason the wait between looks doubles.

| What | Result |
| --- | --- |
| The stronger node, as the sidekick heard it | -63 dBm; it answered no association, from the sidekick under either of two addresses |
| A laptop joined to that node's radio at -37 dBm | 40% and then 65% of its pings unanswered |
| The node's other radio, and the far node's | none to 5% of pings lost |
| The sidekick, every ten minutes | left the far node for the stronger one, and was back on the far node five seconds later |

**In the code**

| What | Where |
| --- | --- |
| Starting the access point: eight clients, 20 MHz | `start_ap()`, `sidekick/main/wifi_prov.c`; `max_connection`; `esp_wifi_set_bandwidth()` |
| Joining the strongest access point | `try_join()`, `wifi_prov.c` |
| Looking for a stronger access point, and moving | `wifi_prov_weak_link_tick()`, `wifi_prov.c`, called from the main loop |
| The rule and its waits | `sidekick/main/wifi_move.h`; `wifi_move_wait_s()`; host-tested by `host_test_wifi_move` |
| The default name | `ap_name_default()`, `sidekick/main/ap_name.c`; host-tested by `host_test_ap_name` |
| The button hold, and its length | `button_check_hold()`, `sidekick/main/main.c`; `WIFI_PROV_AP_RESET_HOLD_SECS`, `sidekick/main/wifi_prov.h` |
| The page's card for the hold | `updateResetHold()`, `webapp/app/op_poll.js` |
| The address-only lease | `ap_lease_local_only()`, `wifi_prov.c`; `CONFIG_LWIP_DHCPS_ADD_DNS`, `sidekick/sdkconfig.defaults` |

## The name `micro-ft8.local`

The operator reaches the sidekick by name, not by address. One function, `mdns_bring_up()`, makes the sidekick answer `micro-ft8.local` over mDNS, and this section says what that covers and why a lookup can still fail.

### What the sidekick answers

The sidekick answers `micro-ft8.local` in both modes, on its own network and on one it has joined, and it advertises the `_http._tcp` service. It has no IPv6 address, so AAAA questions go unanswered and a phone uses the A record. The responder is the `espressif/mdns` component, pinned at 1.15.1, and is started in `sidekick/main/wifi_prov.c`.

### A failed lookup is usually multicast loss

On a home network, a failed lookup is usually WiFi multicast loss, not a fault in the responder. An access point sends multicast with no acknowledgement and no retry, so a phone's lookup can fail while the sidekick is up and serving.

The library version does not change this. The lever is the access point's multicast handling, such as a multicast-to-unicast option where it has one, and not the sidekick's firmware.

### Measured lookups

In station mode, from a laptop on the same WiFi (2026-11-01):

| What | Result |
| --- | --- |
| mDNS questions sent to the multicast group | 17% unanswered |
| The same question sent unicast to the sidekick's address | answered 59 times in 60 |
| Ping | under 3% lost |
| mDNS 1.8.2, with the WiFi dropped every two minutes | 13% missed |
| mDNS 1.14.1, with the WiFi dropped every two minutes | 18% missed |

## First install

A new sidekick gets its first firmware over USB-C, and every later update over WiFi. This section covers that first flash and what it erases.

USB-C is the only wire flash path. The ROM bootloader listens only on UART0's default pins, never on Grove ([`sidekick/README.md`](../../sidekick/README.md)).

A new unit is flashed with the merged `0x0` image, which `tools/merge_sidekick_bin.sh` builds and the downloads page also offers. The unit then serves the app, which is in that image (**Web root**), with no internet needed. After that it updates over WiFi (**Firmware updates**).

### A USB flash is a full wipe

A USB flash erases everything the sidekick stored (maintainer, 2026-11-15). The merged image is written from 0x0, and `merge_bin` fills its gaps with 0xFF, the NVS partition at 0x9000 among them. The downloads page goes further and erases the whole chip first (`eraseAll: true`, `webapp/downloads.html`).

The sidekick therefore forgets its WiFi and its pairing, and comes up on its own network as a new unit. Its image is not on trial (**A new image runs on trial**).

A USB flash is for a new setup or a full recovery, and the downloads page and Getting started say so. Every update is over the air.

The wipe was checked on 2026-11-15 with `esptool`'s erase and a write of the merged image at 0x0: the sidekick booted `ota_0` with no stored credentials and its own network up.

## Port A: the link to the main board

Everything the app needs crosses Port A: decodes at slot cadence, transmit control, config reads and writes, and the log. One header, `components/porta_proto/include/porta_proto.h`, defines the message set. It is the source of truth, and `host_test_porta_proto` tests it on the host. The sidekick's side of the link is `sidekick/main/host_link.c`, and the main board's side is `components/porta`.

This section covers the protocol's design and versions, the link's speed, and then each thing the sidekick serves the browser with the Port A messages behind it. For each HTTP route it says whether the pairing token is required or the route is open ([system.md](system.md), **Who may key the transmitter**).

### The protocol's design

Three properties shape the protocol:

- **Framed messages over a byte pipe.** The framing assumes no stream, so the transport could change without touching the app or the API.
- **Board-agnostic.** The protocol is specified against the application, never against board hardware, so a second main board could be added without a per-board build or an `#if` in the sidekick.
- **Asymmetric traffic.** Commands are rare and want low latency. Decodes arrive every 15 s and tolerate hundreds of milliseconds. A full slot of decodes is about 3 KB, so sustained load is a couple of hundred bytes per second.

### Protocol version and build version

Each end reports two things about itself, which answer different questions: the protocol it speaks, and the build it is.

**The protocol version** is `PORTA_PROTO_VERSION`, carried in the HELLO message. Both ends send HELLO every 5 s, with the protocol version and the build's version. A mismatch is logged, not refused, so both ends must be flashed together when the version changes.

The sidekick serves both pairs in `/api/config`: the main board's as `host_fw_version` and `host_proto`, and the sidekick's as `sk_fw_version` and `sk_proto`.

**The sidekick's build identity** is the version its build reports, which comes from `tools/git_version.cmake`. It is the version of its release channel when CI builds it, or its exact git SHA plus a dirty flag ([RELEASE_PROCESS.md](../RELEASE_PROCESS.md), **An image carries its version**). CI pins `MICROFT8_GIT_SHA`, because a pull request builds a synthesized merge commit, and that is not a SHA anyone can check out.

### What is frozen from v15

From v15, the messages that carry a firmware update never change layout: the frame, HELLO, ACK and NAK, the `UPDATE_MODE` action, and the `FW_BEGIN`, `FW_CHUNK` and `FW_END` messages. Any two builds from v15 on can therefore carry a firmware update between them, whatever else differs. `host_test_porta_proto` pins their bytes.

Later versions have changed what `UPDATE_MODE` means without changing its bytes. By v17 the main board only ACKed it, for the sidekicks of v15 and v16 that ask before their own update. Since v18 it tells the main board that an update is running or is over (**Firmware updates**).

The rule has been seen working: an update from `62e1c70`, a v15 build, to `1e55290`, a v16 build, carried both boards across.

### What each version added

The header lists every version. This table has the ones that shaped what the sidekick serves, and where this section describes each.

| Version | Date | What it added | Described in |
| --- | --- | --- | --- |
| v2 | 2026-09-28 | A decode's slot and dial | **What the rows carry** |
| v4 | 2026-09-30 | The SWR sweep | **The SWR sweep** |
| v10 | 2026-10-24 | The `RADIO_STATE` event | **What the rows carry** |
| v11, v12 | 2026-10-27 | The `ACTIVITY` event; in v12, a frequency mask per block | **What the rows carry** |
| v15 | 2026-11-10 | The main board's firmware update, and the frozen messages | **What is frozen from v15** |
| v16, v17 | 2026-11-10 | A new meaning for `UPDATE_MODE`, in the same bytes | **What is frozen from v15** |
| v18 | 2026-11-12 | `UPDATE_MODE` says an update is running or is over | **What is frozen from v15** |
| v20 | 2026-11-17 | A queue entry's mode, dial and offset | **What the rows carry** |
| v23 | 2026-11-26 | The QSO log read by record: `LOG_PAGE` and `LOG_SET` | **The QSO log** |
| v24 | 2026-11-27 | The removal of the read by day | **The QSO log** |
| v25 | 2026-11-27 | A call filter on `LOG_PAGE`, and its `SUMMARY` | **The QSO log** |
| v26 | 2026-11-27 | `LOG_IMPORT`, the imported mark, and the station's own records alone | **The QSO log** |
| v27 | 2026-11-27 | What the log knows of a decode's sender | **What the rows carry** |
| v28 | 2026-11-27 | `HEARD_PAGE`, a page of the heard ring | **The heard ring** |
| v29 | 2026-11-28 | What the log knows of a heard row's sender | **The heard ring** |
| v30 | 2026-11-28 | The station's own transmissions in the heard ring | **The heard ring** |
| v32 | 2026-12-08 | The `BOOT` event | **A main board that restarted** |
| v34 | 2026-12-17 | The TX HUD names the channel on the air | **What the rows carry** |

### The link's speed

Port A rests at 2500000 baud, the constant `PORTA_BAUD`. Both main boards held that rate in the stress test, and 4000000 did not (**Measured on Port A**).

Four things hold the rate:

- The UART FIFO is 128 bytes.
- Both boards' UART interrupts are in IRAM, so that a flash access cannot stall them (`CONFIG_UART_ISR_IN_IRAM`). The main board's have been there since 2026-11-10, when its flash writes during a firmware update were seen to cost frames.
- The sidekick's receive buffer is 8192 bytes, large enough for one fill of the peer's 4096-byte transmit ring.
- The main board's receive buffer is 4096 bytes, with a separate reader task.

The decoder does not rescan after a lost byte.

The frame stays at 255 bytes of payload. A firmware update waits on one answer for each 240-byte chunk (**A main board's image**). If its measured time is too long, the fix would be a window on `FW_CHUNK` (idea [w7rf](../roadmap/ideas.md#w7rf)).

### The stress test

The link's stress test stays in the page, hidden. The element `#linkTest` in `webapp/app/app.html` has the `hidden` attribute, and removing it shows the controls Bytes, Baud, Run and Stop.

| Route | Access | What it does |
| --- | --- | --- |
| `POST /api/link-test` | token required | The body is `rx`, `rx <bytes> <baud>` or `stop`. A bare `rx` is 14 MB at `PORTA_BAUD` |
| `GET /api/link-test` | open | The live counters |

The sidekick is the coordinator. A run at a rate other than the resting rate is one switch, and then both ends return to `PORTA_BAUD`. The run does not key the radio. The test is protocol version 6, and its codec is host-tested in `host_mock`.

### The event feed

The browser learns what the station is doing by polling `GET /api/events?since=<seq>`, an open route. The sidekick keeps a ring of the last 128 events, `RING_LEN`, so that a client can catch up after a short gap.

**What the ring holds.** The ring holds decodes, the queue, state, activity and the rarer log lines. The main board's per-slot lines go to its console and not here ([decode.md](decode.md), **Slot lines**).

**Ring entries are the Port A structs themselves.** A frame is parsed straight into an entry, an `event_t`, so every field the frame carries reaches the browser. A field-by-field copy once dropped the `not_keyed` field of the TX HUD, the report of the transmission on the air.

**How long the ring lasts.** The ring covers about 55 s on a quiet band. On a busy band with FT8 and FT4, where decodes, state and activity come to about 5 events a second, it covers 26 s. At 64 entries a stalled server lost events in under a minute (2026-11-07, counted by `sk_ring_gaps`). An event is 180 bytes and the sidekick's ESP32-S3FN8 has no PSRAM, so the ring is internal RAM. A larger ring waits for `sk_heap_min` to show room.

**A client that fell behind is told so.** When a client's `since` is older than anything the ring holds, the reply starts at the oldest event the ring has and carries `"lost":1`, and `sk_ring_gaps` counts it. The reply carries `"lost":1` in the same way when an event is overwritten while the reply is being written. The page then reads `/api/state` in the same poll and follows from its `seq` (**The state a new page reads**). It therefore shows the newest slots, not a feed with a hole in it.

**A reply is sent a few KB at a time.** The rows of an events or state reply are written into a 4 KB buffer, which is sent as one chunk when full. With one chunk per row, an event was six small socket writes, and TCP held each back until the last was acknowledged. A full ring then took 1 to 2.5 s to send, every other request waited behind it, and a reader that fell behind asked for more the next time. **Measured on Port A** has the times with batching.

### What the rows carry

Each row of the feed has a `d` that says what kind of event it is. This table gives the fields that the versions in **What each version added** added, with the name each has in the JSON.

| Row | Fields | What they mean |
| --- | --- | --- |
| Decode, `"d":1` | `si`, `sl`, `fq` | The slot's index, the slot's length, and the dial frequency at the middle of the decode's signal |
| Decode | `wk` | What the log knows of the sender, the `PORTA_WORKED_*` bits of the `DECODE` message's flags byte |
| `QUEUE_ENTRY`, `"d":2` | `md`, `fq`, `off` | The entry's mode, the dial it transmits from, and the QSO's held offset |
| TX HUD, `"d":4` | `md`, `fq` | The mode and dial of the channel on the air |
| `SWEEP`, `"d":6` | `k`, `r`, `hz`, `swr`, `why` | See **The SWR sweep** |
| `RADIO_STATE`, `"d":7` | `hz`, `tx`, `md`, `sp`, `want` | The radio's report of its state; `md` is the MD digit, and `want` the dial wanted ([webapp_operate.md](webapp_operate.md), **The radio bar**) |
| `ACTIVITY`, `"d":8` | `ch`, `md`, `si`, `bm`, `b`, `lo`, `hi`, `v`, `m` | Band activity, about one event a second while receiving, with a frequency mask for each block ([decode.md](decode.md), **Band activity**) |

**A decode's dial.** The main board takes a decode's dial from `components/dial_history`, where the frequency the radio reports is noted ([radio.md](radio.md), **The dial a decode was heard on**).

**A queue entry's channel and offset.** The mode is a number, 0 for FT8 and 1 for FT4, so that a later mode needs no new bit. The dial is the one the entry transmits from. On a station with one QMX that is the dial of the entry's mode on the band, worked out as the event is sent. The name `fq` is the one decodes use for the dial. The offset is the QSO's held offset ([autoseq.md](autoseq.md), **TX offset**). It is 0 until the entry's first transmission is armed, so an entry waiting behind another reads 0. The main board builds the event from the queue entry in one function, `queue_entry_event()`, which the scenarios in `host_mock` share.

**The TX HUD names the channel on the air.** It names the channel as a queue entry does, which is why its fields have the same names as that row's. The channel is the channel of the transmission's queue entry, or Tune's channel during a Tune. `fq` is 0 where no channel is known, as on the falling edge of the panel. Every page shows that channel on the radio bar, and does not work it out from the page's copy of the queue ([webapp_operate.md](webapp_operate.md), **The radio bar**).

### The state a new page reads

A page that has just loaded first reads `GET /api/state?slots=<n>`, an open route. The reply is the station as it is now, in the shape of an `/api/events` reply, and the page then polls events from the reply's `seq`.

**What is state.** The sidekick builds the snapshot from the same events as the ring, in the same critical section. It holds:

- the newest `n` decode slots, at most `EVENT_STATE_SLOTS_CAP`, which is 4;
- every live queue entry;
- the last slot state, TX HUD, USB status and radio state.

Log lines, sweep progress and band activity are not state. The page asks for the cap, its `DECODE_STATE_SLOTS`, and reads the rest of its two minutes of decodes from the main board's heard ring.

**Why the ring cannot serve a new page.** The main board re-sends every live queue entry each second, so on a busy band the ring holds less than a slot. A reload that replayed the ring did so over the browser's cache, which could be hours old.

**When a queue entry leaves the snapshot.** An entry leaves on IDLE. It also leaves when it has not been re-sent for 4 s, which covers a lost IDLE.

**After a sidekick restart** the snapshot is empty until the main board next sends. The page shows that, not its cache.

**Memory.** The snapshot is about 19 KB of static RAM. That is room for every slot the cap allows, each full at `RX_MAX_DECODES` decodes, and for `AUTOSEQ_MAX_QUEUE` queue entries.

### A main board that restarted

Every page is told when the main board restarts. The main board says which start it is in a `BOOT` event, and the sidekick's `event_state_boot()` compares each one with the last.

**Why it is needed.** A restarted main board that is idle sends nothing, so the sidekick and each page kept what they held of the start before. On the bench (2026-11-14) the radio bar kept a stop's reason until the page was reloaded. HELLO cannot say it, because HELLO is frozen and reads the same before and after a restart.

**What the main board sends.** As it starts, the main board picks a number at random. It sends the number in a `BOOT` event as the first frame of its link, ahead of anything the sidekick would keep. It sends it again ahead of each HELLO, so one lost frame cannot hide a restart.

**The first `BOOT` follows resync bytes.** A main board that restarted partway through a frame left the sidekick's decoder waiting for the rest of that frame, and the decoder would swallow the first `BOOT`. So the first `BOOT` goes behind `PORTA_PROTO_RESYNC_LEN` bytes that put the decoder back to hunting for sync.

Reading the restart one `BOOT` late, with the next HELLO, costs more than 5 s. The USB status and radio state that the new start sent in between are dropped with the old ones. The main board says each only when it changes, so `/api/state` then has neither until the radio is replugged. A first `BOOT` that fails its CRC still has that effect. It has not been seen.

**What the sidekick does with a different number.** A different number is a restart. In one hold of the lock, the sidekick:

1. drops the queue, slot state, TX HUD, USB status and radio state it kept, for the new start to send again;
2. keeps the decodes, which were heard whichever start heard them;
3. writes "main board restarted" to the ring;
4. notes the ring's next seq as the restart mark.

The steps share one hold of the lock because a reader served between the line and the mark would never be told.

**What a client sees.** A client whose `since` is before the mark is answered with no events and `"lost":1,"restarted":1`. It reads `/api/state` as a client that fell behind does, and the page also drops what it keeps on its own account ([webapp_operate.md](webapp_operate.md), **The radio bar**).

**What does not count.** `BOOT` is not served as a row and is not counted in `sk_ring_gaps`. The first number heard after the sidekick itself starts is not a restart, because the sidekick holds nothing yet. A cable pulled and put back is not a restart either, since the number is the same.

The logic is host-tested by `host_test_event_state`, and the event's bytes by `host_test_porta_proto`.

### The SWR sweep

The SWR sweep is run by the main board ([radio.md](radio.md), **The SWR sweep on the main board**). The sidekick only relays it: the main board validates the ranges and its state, and a refusal comes back as `{"ok":false,"why":...}`.

**Starting and stopping.** `POST /api/swr/start`, token required, sends the `SWEEP_START` action. Its body is `lo-hi-step,lo-hi-step` in kHz, at most 12 ranges. Stopping a sweep is `/api/tx/cancel`.

**Progress** comes back as the `SWEEP` event, a row of the event feed with these fields:

| Field | Meaning |
| --- | --- |
| `k` | 0 a point, 1 a band skipped, 2 done, 3 aborted |
| `r` | The range |
| `hz` | The frequency |
| `swr` | The SWR in hundredths, or -1 for none |
| `why` | 0 cancelled, 1 CAT lost, 2 stalled |

A sweep produces about 1.3 points a second. A page that polls about once a second keeps up with it through the event ring, but a page that sleeps through the sweep does not. The page marks what it never received as missing ([webapp_tools.md](webapp_tools.md), **The SWR sweep**).

### The QSO log

Every reader of the QSO log pages through it by record ([logging.md](logging.md), **The store on the main board**). There is no read by day: `GET /api/log/files` and `/api/log/entries?file=` do not exist, nor do the `FILE_LIST` and `FILE_READ` messages behind them, the day list and a day's page.

| Route | Access | Port A message |
| --- | --- | --- |
| `GET /api/log/entries` | open | `LOG_PAGE` |
| `PATCH /api/log/entries?id=N` | token required | The `LOG_SET` action; the body is ADIF fields |
| `POST /api/log/import` | token required | The `LOG_IMPORT` action |
| `DELETE /api/log/files` | token required | Deletes a day, or all |

**Reading a page.** `GET /api/log/entries` takes these parameters:

| Parameter | Effect |
| --- | --- |
| `before=<date>.<HHMM>.<id>` | The cursor: rows older than this one |
| `take=` | How many rows to ask for |
| `unsent=1` | Only the records QRZ lacks |
| `date=` | One date's records |
| `call=` | One call's records |
| `own=1` | The station's own records alone |

A call is letters, digits and `/`. It is decoded first, because the page sends `/` as `%2F`.

The main board answers `LOG_PAGE` with rows, then a `SUMMARY` of what the filter matches, then the ACK. Every row carries its record's `id` and `date`, and a row of an imported record carries `"imported":1`. The sidekick serves the summary's count as `total`, and the rest as `summary`:

| Field of `summary` | Meaning |
| --- | --- |
| `first`, `last` | The oldest and newest date, `YYYYMMDD` |
| `days` | How many dates |
| `pairs_total` | How many band and mode pairs there are |
| `pairs` | The pairs, each `{band, mode, n}` |

**Importing.** The body of `POST /api/log/import` is up to 3 KB, with one record or one slice of a record on each line. The sidekick sends the lines to the main board one at a time, waiting for each answer. It then answers `{"ok":true,"taken":N,"lines":N,"refused":[{line, why}]}`.

### The heard ring

`GET /api/heard` reads a page of the main board's heard ring ([decode.md](decode.md), **The heard ring**) with the `HEARD_PAGE` message. The route is open, because it serves what was heard on the air, as the event feed does.

The request takes `call=` for one sender's decodes, a call being letters, digits and `/`; `before=<seq>` as the cursor; and `take=`. The main board answers with up to 24 rows, a limit set by its outbound queue, then a group for each band and mode, a summary, and the ACK. The sidekick gathers them in the buffer that `LOG_PAGE` uses, which is free because one request to the main board runs at a time.

The reply has three parts:

| Part | Contents |
| --- | --- |
| `decodes` | Rows in the shape of an `/api/events` decode. `s` is the ring's seq, and the next page's cursor |
| `groups` | Each has `band`, `sl`, `n`, `first`, `last`, `now`, `median`, `best` and `hourly`. `hourly` is ten values, oldest first, with `null` for an hour with nothing |
| Totals | `total`, `since`, `hour_end`, `wrapped`, `more_groups`, `more` and `lost` |

Two fields on a row go beyond a live decode's:

- **`wk`** is what the log knows of the row's sender when the page is read, as `PORTA_WORKED_*` bits. The main board works it out from the row's text, split as the decoder splits it. Operate's slots filled from the ring are therefore marked as its live ones are.
- **`tx`** marks one of the station's own transmissions, which the ring also holds, and says how it ended: 1 sent whole, 2 stopped, 3 not keyed. On the wire it is the `PORTA_HEARD_TX` flag with how the transmission ended.

### A reply cut to fit

A log page or a heard page that the sidekick's 4,096-byte buffer cannot hold whole says `"cut":true`. The reply ends at the last row that fit, and the page asks again from that row.

Once one row does not fit, every later row is left out with it. The rule exists because, without it, a shorter row further on fitted and the row that was skipped was lost (bench, 2026-11-28).

Room for a heard page's groups is kept in the same buffer, so a full heard page is cut most of the time.

### Config, and the station's settings file

The station's settings are read with `GET /api/config`, open, and written with `PUT /api/config`, token required.

The open read carries the QRZ logbook key masked. The main board masks it whenever it is asked for every key. `GET /api/qrz_key`, token required, asks the main board for that one key and gets it whole ([webapp_settings.md](webapp_settings.md), **Settings that live on the station**).

A config read that the main board has not answered by halfway through its wait is sent again. The retry asks for the same key, never for all keys, because a retried read of one key would otherwise come back masked.

**`GET /api/station.json` is the main board's settings file**, with every radio's section in it ([main_board.md](main_board.md), **The settings file**). The app uses it for its download and for the help email. It is an open read, as `/api/config` is, because the main board masks the QRZ key before the text leaves it.

1. The sidekick asks with the `STATION_FILE` message.
2. The main board answers with the file's text, cut into `FILE_DATA` rows of up to 254 bytes, and an ACK.
3. The sidekick joins the rows in the buffer a log page uses, and sends the text as the reply's body with nothing of the sidekick's around it.

A file longer than that buffer (**A reply cut to fit**) is refused whole with `{"ok":false,"why":…}`, since a cut file would not parse.

### What the sidekick answers for itself

Every `GET /api/config` reply carries the sidekick's facts about itself, the `sk_*` fields, with no help from the main board. They are built at reply time, and they are in the `{"ok":false,...}` reply too, the one sent when the main board does not answer. The web app shows them only from a live reply, never from its browser cache.

| Fact | Fields |
| --- | --- |
| Firmware version | `sk_fw_version` |
| The app it serves (**Web root**) | `sk_app` |
| WiFi mode, network and IP | not named here |
| The station link's signal in dBm, its channel and its access point; each is empty while not joined | `sk_rssi`, `sk_channel`, `sk_bssid` |
| Uptime, and the link counters | not named here |
| Internal heap: free now, lowest since boot, largest free block | `sk_heap_free`, `sk_heap_min`, `sk_heap_largest` |
| The DMA-capable part of the heap: free bytes and largest block | `sk_heap_dma_free`, `sk_heap_dma_largest` |
| Allocations that failed (**Memory that cannot be sent is let go**) | `sk_alloc_fails`, `sk_alloc_fail_size`, `sk_alloc_fail_caps`, `sk_tcp_shed` |
| TCP connections, the worker queue and the sender pool | named in **Connections that are never accepted**, **A slow client holds one sender**, **Every reply has a send deadline** and **The held check** |
| The gateway watch (**The gateway watch**) | `sk_gw_quiet_s`, `sk_net_rejoins`, `sk_net_restarts` |

**`host_linked`**, among them, says whether a main board is there at all. It is `1` while the main board's last HELLO is under 16 s old, `HOST_LINK_HELLO_FRESH_MS`, which is the same test the start of a firmware update uses. The app's **Main board not connected** state reads it ([webapp_operate.md](webapp_operate.md), **The radio bar**).

### Measured on Port A

**The link's rate** (2026-10-01):

| What | Result |
| --- | --- |
| 14 MB both ways at the resting rate, on both main boards | no drops and no CRC errors |
| Decodes, with the link opened at the resting rate | reached the app |
| The next rate tried | did not hold |
| The receiver on during a link test at the resting rate | no extra hiss audible |

**A whole-ring reply of 19 KB**, with the sidekick on USB power (2026-11-08, `tools/sidekick_latency.py`):

| | Median | Worst |
| --- | --- | --- |
| Batched | 99 ms | 226 ms |
| One chunk per row | 265 ms | 2.6 s |

**In the code**

| What | Where |
| --- | --- |
| The message set and the protocol version | `PORTA_PROTO_VERSION`, `components/porta_proto/include/porta_proto.h` |
| The main board's side of the link | `components/porta/porta.cpp` |
| The resting rate | `PORTA_BAUD`, `porta_proto.h` |
| UART interrupts in IRAM | `CONFIG_UART_ISR_IN_IRAM`, `sidekick/sdkconfig.defaults` and `poe_p4/sdkconfig.defaults` |
| The event ring and its size | `RING_LEN`, `sidekick/main/host_link.c` |
| A ring entry | `event_t`, `sidekick/main/event_state.h` |
| Where a reply starts, and `"lost":1` | `event_ring_from()`, `sidekick/main/event_state.c`; host-tested by `host_test_event_state` |
| Batching a reply | `batch_add()`, `host_link.c` |
| A decode's dial | `components/dial_history`; `radio_control_dial_tick()`, `components/radio_control/radio_control.cpp` |
| The queue entry's event | `queue_entry_event()`, `components/autoseq/include/queue_event.h` |
| The TX HUD's channel on the wire | `mode` and `dial_hz` of `porta_tx_hud_event_t`, `porta_proto.h` |
| The channel of a transmission, or of Tune | `tx_scheduler_hud_snapshot()`, `poe_p4/main/tx_scheduler.cpp`; `s_tune_channel` and `porta_p4_tx_hud_tick()`, `poe_p4/main/porta_host.cpp` |
| The state snapshot | `event_state.c`; `EVENT_STATE_SLOTS_CAP`, `event_state.h` |
| The slots a page asks for | `DECODE_STATE_SLOTS`, `webapp/app/op_decodes.js` |
| Sending `BOOT`, and the resync bytes | `enqueue_boot()`, `porta.cpp`; `PORTA_PROTO_RESYNC_LEN`, `porta_proto.h` |
| Detecting a restart | `event_state_boot()`, `event_state.c` |
| The restart mark, and a client behind it | `s_restart_floor`, `host_link.c`; `event_ring_restarted()`, `event_state.c` |
| Decoding `call=` | `url_query_callsign()`, `sidekick/main/url_query.c`; host-tested by `host_test_url_query` |
| The key a config retry asks for | `s_config_get_key`, `host_link.c` |
| Sending the settings file | `porta_emit_station_text()`, `porta.cpp` |
| Joining the settings file's rows | `station_text_add()`, `host_link.c` |
| The sidekick's facts in a config reply | `send_config_reply()`, `host_link.c` |
| How fresh a HELLO must be | `HOST_LINK_HELLO_FRESH_MS`, `sidekick/main/host_link.h` |

## Tasks and cores

This section covers the tasks the sidekick runs, how a request to its web server is shared among them, how its heap is kept from filling with bytes it cannot send, and what it logs so that one kind of stall can be told from another afterwards. The place to start in the code is the main loop in `app_main()` (`sidekick/main/main.c`): once a second it runs every count and every watch described here.

Nothing of ours is pinned to a core. FreeRTOS places our tasks, and ESP-IDF pins some of its own to CPU0 by configuration (`sidekick/build/sdkconfig`, generated from `sidekick/sdkconfig.defaults`).

The subsections come in four groups:

- **The tasks:** the list, and what the main loop does and prints each second.
- **Serving requests:** which task answers which request, the deadline on every reply, and how a full server takes a new connection.
- **Memory:** the limits that keep one stalled link or one burst of traffic from taking the whole heap.
- **Faults:** what each kind of stall logs, the watch that restarts a sidekick that cannot send, and a bench tool that makes that fault on demand.

Several subsections refer to one fault that is not yet explained, called **the transmit wedge** here. Requests reach the sidekick and nothing it sends leaves, while it stays on its network and reads `wifi=up` with a good signal. It comes by itself once in hours (row [pfw2](../ROADMAP.md#pfw2)).

Every line quoted in this section that starts `SK` is written into the event ring as well as onto the console, so it can be read from the app.

### The tasks

| Task | Created by | Priority | Core | Stack | Job |
| --- | --- | --- | --- | --- | --- |
| main loop | `app_main()`, `main.c` | 1 | CPU0 | 3.5 KB | Wakes once a second for the housekeeping and the watches listed in **The main loop and the `alive` line** |
| `porta_rx` | `host_link.c` | 5 | any | 6 KB | Reads Port A, parses frames, fills the event ring, the state snapshot and the reply state, and pumps the link test |
| `httpd` | `wifi_prov.c`, by `httpd_start()` | 5 | any | 8 KB | Accepts connections, reads each request and hands it to a worker or a sender. It runs only what answers at once: the settings pages, the bench push, and the link test's counters |
| `http_main_board` | `http_worker.c` | 5 | any | 8 KB | Runs the handlers that send to the main board and wait on `porta_rx` for its reply, one at a time |
| `http_send0` to `http_send2` | `http_worker.c` | 5 | any | 6 KB each | The sender pool: files, events and state, each sent at its client's pace |
| `scan_fresh` | `wifi_prov.c` | 3 | any | 3 KB | AP mode only: keeps the WiFi scan list fresh for provisioning |
| WiFi driver, mDNS, `esp_timer` | ESP-IDF | IDF defaults (mDNS 1) | CPU0 | — | |
| lwIP `tcpip` | ESP-IDF | 18 | any | — | |

A request takes one of three paths. `httpd` accepts the connection and reads the request. If the request needs the main board, `httpd` hands it to `http_main_board`, which sends a frame over Port A and waits for `porta_rx` to store the main board's reply. If it is a file, an events read or a state read, `httpd` hands it to the sender pool, which answers from what `porta_rx` already holds. The few requests that answer at once stay on `httpd`.

```mermaid
flowchart LR
    browser["Browser"] -- "request" --> httpd["httpd<br/>accepts, reads, hands over"]
    httpd -- "needs the main board" --> worker["http_main_board<br/>one request at a time"]
    httpd -- "a file, events or state" --> senders["http_send0 to http_send2<br/>the sender pool"]
    worker -- "frame over Port A" --> mb["Main board"]
    mb -- "frames over Port A" --> rx["porta_rx<br/>event ring, state snapshot,<br/>reply slot"]
    rx -- "the reply" --> worker
    rx -- "ring and snapshot" --> senders
    worker -- "answer" --> browser
    senders -- "answer, at the client's pace" --> browser
```

### The main loop and the `alive` line

The main loop is the sidekick's housekeeping, and it reports on the USB-C console. That is out of band, so it still reports while the web server is stalled.

On every pass, once a second, the loop:

- marks a new firmware image valid when it has earned it (**Firmware updates**);
- opens the pairing token's disclosure after a press of the button;
- counts a hold of the button (**Resetting the name and password with the button**);
- counts the TCP connections (**Connections that are never accepted**);
- runs the held check on the server's task (**The held check**);
- runs the failed-allocation check (**Memory that cannot be sent is let go**);
- runs the heap-low check (**A heap low says what came with it**);
- runs the gateway watch (**The gateway watch**);
- runs the rule for a weak WiFi link (**Moving off a weak access point**);
- starts or ends a transmit stall that was asked for (**A transmit stall on demand**).

Every fifth pass it also sends the Port A HELLO (**Port A: the link to the main board**) and prints one `alive` line. The line's fields, in the order printed:

| Fields | What they report | Built by |
| --- | --- | --- |
| `wifi` | `up` when joined to a network, `ap` on the sidekick's own access point, `down` otherwise | `app_main()` |
| `rssi`, `ch`, `ap` | The WiFi link as the driver holds it: signal in dBm, channel, and the access point's address. Each is `-` while not joined | `wifi_prov_link()` |
| `heap`, `min`, `big` | The internal heap: free bytes, the lowest since boot, and the largest block | `host_link_health()` |
| `dma` | The DMA-capable heap's free bytes and largest block | `host_link_health()` |
| `seq`, `gaps` | The event ring's sequence number and its gaps | `host_link_health()` |
| `rx_ok`, `crc` | Port A's good frames and CRC errors | `host_link_health()` |
| `tcp` | TCP slots in use, of the slots lwIP has | `net_health_str()` |
| `held` | Of those, the slots lwIP cannot take back | `net_health_str()` |
| `syn`, `est`, `cw`, `fin`, `tw` | The slots by state: half open; established; CLOSE_WAIT; FIN_WAIT, CLOSING or LAST_ACK; TIME_WAIT | `net_health_str()` |
| `bk` | The fullest listen queue, of its limit | `net_health_str()` |
| `peak` | The most slots held, and the fullest that queue has been, since boot | `net_health_str()` |
| `held` (the second one) | The longest the server's task was held, in ms, from the held check | `app_main()` |
| `wq`, `wstack` | The main-board worker: its queue's peak, and the bytes of its stack never used | `app_main()` |
| `sq`, `sstack`, `cuts` | The senders: their queue's peak, the least stack any of them never used, and the replies cut at their deadline | `app_main()` |
| `afail`, `asize`, `acaps`, `shed` | Failed allocations: their count since boot, the last one's bytes, its capability bits in hex, and the closed connections reset for their memory | `mem_watch_str()` |
| `gw`, `rejoin`, `selfrst` | The gateway watch: seconds since the gateway last answered (`-` if it never has), and the rejoins and restarts the watch asked for | `gw_probe_str()` |

**In the code**

| What | Where |
| --- | --- |
| The loop, and the `alive` line | `app_main()`, `sidekick/main/main.c` |
| Counting the TCP connections | `net_health_sample()`, `sidekick/main/net_health.c` |
| The held check | `http_worker_watch()`, `sidekick/main/http_worker.c` |
| The failed-allocation check | `mem_watch_tick()`, `sidekick/main/mem_watch.c` |
| The gateway watch | `gw_probe_tick()`, `sidekick/main/gw_probe.c` |
| Starting and ending a transmit stall | `tx_stall_tick()`, `sidekick/main/tx_stall.c` |

### Requests that wait on the main board

A request that needs the main board can wait seconds for its answer, and `httpd` must not be the task that waits. `httpd` runs every handler in turn, and between handlers it accepts one new connection a pass. Anything slow on `httpd` therefore holds every client, new connections included.

**The main board's waits are a worker's.** Every route that sends to the main board is registered to run on one worker task, `http_main_board`. `httpd` hands the request over, goes back to its other sockets, and leaves that socket alone until the worker has answered it.

The worker waits for the main board's reply for a time that depends on the request:

| Request | Longest wait |
| --- | --- |
| An action | 1 s |
| CONNECT | 3 s |
| A config read or a log read | 5 s |

A config read is sent once more halfway through its wait. With no main board linked (`host_linked` is 0), the worker looks once for a reply and then answers `no reply from host` at once. The wait could only run out, and it would hold every request queued behind it: on the bench each config read took 4 s for as long as the cable was out (2026-12-12).

**These requests run one at a time because there is one reply slot.** The main board's reply to an action is a verb, an OK and a reason, kept in one slot, and the wait matches a reply to its request by one byte. The slot is under `s_lock`, the same mutex as the event ring and the state snapshot. `porta_rx` stores the OK and the reason before the verb, and a config read's resend resets its gather buffer under that lock, so a handler that sees its verb has that reply's OK and reason.

Three cases fall outside the worker:

- **Events and state** read only what `porta_rx` holds, so they go to the senders (**A slow client holds one sender**).
- **The link test's counters** stay on `httpd`.
- **A request runs on `httpd` only when its worker was never started.** When a request cannot be handed over, because there is no memory for its copy, it is answered `503` with `{"ok":false,"why":"sidekick busy"}`. Running it on `httpd` could overlap the worker's handler, a second wait on the one reply slot.

Each worker's queue is as deep as `httpd` has sockets, so it does not fill.

**What is left:** a config read can wait its full limit for an answer, and the app's log read waits behind it. Nothing on the sidekick makes the main board answer sooner.

**In the code**

| What | Where |
| --- | --- |
| The wait for the main board's reply, and its limits | `wait_reply()`, `sidekick/main/host_link.c` |
| Registering a route on the worker | `pairing_http_register_on_worker()`, `sidekick/main/pairing_http.c` |
| Handing a request to another task | ESP-IDF's `httpd_req_async_handler_begin()`, called from `http_worker.c` |
| The reply slot's lock | `s_lock`, `host_link.c` |

### A slow client holds one sender

A reply's time includes its TCP send. A client that is slow to take a reply, as a phone in WiFi power save is, holds whichever task sends it for as long as it keeps taking a few bytes. If `httpd` sent the reply, that would be every client.

So files, events and state go to a pool of three sender tasks (`HTTP_SENDERS`) that read one queue, and `httpd` only reads requests and hands them over. Each sender builds an events or state reply in a 4 KB buffer of its own.

**Files take at most two senders at once.** A third file waits its turn, so a page that loads slowly, or several of them, always leaves one sender for the live feed. `sk_files_wait_peak` in `/api/config` is the most files that have waited at once.

A single worker for files was built and taken out on 2026-11-16. It was judged under a load with no slow client in it, so it could not show this problem.

**Measured**, beside an events read:

| Load | Result |
| --- | --- |
| One slow client (`tools/sidekick_load/slow_client.py`), replies sent by `httpd`, an events read every 0.5 s (2026-11-18) | Every read timed out for a minute, and the ring logged `SK httpd held over 30 s` |
| Three slow clients, files allowed all three senders | Events reads stalled up to 10 s |
| Three slow clients, files held to two senders | Events reads stayed under half a second |

**In the code**

| What | Where |
| --- | --- |
| The number of senders | `HTTP_SENDERS`, `sidekick/main/http_worker.h` |
| The senders that files may take | `HTTP_FILE_SENDERS`, `http_worker.h` |
| Each sender's reply buffer | `batch_own()`, `host_link.c` |

### Every reply has a send deadline

A sender must not be held for ever by one client. `httpd` sends again after every partial send, so the socket's send timeout ends a reply only when nothing moves at all, and a client that trickles holds its sender indefinitely. One function, `deadline_send()`, does every send on every connection and enforces a deadline.

**A reply is cut 20 s after its first byte** (`HTTP_SEND_DEADLINE_MS`). The cut logs `SK send cut at 20000 ms`, `sk_send_cuts` counts it, and the connection is closed. The page asks again.

**A cut reply's connection is reset, not closed.** Its client has not taken the reply in the whole deadline. After a plain close, lwIP keeps what was not acknowledged through 12 retransmissions, which is many minutes when the client is gone, with the socket long closed (**Memory that cannot be sent is let go**). The reset is a close with `SO_LINGER` at zero, which drops those bytes with the connection.

**Every later send of a cut reply fails at once.** The events and config handlers send in chunks without reading each result, and each remaining chunk would otherwise wait the socket's timeout again. Without this rule, a cut events reply held its sender four times the deadline, and three such replies are the whole pool:

| Date | Line or time |
| --- | --- |
| 2026-12-10 | `SK slow GET /api/events… 80889 ms` |
| 2026-12-12 | 80,608 ms and 80,883 ms |

**Listen's replies have a shorter deadline, 2 s.** The handler sets it before it sends, for that reply alone, because a listener has given the read up by then ([listen.md](listen.md), **The sidekick**). Listen has two routes: `POST /api/listen`, behind the pairing token, and `GET /api/listen/data`, open like the event feed. Its rings, 24 KB held only while Listen runs, are described there.

**A pushed app is unmapped only when no sender is reading it.** Files are sent straight from mapped flash, and a pushed app is written and dropped by tasks other than the senders (**The bench push**). A sender therefore counts itself in and out around a send from the push, and the unmap waits until none is reading. The send deadline bounds that wait.

**In the code**

| What | Where |
| --- | --- |
| The send that keeps the deadline | `deadline_send()`, `http_worker.c` |
| Giving each new connection that send, as the server's `open_fn` | `http_worker_session_open()`, `http_worker.c` |
| The deadline | `HTTP_SEND_DEADLINE_MS`, `http_worker.h` |
| Resetting a cut reply's connection | `cut_reply()`, `http_worker.c`; `CONFIG_LWIP_SO_LINGER`, `sidekick/sdkconfig.defaults` |
| A shorter deadline for one reply | `http_worker_reply_within()`, `http_worker.c` |
| Unmapping a pushed app | `push_unmap()`, `sidekick/main/app_serve.c` |

### The server's queue of work

`httpd` takes work from other tasks through its control socket's UDP mailbox: every request a worker or sender hands back, every connection to close, and the held check. The mailbox holds 16 entries (`CONFIG_LWIP_UDP_RECVMBOX_SIZE` in `sidekick/sdkconfig.defaults`).

IDF's default is 6, and with four tasks handing requests back during a page load, 6 filled. Work to close an idle connection was dropped, and with every session in use the server then refused a new connection.

A request handed back is never lost, because that path waits for a place. Only a close or the held check can be dropped.

**Measured** on 2026-11-18, with six pages open on the sidekick's access point:

| Mailbox | `httpd_queue_work: ctrl socket queue full` | `error accepting new connection` | Over |
| --- | --- | --- | --- |
| IDF's default | 14 times | 8 times | 24 minutes |
| As set | never | never | 58 minutes |

### Connections that are never accepted

A connection that is never accepted logs nothing at the server, so the sidekick counts its TCP connections as lwIP holds them. The count is `net_health_sample()`, run from the main loop each second.

lwIP drops a new connection's SYN, without an answer, in two cases. One is a listening socket whose queue of connections not yet accepted is full: `httpd`'s `backlog_conn` is 5. The other is when none of lwIP's 16 TCP slots (`CONFIG_LWIP_MAX_ACTIVE_TCP`) can be had. The client sees only its connect time out, and retries at 1, 3 and 7 s.

**A slot in TIME_WAIT or closing is not a full one.** When lwIP is out of slots, it takes back the oldest TIME_WAIT slot, then the oldest LAST_ACK slot, then CLOSING, then FIN_WAIT. Taking back FIN_WAIT is particular to ESP's lwIP. The sidekick sits at 16 of 16 in normal use, 13 to 15 of them in TIME_WAIT (2026-11-16, two app pages and an agent polling). So only the slots lwIP cannot take back count as **held**: half open, established, CLOSE_WAIT and bound.

When the held slots reach the limit, or a listen queue reaches its limit, the main loop writes `SK tcp full held=<n>/16 syn= est= cw= bk=<n>/<of>` into the ring, once until it drains. `/api/config` carries `sk_tcp_used`, `sk_tcp_held`, `sk_tcp_held_peak`, `sk_tcp_backlog_peak` and `sk_worker_queue_peak`, so a stall can be checked against them afterwards with no console. For the same reason, `tools/sidekick_latency.py` times each connect apart from its reply.

The reason for the count is one timeout. On 2026-11-16 a `GET /api/events` from a laptop timed out connecting after 5 s while the main board answered every log read in under 10 ms. Nothing then said whether the WiFi or the sidekick had lost the connect.

(In the code: the count and its line are in `net_health.c`; lwIP takes slots back in its `tcp_alloc()`.)

### Making room in a full server

Each server holds 10 connections (`HTTP_OPEN_SOCKETS`), and a browser keeps the ones it opened alive for minutes. To take a new connection, a full server must close one, and which one it closes decides whether a page loads.

**A full server closes only a connection that has gone quiet.** While every place is taken, the server checks every 200 ms. It closes the connection that has been quiet longest, among those quiet for at least 2 s: nothing asked on it and nothing sent. Each socket's last receive and last send are stamped by the server's receive and by our send. With no connection that quiet, the new one waits in the listen queue. A page then loads more slowly beside a busy one, rather than failing.

esp_http_server has a purge of its own (`lru_purge_enable`), and it is off, because it closes the wrong connection. It closes the one asked least recently, and that is the one a page is loading on: an open paired page, one whose browser holds the pairing token, polls on all four or five of its connections each second, so a page opening beside it has the oldest connection a second later. A connection closed that early ends in a reset, in one of two ways. A reply's last bytes may still be unacknowledged, and lwIP takes back a closing connection's slot when its slots run out (**Connections that are never accepted**). Or the browser's next request is still unread.

If the check's timer cannot be created, the server keeps the IDF purge. A full server with neither would take no new connection until a browser closed one itself.

**Not raised past 10:** the TCP slots hold closing connections too, and what 12 or 13 would cost in heap has not been read.

**Measured** on 2026-12-12 with `tools/sidekick_load/cold_load.js`, with the IDF purge on: beside two open paired pages, 10 of 10 cold loads of the app lost scripts and never started. The browser reported `ERR_CONNECTION_RESET`, `ERR_EMPTY_RESPONSE` and `ERR_CONTENT_LENGTH_MISMATCH`.

**In the code**

| What | Where |
| --- | --- |
| The connections a server holds | `HTTP_OPEN_SOCKETS`, `http_worker.h` |
| Which connection to close | `http_room_pick()`, `sidekick/main/http_room.c` |
| The check, on the server's task | `make_room()`, `http_worker.c` |
| How often it runs, and how quiet a connection must be | `HTTP_ROOM_TICK_MS`, `http_worker.h`; `HTTP_ROOM_IDLE_MS`, `sidekick/main/http_room.h` |
| Keeping the IDF purge when the timer cannot be had | `http_worker_room_ready()`, `http_worker.c` |

### What a connection may have unacknowledged

lwIP keeps a reply's bytes until the client acknowledges them, and it keeps a closed connection's too. The worst case is therefore every TCP slot holding a full send buffer, and the send buffer is sized so that this worst case fits the heap.

The send buffer is 2,880 bytes (`CONFIG_LWIP_TCP_SND_BUF_DEFAULT` in `sidekick/sdkconfig.defaults`), which makes the worst case 46 KB. At IDF's default of 5,760 bytes it is 92 KB, more than the sidekick had free, about 87 KB.

The cost is half the bytes in flight to one client. The app's polls pile up no requests to fill those slots ([webapp_operate.md](webapp_operate.md), **The live polls**).

**Measured** (2026-11-18):

| What | Result |
| --- | --- |
| Overnight at IDF's default, through a WiFi stall | The free heap fell to 392 bytes with all 16 slots in use, and events reads stalled up to 13.7 s. The ring held `SK heap low 660 free 16200 big 1664 tcp 16/12` |
| A page reload's median on the bench's WiFi | 343 ms at IDF's default, 472 ms as set |

### Memory that cannot be sent is let go

The send buffer's limit is on each connection, not on their sum, and the sum can still exceed the heap. Two mechanisms give back memory held for replies that are not leaving. The second, the failed-allocation check, is `mem_watch_tick()`.

**What a connection costs.** A connection with a reply in flight costs about 6.6 KB: the free heap went from 80,312 to 73,708 bytes for one (2026-12-10). That is the bytes lwIP holds, the WiFi driver's copy of each frame it has queued, and the request's copy. Ten of those, with the closed connections still holding bytes, are more than the heap. While frames leave, the memory drains in milliseconds. When frames do not leave, it only grows, and a heap that fills stops more from leaving.

**The incident this was built for** (2026-12-12, times in UTC):

1. At 22:11:39 replies stop. Eight seconds earlier the heap was at rest: 81,620 bytes free and one TCP slot in use. This is how the transmit wedge begins.
2. For an hour, probes and pages retrying take the rest of the heap.
3. At 23:04 the console reads `heap=7764 min=420 big=1536 tcp=15/16 est=8 fin=7`, and it stays there.
4. At 23:06:12 lwIP gives up on one closed connection and 1,616 bytes come back. A new connection completes its handshake 4 s later, and its reply takes those bytes and sticks. So the stall was not a full stop.
5. At 23:07 it clears by itself.

**What gives the memory back.** First, a reply cut at its deadline is reset (**Every reply has a send deadline**). Second, while allocations fail, the closed connections that still hold bytes and have retransmitted are reset. No socket holds these, and lwIP takes them back only when its slots run out, not its memory. The check runs once a second from the main loop, and the resets happen on lwIP's thread.

Two kinds of connection are left alone. One whose last bytes are on their way to a client that answers has not retransmitted, so a page load is not cut short. An open connection is left to its deadline.

**A failed allocation is counted, not inferred.** ESP-IDF calls a hook for every allocation that fails, the WiFi driver's included. The hook gets the size and the capabilities asked for, but not who asked. Failures within 10 s of each other are one episode, and the first of an episode writes this into the ring:

`SK no mem <n> last <bytes> caps <hex> dma <free>/<largest> shed <n>`

`/api/config` carries the counts, with the DMA-capable heap's two keys beside them (**What the sidekick answers for itself**):

| Key | Meaning |
| --- | --- |
| `sk_alloc_fails` | Failed allocations |
| `sk_alloc_fail_size`, `sk_alloc_fail_caps` | The last one's size and capabilities |
| `sk_tcp_shed` | Connections reset for their memory |

**`heap` overstates what a frame can use.** The internal heap includes 8 KB of RTC memory that is not DMA-capable (ESP-IDF's `memory_layout.c`). The 7.7 KB that was free through the incident above was about that size. This is why the `alive` line's `dma` field and the two `sk_heap_dma_*` keys report the DMA-capable heap beside it.

Three other remedies were considered and not built:

- **Restarting on a failed allocation** (`CONFIG_HEAP_ABORT_WHEN_ALLOCATION_FAILS`): lwIP and the busy reply survive the failures that a burst of page loads causes.
- **lwIP's statistics** (`CONFIG_LWIP_STATS`): they count nothing by connection.
- **Resetting an open connection before its deadline:** that would close a socket a sender may be writing to.

**In the code**

| What | Where |
| --- | --- |
| The hook that counts a failure | ESP-IDF's `heap_caps_register_failed_alloc_callback()`, registered in `mem_watch.c` |
| The `SK no mem` line, and the episode | `mem_watch_tick()`, `mem_watch.c`; `MEM_RELIEF_QUIET_SAMPLES`, `sidekick/main/mem_relief.h` |
| Which connections to reset; host-tested | `mem_relief_sheds()`, `sidekick/main/mem_relief.c` |
| Resetting them, on lwIP's thread | `net_health_shed()`, `net_health.c` |

### Transmit buffers are set aside

The WiFi driver's transmit buffers are allocated once, at start, and not taken from the heap a frame at a time. By IDF's default the driver allocates a buffer for each frame as it is sent, from the DMA-capable heap. A full heap then stops every full-size frame, the replies that filled the heap cannot drain, and the shortage holds itself up.

Eight buffers are allocated at start instead (`CONFIG_ESP_WIFI_STATIC_TX_BUFFER` and `CONFIG_ESP_WIFI_STATIC_TX_BUFFER_NUM` in `sidekick/sdkconfig.defaults`), so what is queued can always leave.

**What it costs:** 13.9 KB of free heap at rest, which went from 83.0 KB to 69.1 KB. The buffers are held for good, first reckoned at 1.6 KB each, from a heap whose lows in use were already 20 to 35 KB. The setting therefore waited for a bench run with the failed-allocation counters to say whether reserving them helps. Because the heap at rest is lower by that much, **A heap low says what came with it** reads lower than figures taken before this setting.

**It does not make a full heap harmless.** The buffers remove one way a full heap stops the sidekick sending, and the receive side can still starve. In the third run below, the hold took the DMA-capable heap, and that day ordinary traffic had also taken the 8 KB beside it. A received frame and a reply's memory come from that 8 KB, and it had stayed free the day before. The heap and the reads came back when the hold ended. A shortage that lasts is the gateway watch's to end (**The gateway watch**).

**Measured: the heap held down.** Each run held the DMA-capable heap down to 1 KB for 60 s with no frame dropped (`tx_stall.py <sidekick> 60 1514 1024`, described in **A transmit stall on demand**). The 2026-12-12 runs were one each, on the same build but for this setting, beside two paired pages and an events read every 0.5 s.

| Run | Events reads answered | Pings answered | Failed allocations |
| --- | --- | --- | --- |
| Per-frame buffers, 2026-12-12 | 1 of 5 | 49 of about 114 | 418, each of 1,630 bytes (`caps 80c`, a transmit buffer) |
| Eight static buffers, 2026-12-12 | 105 of 105 | all | 1 |
| Eight static buffers, 2026-12-13 | 74 of 80 | 42 of 95 | 471, of 1,700 bytes (`caps 1800`, not a transmit buffer), with the free heap at 148 bytes |

Sixteen buffers cost 27.7 KB and answered no more than eight. The setting costs no speed: a page reload's median was 194 ms with per-frame buffers and 177 ms with eight.

**Measured: overnight,** on 2026-12-13, for 5.5 h with eight buffers. The load was that of **Overnight** in the [load tools' README](../../tools/sidekick_load/README.md).

| What | Result |
| --- | --- |
| Page reloads | none of 132 failed |
| Probe reads | 5 of about 9,430 failed |
| The one heap low | The free heap fell from 65 KB to 2,384 bytes within 2 s of a page load, nine allocations of 1,700 bytes failed (`caps 1800`), and it was back at 63 KB within 5 s |

That soak ended when the access point restarted, not at a fault.

### What the WiFi driver may hold of what it hears is capped

The WiFi driver copies each frame the radio receives into a buffer taken from the heap, up to 1,700 bytes, and holds it until lwIP has looked at it. The number of frames it may hold at once is capped at six (`CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM` in `sidekick/sdkconfig.defaults`), which is 10 KB at most.

IDF's default lets the driver hold 32 at once. That is 54 KB, most of what the sidekick has free. A frame sent to every station is copied like any other before lwIP drops it, whether it is a broadcast or multicast to a group the sidekick never joined. So any device on the network could take most of the heap, and beside a page load all of it. This is what the nine failed allocations of 1,700 bytes on 2026-12-13 were (**Transmit buffers are set aside**).

The fixed buffers that the radio itself fills go from ten to six with the cap (`CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM`). Six is the fewest IDF's guidance allows beside a block-acknowledgement window of six (`CONFIG_ESP_WIFI_RX_BA_WIN`). That leaves 6 KB more free at rest.

**What it costs:** a burst longer than six frames loses the rest, which TCP sends again. A firmware install, the most the sidekick ever receives, took 41 to 43 s with either setting.

**What it does not bound:** what open connections hold of replies that cannot leave (**Memory that cannot be sent is let go**). A burst of 100 or of 200 such packets fills the 2.4 GHz channel for one or two seconds. With the cap in place and ten connections open, three bursts of each size in a row took the lowest free heap to 2,140 bytes, though no allocation failed.

Such bursts are probably also the stall at the same second of each minute (**Not ours**): the bench's router sends 22 multicast packets on one second of every minute.

**Measured** (2026-12-23) on a bench build that also kept 24 KB of the heap for a stream of audio to a page, so with 37 KB free. The bursts came from `tools/sidekick_load/rx_burst.py`, a workstation on the same network sending multicast packets of 1,400 bytes.

| Test | IDF's default of 32 | Capped at six |
| --- | --- | --- |
| The audio stream alone | About once in 40 minutes the lowest free heap fell in under a second, to 3,296 and to 1,216 bytes, with allocations of 1,700 bytes failing (`caps 1800`) | 40 minutes bottomed at 22,328 bytes, with no allocation failed |
| A burst of 40 packets | The lowest fell from 8,772 to 1,588 bytes, and two allocations of 1,700 bytes failed | Nothing moved, three bursts in a row |

On a build that noted which task asked for a failed allocation, the 40-packet burst named the WiFi driver's task.

### A heap low says what came with it

A low heap is recorded together with the state of the network at that moment, so that a low on a real station can be matched to a cause. Each time the lowest free internal heap since boot falls a further 4 KB below 48 KB, the main loop writes this into the ring:

`SK heap low <min> free <n> big <largest> tcp <used>/<held> wq <n>`

The line exists because the lowest free heap fell to 26 KB and then to 6.4 KB on 2026-11-16, each time beside a network stall, and the cause is not known.

**The low varies widely from run to run.** The same image under the same scripted load bottomed out at 46,664 bytes and at 23,344 bytes, so one run says nothing about a build. The line is what tells a real station's lows apart.

A floor below which requests are not handed over was considered and not built. Run on `httpd`, those requests would race the workers. Answered busy, a page could fail to load where it was only slow.

(In the code: `heap_low_check()`, with `HEAP_LOW_FROM` and `HEAP_LOW_STEP`, in `sidekick/main/main.c`.)

### What each stall logs

Each stall says which kind it was. Any request or Port A wait slower than 500 ms (`HOST_LINK_SLOW_MS`) leaves a line, and so does the loss of the WiFi link.

| Line | Written by | When |
| --- | --- | --- |
| `SK slow <method> <uri> <ms> ms <client>` | sidekick, into the ring | A request took longer than the threshold, from when `httpd` took it to its answer. On a worker, that time includes its wait in the queue |
| `SK wait 0x<verb> <ms> ms` | sidekick, into the ring | A wait for the main board's reply took that long. The line ends ` no ACK` when the main board never answered |
| `frame 0x<type> waited <ms> ms for the main loop` | main board, on its console | A control frame sat in the main board's 8-deep queue longer than 250 ms |
| `control queue full: <n> frames dropped since boot` | main board, on its console | A control frame was dropped. This is a sidekick's `no ACK` |
| `SK wifi lost: <reason> (<code>)` | sidekick, into the ring | The WiFi link was lost |
| `SK wifi back after <ms> ms` | sidekick, into the ring | The link returned |

**In the code**

| What | Where |
| --- | --- |
| The threshold | `HOST_LINK_SLOW_MS`, `sidekick/main/host_link.h` |
| The `SK slow` line | `http_worker_note_slow()`, `http_worker.c` |
| The `SK wait` line | `wait_reply()`, `host_link.c` |
| The main board's two lines | `porta_tick()`, `components/porta/porta.cpp` |

### The held check

When `httpd` itself is held, the held check, `http_worker_watch()`, says by what. It is needed because `SK slow` times only a handler, so time that `httpd` spends anywhere else goes unseen. That can be `httpd`'s loop, or reading a request that has not all arrived, which waits up to 5 s (`recv_wait_timeout`). On 2026-11-16, events reads took 1.1 to 1.5 s with a clean network and no `SK slow` line.

Once a second the main loop queues a no-op on `httpd`, which runs it at the top of its next pass. A no-op that lands later than the slow-request threshold writes:

`SK httpd held <ms> ms: <n> req <ms> ms, top <method> <uri>`

The line gives the requests `httpd` ran itself since the last check, their total time, and the longest of them. When their time is well short of the hold, `httpd` was held outside any handler. `sk_httpd_held_peak_ms` in `/api/config` is the longest hold since boot.

On 2026-11-16 the check named an events reply to a phone on WiFi: `SK httpd held 1198 ms: 17 req 2111 ms, top GET /api/events`, beside `SK slow GET /api/events?since=2885 1148 ms`.

(In the code: the no-op is queued with ESP-IDF's `httpd_queue_work()`, from `http_worker.c`.)

### The gateway watch

A sidekick that cannot send notices, and restarts as the last resort. In the transmit wedge the sidekick reads `wifi=up` with a good signal, so nothing it already knows can tell it that its replies are not leaving. It therefore asks: while joined to a network, it sends an ICMP echo to the gateway, the router address its network gives it, at a fixed interval. The echo is sent and heard on lwIP's thread through a raw connection, with no socket and no task. One pure function, `net_watch_step()`, decides what to do with the answers, and `host_test_net_watch` tests it on the host.

The watch's rules and their thresholds:

| Rule | Threshold | Constant |
| --- | --- | --- |
| The gateway is probed | every 5 s | `PROBE_EVERY_S` |
| No answer for this long: leave the access point and join again | 30 s | `NET_WATCH_REJOIN_S` |
| Still no answer this long after that rejoin: restart | 30 s | `NET_WATCH_RESTART_S` |
| The most recent probes are judged together | the last 12, a minute of them | `NET_WATCH_WINDOW` |
| This few answered among them: rejoin | 2 or fewer | `NET_WATCH_FEW` |
| Either verdict again this soon after a rejoin: restart at once | 5 minutes | `NET_WATCH_AGAIN_S` |
| That restart applies only once the sidekick has been up this long | half an hour | `NET_WATCH_SETTLE_S` |

**Quiet, it rejoins, and still quiet, it restarts.** The rejoin takes the same path as any lost link and logs `SK gateway quiet 30 s: rejoining`. After a restart, the next start writes `SK restarted itself: gateway quiet, <n> since power on` into the ring, from a mark kept in RTC memory. A restart takes the web app away for some seconds and nothing else: the main board, the radio and a QSO under way carry on.

**A few answers are not a working link.** The fault is seldom a full stop. On 2026-12-13, caught on the bench, the watch would have seen one probe in eight answered for 25 minutes, and each answer would have started the quiet count again. So the recent probes are judged as a group as well, and too few answers logs `SK gateway answers 2 or fewer of 12: rejoining`. For comparison, a link that loses one frame in three answers 8 of the 12, and one that loses three in four answers 3.

**A rejoin that did not cure it is followed by a restart.** The uptime condition on that rule is there so that a link that is merely very bad cannot restart the sidekick every few minutes. Before the sidekick has been up that long, it waits the interval out instead, and the fault has never come that soon after a start.

**What keeps the watch from doing harm:**

- A gateway that has never answered is never acted on, because some gateways do not answer a ping. A restart that did not bring an answer therefore cannot lead to another.
- Nothing is done during a firmware update or its trial, which a restart would cut or roll back.
- Nothing is done on the sidekick's own access point.
- A link that is down is left to the join's retries, which end on the sidekick's access point (**The access point**).

The restart comes as soon as it does because those retries take 46 s. A rejoin that the watch asked for must not be what puts a station on its own access point.

**What it costs:** a network whose gateway stops answering for a minute while its access point stays up restarts the sidekick once. A mesh node does this while its router restarts. The sidekick then waits for the gateway to answer before it is watched again.

**A full heap is the same to it.** With no memory for the echo or its frame, nothing is answered, so a shortage that outlasts a minute ends the same way.

**Unproven against the real fault.** Whether a rejoin clears the transmit wedge is not known, which is why the restart follows.

**Measured:** a day's soak with the watch in gave it nothing to act on (2026-12-13 to 12-14, sidekick `e4d0c88`, 24 h up and 145 QSOs). There was no rejoin and no restart. Of 86,715 pings from a laptop, 0.96% went unanswered, in runs of 12 s or less except one of 37 s. Through that one the sidekick's probe of the gateway went on answering (`gw=4`). The loss was therefore not between the sidekick and its gateway, and the watch rightly did nothing.

**In the code**

| What | Where |
| --- | --- |
| Sending the echo and hearing its answer, on lwIP's thread | `send_on_lwip()`, `on_icmp()`, `gw_probe.c` |
| The decision | `net_watch_step()`, `sidekick/main/net_watch.c` |
| The thresholds | `NET_WATCH_*`, `sidekick/main/net_watch.h`; `PROBE_EVERY_S`, `gw_probe.c` |
| The mark in RTC memory | `s_mark`, `gw_probe.c` |
| Leaving the access point and joining again | `wifi_prov_rejoin()`, `sidekick/main/wifi_prov.c` |
| The host test | `host_test_net_watch`, built by `host_mock/Makefile` |

### Telling a weak link from a stuck driver

A slow sidekick says whether its link is weak. The signal, the channel and the access point are in the `alive` line and in `/api/config` because a weak link and a stuck driver look the same from outside. On 2026-12-09 replies stopped leaving while the sidekick read `wifi=up` with its heap and TCP slots healthy, and nothing said how strong the link was (the transmit wedge, row [pfw2](../ROADMAP.md#pfw2)).

`tools/sidekick_soak.py` watches for the fault over hours from a workstation. Each minute it writes a burst of pings and one config read into a CSV. A minute counts as wedged when both of these hold:

- under half the pings answer, or the read fails, is cut off or takes over 5 s;
- the router answered a ping in that minute.

The router's ping is a control, and it shows the workstation's path to the router, not the sidekick's band. On 2026-12-11 it stayed clean from a laptop on 6 GHz while the sidekick's 2.4 GHz link dropped a ping or two in most minutes. That link was down 10 dB after its access point was moved. So read `sk_rssi` beside the control.

The fault holds for minutes on end, four of them on 2026-12-10, and a marginal link trips single minutes. The watcher's summary therefore gives the longest run of wedged samples beside their count.

### Not ours

One stall is not the sidekick's: a second's stall once a minute. From a laptop on WiFi, pings to the sidekick slowed to 0.3 to 1 s at the same second past each minute, while pings to the router stayed under 300 ms (2026-11-16). The stall kept to wall time across three sidekick restarts.

The sidekick's timers count from its boot, and the main board logs nothing at that second. So the cause is the access point or the sidekick's 2.4 GHz link, as with multicast (**The name `micro-ft8.local`**). A probable cause is given in **What the WiFi driver may hold of what it hears is capped**.

### A transmit stall on demand

A transmit stall can be asked for. The transmit wedge comes by itself too rarely for anything that handles it to be tested, so one route, served by `tx_stall.c`, makes a stall on the bench:

`POST /api/debug/tx-stall?s=<seconds>[&over=<bytes>][&leave=<bytes>]`

| Parameter | Meaning |
| --- | --- |
| `s` | The stall's length, 1 to 300 s |
| `over` | Only frames longer than this many bytes are dropped |
| `leave` | The heap is also run down until this many bytes of it are free |

**How it stalls.** A second or two after the route's reply, the network interface's output function is swapped for one that drops the frame and tells lwIP it went. Every IP packet and ARP frame leaves through that function, `linkoutput`. After the stall's length the interface's function is put back.

**With `over`, the stall is the fault as a low heap makes it.** With no block left for a full frame's transmit buffer, handshakes and acknowledgements still leave and data does not. Connections go on opening, and each keeps a reply it cannot send. A total stall piles nothing up, because no new connection can finish its handshake.

**With `leave`, the heap is run out as well.** For the stall's length, the internal DMA-capable heap, which a per-frame transmit buffer comes from, is taken in 512-byte blocks until only that many bytes are free. It is topped up each second as others free theirs. With `over=1514` no frame is dropped, so the shortage is the whole fault. The memory is given back when the stall ends.

**A stall says that it is one,** in the ring and on the console, so a bench log cannot pass one off as the real fault:

| Line | When |
| --- | --- |
| `SK tx stall <n> s`, with `, frames over <n> B` when `over` is given | The stall starts |
| `SK heap held: <n> B taken, <n> B left` | The heap is held, with `leave` |
| `SK tx stall ended, <n> frames dropped` | The stall ends |
| `SK tx stall ended, <n> dropped, <n> B given back` | The stall ends, with `leave` |

**The route is in every build,** because a bench test runs the image a station runs. The pairing token is its guard. All it can do is take the web app away for the longest stall's length: the main board, the radio and a QSO under way carry on. Only a restart ends a stall sooner, because a request to end it could not open its connection.

**What it does not model.** The WiFi driver's own frames, such as keepalives and a key exchange, still leave, so the access point does not drop the sidekick as it did on 2026-12-12. The driver also queues nothing, so the memory its queue held that day is not held.

`tools/sidekick_load/tx_stall.py` asks for a stall ([README](../../tools/sidekick_load/README.md), **A transmit stall on demand**).

**Measured** (2026-12-12), each stall 120 s, beside two paired pages and an events read every 0.2 s:

| Stall | Free heap |
| --- | --- |
| Total | From 69 KB to 42 KB |
| `over=200` | A steady 25 to 31 KB, with all 16 TCP slots in use and a median 7 of them closed and still holding a reply, twice running |

Neither ran the heap out, and the heap was back at rest within 90 s of the stall's end. For comparison, the real wedge's console that day read `tcp=15/16 est=8 fin=7`.

### Placing tasks on cores

No task of ours is placed on a core, as the opening of **Tasks and cores** says.

**Not yet built: row [wgjx](../roadmap/ideas.md#wgjx)** — placing tasks on cores, and only where a measurement of each task's CPU share and core shows them contending.
