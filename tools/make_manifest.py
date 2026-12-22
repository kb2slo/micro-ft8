#!/usr/bin/env python3
"""Write a channel's download manifest (docs/RELEASE_PROCESS.md, Public Cloudflare mirror).

  python3 tools/make_manifest.py --commit <40-hex> --version b1322+<7-hex> --date YYYYMMDD \\
      --out dist/manifest.json \\
      --asset poe_p4=dist/<dated>.bin --ota poe_p4=dist/<dated-ota>.bin \\
      --asset sidekick=dist/<dated>.bin --ota sidekick=dist/<dated-ota>.bin \\
      --asset source=dist/<dated>.tar.gz --asset getting_started=dist/<dated>.pdf \\
      --asset getting_started_hl2=dist/<dated>.pdf

One file per channel, each written by one CI job: /download/manifest.json
for dev, /download/manifest-stable.json for stable. `--version` is the
version this build was told to report (tools/build_version.py), and names
the channel; the fixed names end in it (microft8-poe-p4-dev.bin,
microft8-poe-p4-stable.bin). A stable manifest also records its commit's
build number, counted here, which orders the two channels' builds, and the
release notes (docs/releases/<x.y.z>.md) of this release and every one
before it, newest first, each with the day it was released, which the web
app shows before an update and lists under Release notes. A stable
manifest is refused when its own release has no note.

Each asset's SHA-256 is computed here, from the file that is uploaded. An
`ota` entry describes a board's app image, the one an over-the-air update
writes: its size, hash, the version string built into it, and the Port A
protocol version this tree speaks.

It refuses to write a manifest for a version that is not a channel's build
of the commit, or for an OTA image a board would refuse or could not hold:
not an app image, built for another board, reporting another version (a
board checks the image's own version against the one it was told to
expect), or larger than the sidekick's staging slot. CI runs it before
anything is published, so a bad image publishes nothing.

Python's standard library only.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_version  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROTO_HEADER = os.path.join(ROOT, "components", "porta_proto", "include", "porta_proto.h")
NOTES_DIR = os.path.join(ROOT, "docs", "releases")

# kind -> (fixed name's stem, extension, extra fields). The fixed names, the
# stem and then the channel, are the R2 keys the site and the printed sheet
# link to; they never change.
ASSETS = {
    "poe_p4": ("microft8-poe-p4", ".bin", {"chip": "esp32p4", "flash_offset": "0x0"}),
    "sidekick": ("microft8-sidekick", ".bin", {"chip": "esp32s3", "flash_offset": "0x0"}),
    "source": ("microft8-source", ".tar.gz", {}),
    "getting_started": ("microft8-getting-started", ".pdf", {}),
    "getting_started_hl2": ("microft8-getting-started-hl2", ".pdf", {}),
}
# board -> the project name its app image carries (project() in its CMakeLists.txt).
OTA_PROJECT = {"poe_p4": "poe_p4", "sidekick": "sidekick"}

# Every image is staged in the sidekick's spare OTA slot before it goes
# anywhere, a main board's included, so that slot bounds them all
# (sidekick/partitions.csv: ota_0 and ota_1 are 0x3F0000 each). A sidekick
# still on the table before it, with 0x300000 slots, refuses a larger image
# with `size` and is flashed over USB.
OTA_MAX_BYTES = 0x3F0000

# An ESP-IDF app image: a 24-byte image header whose first byte is 0xE9, an
# 8-byte segment header, then esp_app_desc_t (esp_app_desc.h).
IMAGE_MAGIC = 0xE9
APP_DESC_OFFSET = 32
APP_DESC_MAGIC = 0xABCD5432
APP_DESC_VERSION = APP_DESC_OFFSET + 16  # char version[32]
APP_DESC_PROJECT = APP_DESC_OFFSET + 48  # char project_name[32]


class ManifestError(Exception):
    pass


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 16), b""):
            h.update(block)
    return h.hexdigest()


def stable_name(kind, channel, ota=False):
    stem, ext, _ = ASSETS[kind]
    return f"{stem}-{channel}" + ("-ota" if ota else "") + ext


def proto_version(header_path=PROTO_HEADER):
    with open(header_path, encoding="utf-8") as f:
        m = re.search(r"^#define\s+PORTA_PROTO_VERSION\s+(\d+)u?\s*$", f.read(), re.M)
    if not m:
        raise ManifestError(f"no PORTA_PROTO_VERSION in {header_path}")
    return int(m.group(1))


def _cstr(buf, offset):
    return buf[offset:offset + 32].split(b"\0", 1)[0].decode("ascii", "replace")


def app_image_info(path):
    """(version, project name) from an app image's esp_app_desc_t."""
    with open(path, "rb") as f:
        head = f.read(APP_DESC_OFFSET + 256)
    if len(head) < APP_DESC_OFFSET + 256 or head[0] != IMAGE_MAGIC:
        raise ManifestError(f"{path}: not an ESP-IDF app image (a merged 0x0 image starts with the bootloader)")
    if struct.unpack_from("<I", head, APP_DESC_OFFSET)[0] != APP_DESC_MAGIC:
        raise ManifestError(f"{path}: no app description where an app image has one")
    return _cstr(head, APP_DESC_VERSION), _cstr(head, APP_DESC_PROJECT)


