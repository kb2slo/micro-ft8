#!/usr/bin/env python3
"""Host test for tools/make_manifest.py, on synthetic images: no build needed.

  python3 tools/test_make_manifest.py
"""
import hashlib
import json
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_manifest as mm  # noqa: E402

COMMIT = "c6374c9" + "0" * 33
VERSION = "b1322+c6374c9"
STAMP = "2026-11-10T00:00:00Z"


def app_image(version, project, size=4096):
    """The start of an ESP-IDF app image: image header, segment header, esp_app_desc_t."""
    b = bytearray(size)
    b[0] = 0xE9
    struct.pack_into("<I", b, 32, 0xABCD5432)
    b[48:48 + len(version)] = version.encode()
    b[80:80 + len(project)] = project.encode()
    return bytes(b)


class ManifestTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        # Release notes, as docs/releases/ holds them: one for the release the stable cases build.
        self.notes = os.path.join(self.tmp.name, "releases")
        os.mkdir(self.notes)
        self.note("0.1.0", "# 0.1.0\n\n## New\n- The first beta.\n")

    def note(self, label, text):
        with open(os.path.join(self.notes, label + ".md"), "w", encoding="utf-8") as f:
            f.write(text)

    def put(self, name, data):
        path = os.path.join(self.tmp.name, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def build(self, assets, otas, commit=COMMIT, version=VERSION, count=None):
        # The days earlier releases were cut, in place of this clone's tags.
        return mm.build(commit, version, "20261110", assets, otas, 14, STAMP, count, self.notes,
                        {"0.1.0": "20261001"}.get)

    def test_full_manifest(self):
        p4_ota = app_image(VERSION, "poe_p4", 5000)
        sk_ota = app_image(VERSION, "sidekick", 6000)
        m = self.build(
            {
                "poe_p4": self.put("20261110-microft8-poe-p4-c6374c9.bin", b"merged p4"),
                "sidekick": self.put("20261110-microft8-sidekick-c6374c9.bin", b"merged sk"),
                "source": self.put("20261110-microft8-source-c6374c9.tar.gz", b"src"),
                "getting_started": self.put("20261110-microft8-getting-started-c6374c9.pdf", b"pdf"),
                "getting_started_hl2": self.put("20261110-microft8-getting-started-hl2-c6374c9.pdf", b"hl2 pdf"),
            },
            {
                "poe_p4": self.put("20261110-microft8-poe-p4-ota-c6374c9.bin", p4_ota),
                "sidekick": self.put("20261110-microft8-sidekick-ota-c6374c9.bin", sk_ota),
            },
        )
        self.assertEqual((m["commit"], m["short"], m["date"], m["generated_at"]), (COMMIT, "c6374c9", "20261110", STAMP))
        self.assertEqual((m["channel"], m["version"], m["build"]), ("dev", VERSION, 1322))
        a = m["assets"]
        # What downloads.html reads today is unchanged.
        self.assertEqual(a["poe_p4"]["stable"], "microft8-poe-p4-dev.bin")
        self.assertEqual(a["poe_p4"]["filename"], "20261110-microft8-poe-p4-c6374c9.bin")
        self.assertEqual(a["poe_p4"]["sha256"], hashlib.sha256(b"merged p4").hexdigest())
        self.assertEqual((a["poe_p4"]["chip"], a["poe_p4"]["flash_offset"]), ("esp32p4", "0x0"))
        self.assertEqual((a["sidekick"]["chip"], a["sidekick"]["flash_offset"]), ("esp32s3", "0x0"))
        self.assertEqual(a["source"], {
            "stable": "microft8-source-dev.tar.gz",
            "filename": "20261110-microft8-source-c6374c9.tar.gz",
            "sha256": hashlib.sha256(b"src").hexdigest(),
        })
        self.assertEqual(a["getting_started"]["stable"], "microft8-getting-started-dev.pdf")
        self.assertEqual(a["getting_started_hl2"]["stable"], "microft8-getting-started-hl2-dev.pdf")
        self.assertEqual(a["poe_p4"]["ota"], {
            "stable": "microft8-poe-p4-dev-ota.bin",
            "filename": "20261110-microft8-poe-p4-ota-c6374c9.bin",
            "size": 5000,
            "sha256": hashlib.sha256(p4_ota).hexdigest(),
            "version": VERSION,
            "proto": 14,
        })
        self.assertEqual(a["sidekick"]["ota"]["stable"], "microft8-sidekick-dev-ota.bin")
        self.assertEqual(a["sidekick"]["ota"]["size"], 6000)
        self.assertNotIn("ota", a["source"])

    def one_ota(self, image, board="poe_p4"):
        return self.build({board: self.put("merged.bin", b"m")}, {board: self.put("ota.bin", image)})

    def test_refuses_a_merged_image(self):
        # A merged 0x0 image starts with the bootloader's header, and its app description is elsewhere.
        with self.assertRaisesRegex(mm.ManifestError, "not an ESP-IDF app image"):
            self.one_ota(b"\xff" * 4096)
        merged = bytearray(app_image(VERSION, "poe_p4"))
        struct.pack_into("<I", merged, 32, 0)
        with self.assertRaisesRegex(mm.ManifestError, "no app description"):
            self.one_ota(bytes(merged))

    def test_refuses_another_boards_image(self):
        with self.assertRaisesRegex(mm.ManifestError, "built as 'sidekick'"):
            self.one_ota(app_image(VERSION, "sidekick"))

    def test_refuses_an_image_reporting_another_version(self):
        # Built with no version handed to it, from a changed tree, as another build, or as a release.
        for version in ("c6374c9", "c6374c9-dirty", "b1321+c6374c9", "b1322+e6e4d88", "0.1.0+c6374c9", "unknown"):
            with self.assertRaisesRegex(mm.ManifestError, "reports version"):
                self.one_ota(app_image(version, "poe_p4"))

    def test_a_stable_manifest_has_its_own_names_and_a_counted_build_number(self):
        stable = "0.1.0+c6374c9"
        p4_ota = app_image(stable, "poe_p4", 5000)
        m = self.build(
            {
                "poe_p4": self.put("microft8-poe-p4-0.1.0.bin", b"merged p4"),
                "source": self.put("microft8-source-0.1.0.tar.gz", b"src"),
            },
            {"poe_p4": self.put("microft8-poe-p4-ota-0.1.0.bin", p4_ota)},
            version=stable, count=1322,
        )
        self.assertEqual((m["channel"], m["version"], m["build"], m["short"]), ("stable", stable, 1322, "c6374c9"))
        a = m["assets"]
        self.assertEqual((a["poe_p4"]["stable"], a["poe_p4"]["filename"]),
                         ("microft8-poe-p4-stable.bin", "microft8-poe-p4-0.1.0.bin"))
        self.assertEqual(a["source"]["stable"], "microft8-source-stable.tar.gz")
        self.assertEqual(a["poe_p4"]["ota"], {
            "stable": "microft8-poe-p4-stable-ota.bin",
            "filename": "microft8-poe-p4-ota-0.1.0.bin",
            "size": 5000,
            "sha256": hashlib.sha256(p4_ota).hexdigest(),
            "version": stable,
            "proto": 14,
        })
        # The same commit's dev image is another build, and is not a release.
        with self.assertRaisesRegex(mm.ManifestError, "reports version"):
            self.build({"poe_p4": self.put("m.bin", b"m")}, {"poe_p4": self.put("o.bin", app_image(VERSION, "poe_p4"))},
                       version=stable, count=1322)

    def test_a_stable_manifest_carries_its_note_and_every_earlier_one(self):
        self.note("0.2.0", "# 0.2.0\n\n## New\n- FT4 CQ.\n\n## Removed\n- Field Day.\n")
        self.note("0.10.0", "# 0.10.0\n## Changed\n- Later than this release, so not carried.\n")
        m = self.build({}, {}, version="0.2.0+c6374c9", count=1400)
        self.assertEqual(m["notes"], [
            {"version": "0.2.0", "date": "20261110", "new": ["FT4 CQ."], "changed": [], "removed": ["Field Day."]},
            {"version": "0.1.0", "date": "20261001", "new": ["The first beta."], "changed": [], "removed": []},
        ])
        # Each carries the day it was released: this one's is the build's own, an earlier one's its tag's,
        # and an earlier release whose tag is not found goes without.
        # Ordered as numbers, not as text: 0.10.0 is after 0.2.0.
        m = self.build({}, {}, version="0.10.0+c6374c9", count=1500)
        self.assertEqual([n["version"] for n in m["notes"]], ["0.10.0", "0.2.0", "0.1.0"])
        self.assertEqual([n.get("date") for n in m["notes"]], ["20261110", None, "20261001"])
        # Read from the release's tag in this clone, which a release never tagged does not have.
        self.assertIsNone(mm.release_day("0.0.0"))
        # A dev manifest carries none.
        self.assertNotIn("notes", self.build({}, {}))

    def test_a_release_with_no_note_or_a_malformed_one_is_refused(self):
        with self.assertRaisesRegex(mm.ManifestError, "has no note"):
            self.build({}, {}, version="0.3.0+c6374c9", count=1500)
        for text, why in (
            ("## New\n- x\n", "must start with '# 0.3.0'"),
            ("# 0.3.0\n", "says nothing"),
            ("# 0.3.0\n- before any heading\n", "not a heading"),
            ("# 0.3.0\n## Fixed\n- x\n", "not a heading"),
            ("# 0.3.0\n## New\nprose, not a line\n", "not a heading"),
            ("# 0.3.0\n## New\n- x\n## New\n- y\n", "twice"),
            ("# 0.3.0\n## New\n- " + "x" * 201 + "\n", "1 to 200 characters"),
        ):
            self.note("0.3.0", text)
            with self.assertRaisesRegex(mm.ManifestError, why):
                self.build({}, {}, version="0.3.0+c6374c9", count=1500)
        # An earlier release's malformed note is refused too: the app is handed every one.
        self.note("0.3.0", "# 0.3.0\n## New\n- x\n")
        self.note("0.1.0", "# 0.1.0\n")
        with self.assertRaisesRegex(mm.ManifestError, "0.1.0 says nothing"):
            self.build({}, {}, version="0.3.0+c6374c9", count=1500)

    def test_refuses_a_version_that_is_not_a_channels_build_of_the_commit(self):
        for version in ("c6374c9", "", "b1322+c6374c9-dirty", "b1322", "0.1.0", "v0.1.0+c6374c9"):
            with self.assertRaisesRegex(mm.ManifestError, "wants a channel's version"):
                self.build({}, {}, version=version, count=1322)
        for version in ("b1322+e6e4d88", "0.1.0+e6e4d88"):
            with self.assertRaisesRegex(mm.ManifestError, "not a build of commit c6374c9"):
                self.build({}, {}, version=version, count=1322)

    def test_refuses_a_stable_manifest_with_no_build_number(self):
        for count in (None, 0, "1322"):
            with self.assertRaisesRegex(mm.ManifestError, "no build number"):
                self.build({}, {}, version="0.1.0+c6374c9", count=count)
        # A dev version's own number stands, whatever is counted.
        self.assertEqual(self.build({}, {}, count=7)["build"], 1322)

    def test_refuses_an_image_too_big_to_stage(self):
        self.one_ota(app_image(VERSION, "poe_p4", mm.OTA_MAX_BYTES))
        with self.assertRaisesRegex(mm.ManifestError, "will not fit"):
            self.one_ota(app_image(VERSION, "poe_p4", mm.OTA_MAX_BYTES + 1))

    def test_refuses_bad_arguments(self):
        with self.assertRaisesRegex(mm.ManifestError, "40-hex"):
            self.build({}, {}, commit="c6374c9")
        with self.assertRaisesRegex(mm.ManifestError, "unknown asset kind"):
            self.build({"adv": self.put("a", b"a")}, {})
        with self.assertRaisesRegex(mm.ManifestError, "has no OTA image"):
            self.build({"source": self.put("s", b"s")}, {"source": self.put("o", b"o")})
        with self.assertRaisesRegex(mm.ManifestError, "without --asset"):
            self.build({}, {"poe_p4": self.put("o", app_image(VERSION, "poe_p4"))})

    def test_staging_limit_is_the_sidekicks_slot(self):
        sizes = {}
        with open(os.path.join(mm.ROOT, "sidekick", "partitions.csv"), encoding="utf-8") as f:
            for line in f:
                cols = [c.strip() for c in line.split("#", 1)[0].split(",")]
                if len(cols) >= 5 and cols[0] in ("ota_0", "ota_1"):
                    sizes[cols[0]] = int(cols[4], 0)
        self.assertEqual(sizes, {"ota_0": mm.OTA_MAX_BYTES, "ota_1": mm.OTA_MAX_BYTES})

    def test_reads_this_trees_protocol_version(self):
        self.assertGreaterEqual(mm.proto_version(), 14)

    def test_command_line_writes_the_file(self):
        out = os.path.join(self.tmp.name, "manifest.json")
        rc = mm.main([
            "--commit", COMMIT, "--version", VERSION, "--date", "20261110", "--out", out,
            "--asset", "sidekick=" + self.put("sk.bin", b"m"),
            "--ota", "sidekick=" + self.put("sk-ota.bin", app_image(VERSION, "sidekick")),
        ])
        self.assertEqual(rc, 0)
        with open(out, encoding="utf-8") as f:
            m = json.load(f)
        self.assertEqual(m["assets"]["sidekick"]["ota"]["proto"], mm.proto_version())
        self.assertEqual(mm.main(["--commit", "bad", "--version", VERSION, "--date", "x", "--out", out]), 1)


if __name__ == "__main__":
    unittest.main()