def ota_entry(board, path, channel, expected, proto):
    version, project = app_image_info(path)
    if project != OTA_PROJECT[board]:
        raise ManifestError(f"{path}: built as '{project}', not {board}'s '{OTA_PROJECT[board]}'")
    if version != expected:
        raise ManifestError(f"{path}: reports version '{version}', but this release is '{expected}'")
    size = os.path.getsize(path)
    if size > OTA_MAX_BYTES:
        raise ManifestError(f"{path}: {size} bytes will not fit the sidekick's {OTA_MAX_BYTES}-byte staging slot")
    return {
        "stable": stable_name(board, channel, ota=True),
        "filename": os.path.basename(path),
        "size": size,
        "sha256": sha256_of(path),
        "version": version,
        "proto": proto,
    }


# A release note (docs/RELEASE_PROCESS.md, Release notes): "# <x.y.z>", then any of three headings, each
# with one-line bullets, written for an operator. Anything else is refused, so every note the app is
# handed can be shown as it is.
NOTE_HEADINGS = {"## New": "new", "## Changed": "changed", "## Removed": "removed"}
NOTE_LINE_MAX = 200
SEMVER = re.compile(r"(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)")


def parse_note(text, label):
    """A release note as {version, new, changed, removed}, or ManifestError naming what is wrong."""
    lines = [l.rstrip() for l in text.splitlines()]
    lines = [l for l in lines if l.strip()]
    if not lines or lines[0] != f"# {label}":
        raise ManifestError(f"release note for {label} must start with '# {label}'")
    note = {"version": label, "new": [], "changed": [], "removed": []}
    under = None
    for l in lines[1:]:
        if l in NOTE_HEADINGS:
            under = NOTE_HEADINGS[l]
            if note[under]:
                raise ManifestError(f"release note for {label}: '{l}' twice")
        elif l.startswith("- ") and under:
            line = l[2:].strip()
            if not line or len(line) > NOTE_LINE_MAX:
                raise ManifestError(f"release note for {label}: a line must be 1 to {NOTE_LINE_MAX} characters: {l!r}")
            note[under].append(line)
        else:
            raise ManifestError(f"release note for {label}: not a heading ({', '.join(NOTE_HEADINGS)}) or a '- ' line under one: {l!r}")
    if not (note["new"] or note["changed"] or note["removed"]):
        raise ManifestError(f"release note for {label} says nothing")
    return note


def load_note(label, notes_dir=NOTES_DIR):
    """The note for release `label`, read from notes_dir; ManifestError when it is missing or malformed."""
    path = os.path.join(notes_dir, f"{label}.md")
    if not os.path.isfile(path):
        raise ManifestError(f"release {label} has no note: write {os.path.relpath(path, ROOT)} (docs/RELEASE_PROCESS.md, Release notes)")
    with open(path, encoding="utf-8") as f:
        return parse_note(f.read(), label)


def _semver(label):
    return tuple(int(x) for x in SEMVER.fullmatch(label).groups())


def release_day(label):
    """The day release `label` was cut, YYYYMMDD in UTC: its tag's commit's date, as a manifest's own
    `date` is its commit's. None when this clone has no such tag."""
    try:
        r = subprocess.run(
            ["git", "-C", ROOT, "show", "-s", "--format=%cd", "--date=format-local:%Y%m%d", f"v{label}^{{commit}}"],
            capture_output=True, text=True, env=dict(os.environ, TZ="UTC"), check=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    day = r.stdout.strip()
    return day if re.fullmatch(r"\d{8}", day) else None


def _dated(note, day):
    """The note with `date` after its version, when the day is known."""
    if not day:
        return note
    return {"version": note["version"], "date": day, **{k: v for k, v in note.items() if k != "version"}}


def release_notes(label, notes_dir=NOTES_DIR, day=None, day_of=release_day):
    """This release's note and every earlier release's there is one for, newest first.

    Each carries `date`, the day it was released: `day` for this one, which is being cut and has no
    tag in a clone yet, and its tag's for an earlier one (`day_of`). An earlier release whose tag
    is not found goes without, which no reader needs."""
    out = [_dated(load_note(label, notes_dir), day)]
    for name in os.listdir(notes_dir) if os.path.isdir(notes_dir) else []:
        other = name[:-3] if name.endswith(".md") else ""
        if SEMVER.fullmatch(other) and _semver(other) < _semver(label):
            out.append(_dated(load_note(other, notes_dir), day_of(other)))
    return sorted(out, key=lambda n: _semver(n["version"]), reverse=True)


def build(commit, version, date, assets, otas, proto, generated_at, count=None, notes_dir=NOTES_DIR, day_of=release_day):
    """The manifest as a dict. `assets` and `otas` map a kind to a file path.

    `count` is the number of commits up to and including `commit`: a stable manifest's build
    number. A dev version carries its own."""
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ManifestError(f"--commit wants a full 40-hex SHA, not '{commit}'")
    short = commit[:7]
    info = build_version.parse(version)
    if not info:
        raise ManifestError(f"--version wants a channel's version, b<number>+<sha> or <x.y.z>+<sha>, not '{version}'")
    if info["sha"] != short:
        raise ManifestError(f"--version '{version}' is not a build of commit {short}")
    channel = info["channel"]
    number = info["build"] if channel == "dev" else count
    if not isinstance(number, int) or number < 1:
        raise ManifestError(f"no build number for {version}")
    for kind in list(assets) + list(otas):
        if kind not in ASSETS:
            raise ManifestError(f"unknown asset kind '{kind}'")
    for board in otas:
        if board not in OTA_PROJECT:
            raise ManifestError(f"'{board}' has no OTA image")
        if board not in assets:
            raise ManifestError(f"--ota {board} without --asset {board}")
    out = {}
    for kind, path in assets.items():
        entry = {"stable": stable_name(kind, channel), "filename": os.path.basename(path), "sha256": sha256_of(path)}
        entry.update(ASSETS[kind][2])
        if kind in otas:
            entry["ota"] = ota_entry(kind, otas[kind], channel, version, proto)
        out[kind] = entry
    manifest = {
        "channel": channel, "commit": commit, "short": short, "version": version, "build": number,
        "date": date, "generated_at": generated_at, "assets": out,
    }
    if channel == "stable":
        manifest["notes"] = release_notes(info["label"], notes_dir, date, day_of)
    return manifest


def _pairs(values, flag):
    out = {}
    for v in values or []:
        kind, sep, path = v.partition("=")
        if not sep or not path:
            raise ManifestError(f"{flag} wants kind=path, not '{v}'")
        if kind in out:
            raise ManifestError(f"{flag} {kind} given twice")
        out[kind] = path
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("--commit", required=True)
    ap.add_argument("--version", required=True, help="what the build reports, from tools/build_version.py")
    ap.add_argument("--date", required=True, help="the commit's date, YYYYMMDD, UTC")
    ap.add_argument("--asset", action="append", metavar="KIND=PATH")
    ap.add_argument("--ota", action="append", metavar="BOARD=PATH")
    ap.add_argument("--out", required=True)
    args = ap.parse_args(argv)
    try:
        # A dev version carries its number; a stable build's is counted, which needs all of main's history.
        info = build_version.parse(args.version)
        count = build_version.commit_count(args.commit) if info and info["channel"] == "stable" else None
        manifest = build(
            args.commit, args.version, args.date, _pairs(args.asset, "--asset"), _pairs(args.ota, "--ota"), proto_version(),
            datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"), count,
        )
    except (ManifestError, build_version.VersionError, OSError, ValueError) as e:
        print(f"make_manifest: {e}", file=sys.stderr)
        return 1
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
