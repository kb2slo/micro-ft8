#!/usr/bin/env python3
"""Host test for the web build's compress and tag step and its pack
(webapp/tools/build.py; docs/architecture/webapp.md, Build).

Synthetic assets in a temporary directory: no npm, no minifier, no sidekick.

  python3 webapp/tools/test_build.py
"""
import gzip
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import app_pack  # noqa: E402
import build  # noqa: E402

PAGE = ("<!doctype html><meta charset=utf-8><title>t</title>" + "<p>CQ KB2SLO EN52</p>" * 400).encode()
TINY = b"x"  # gzip's header alone is bigger than this


class CompressedBuild(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / "app.html").write_bytes(PAGE)
        (self.root / "tiny.js").write_bytes(TINY)
        build.stamp_assets(self.root)

    def tearDown(self):
        self.tmp.cleanup()

    def test_an_asset_that_shrinks_ships_gzipped_under_its_own_name(self):
        data = (self.root / "app.html").read_bytes()
        self.assertEqual(data[:2], build.GZIP_MAGIC)
        self.assertEqual(gzip.decompress(data), PAGE)
        self.assertLess(len(data), len(PAGE))

    def test_an_asset_that_would_grow_ships_as_it_was(self):
        self.assertEqual((self.root / "tiny.js").read_bytes(), TINY)

    def test_same_input_builds_the_same_bytes(self):
        again = Path(self.tmp.name) / "again"
        again.mkdir()
        (again / "app.html").write_bytes(PAGE)
        build.stamp_assets(again)
        self.assertEqual((again / "app.html").read_bytes(), (self.root / "app.html").read_bytes())


class Pack(unittest.TestCase):
    """The bundle as one file. That the sidekick's reader agrees with this builder is
    host_mock/test_app_pack.cpp's, which reads `app_pack.py --sample`'s output."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "app"
        self.root.mkdir()
        (self.root / "app.html").write_bytes(PAGE)
        (self.root / "tiny.js").write_bytes(TINY)
        build.stamp_assets(self.root)
        self.out = Path(self.tmp.name) / "app.pack"
        self.data = build.write_pack(self.root, self.out, "d18f9b2 2026-11-13")

    def tearDown(self):
        self.tmp.cleanup()

    def test_the_pack_holds_the_assets_as_shipped(self):
        bid, assets = app_pack.unpack(self.out.read_bytes())
        self.assertEqual(bid, "d18f9b2 2026-11-13")
        self.assertEqual([name for name, _ in assets], ["app.html", "tiny.js"])
        for name, data in assets:
            self.assertEqual(data, (self.root / name).read_bytes(), name)
        # As shipped: the page is still gzipped inside it, for the sidekick to serve as it is.
        self.assertEqual(dict(assets)["app.html"][:2], build.GZIP_MAGIC)

    def test_same_input_packs_the_same_bytes_and_leaves_the_file_alone(self):
        before = self.out.stat().st_mtime_ns
        self.assertEqual(build.write_pack(self.root, self.out, "d18f9b2 2026-11-13"), self.data)
        self.assertEqual(self.out.stat().st_mtime_ns, before)
        self.assertNotEqual(build.write_pack(self.root, self.out, "e6e4d88 2026-11-14"), self.data)

    def test_the_sample_round_trips(self):
        data = app_pack.pack(app_pack.SAMPLE, app_pack.SAMPLE_BUILD)
        self.assertEqual(app_pack.unpack(data), (app_pack.SAMPLE_BUILD, sorted(app_pack.SAMPLE)))

    def test_refuses_what_the_reader_would(self):
        ok = [("app.html", b"x")]
        for bad in ([], [("a/b.js", b"")], [(".hidden", b"")], [("n" * 48, b"")], ok + ok):
            with self.assertRaises(app_pack.PackError):
                app_pack.pack(bad, "d18f9b2")
        for bid in ("", 'say "hi"', "back\\slash", "x" * 48, "caf\u00e9"):
            with self.assertRaises(app_pack.PackError):
                app_pack.pack(ok, bid)

    def test_a_tag_must_be_its_assets_bytes(self):
        ok = [("app.html", b"<p>"), ("bands.js", b"var BANDS=1;\n")]
        # The same asset and tag as host_mock/test_app_pack.cpp reads from the sample.
        self.assertEqual(app_pack.tag_of(b"var BANDS=1;\n"), "16a1256e779d4bf6")
        _, entries = app_pack.read(app_pack.pack(ok, "d18f9b2", {"bands.js": "16a1256e779d4bf6"}))
        self.assertEqual([(n, t) for n, _, t in entries], [("app.html", "0" * 16), ("bands.js", "16a1256e779d4bf6")])
        for bad in ({"bands.js": "16a1256e779d4bf7"}, {"bands.js": "0" * 16}, {"bands.js": ""},
                    {"bands.js": "16A1256E779D4BF6"}, {"gone.js": "16a1256e779d4bf6"}):
            with self.assertRaises(app_pack.PackError, msg=bad):
                app_pack.pack(ok, "d18f9b2", bad)

    def test_a_name_must_fit_its_field(self):
        app_pack.pack([("n" * 47, b"")], "d18f9b2")
        with self.assertRaises(app_pack.PackError):
            app_pack.pack([("n" * 48, b"")], "d18f9b2")

    def test_the_format_before_this_one_is_refused(self):
        old = bytearray(self.data)
        old[8] = 1
        with self.assertRaisesRegex(app_pack.PackError, "format"):
            app_pack.unpack(bytes(old))

    def test_unpack_refuses_a_pack_that_lies(self):
        for cut in (0, 10, len(self.data) - 1):
            with self.assertRaises(app_pack.PackError):
                app_pack.unpack(self.data[:cut])
        with self.assertRaises(app_pack.PackError):
            app_pack.unpack(b"X" + self.data[1:])


class TaggedReferences(unittest.TestCase):
    """Each script, data file and stylesheet is asked for by the tag of its bytes as shipped
    (docs/architecture/webapp.md, Build), which is what the sidekick lets a browser keep."""

    DATA = '{"places":[' + '"Madison",' * 200 + '"Chicago"]}'
    SCRIPT = "function load(){return fetch('places.json')}" + "// CQ KB2SLO EN52\n" * 50
    HTML = ("<!doctype html><link rel=stylesheet href=look.css><link rel=apple-touch-icon href=icon.png>"
            '<script src=/pairing.js></script><script src=load.js></script><script src="load.js"></script>'
            "<a href=other.html>other</a><script>fetch(\"places.json\"); var note = 'see places.json and load.js';"
            "</script>" + "<p>CQ</p>" * 300)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / "places.json").write_text(self.DATA)
        (self.root / "look.css").write_text("p{color:red}" * 40)
        (self.root / "load.js").write_text(self.SCRIPT)
        (self.root / "app.html").write_text(self.HTML)
        (self.root / "other.html").write_text(self.HTML)
        (self.root / "icon.png").write_bytes(b"\x89PNG" + bytes(range(256)))
        self.tags = build.stamp_assets(self.root)

    def tearDown(self):
        self.tmp.cleanup()

    def shipped(self, name):
        data = (self.root / name).read_bytes()
        return gzip.decompress(data).decode() if data[:2] == build.GZIP_MAGIC else data.decode("latin-1")

    def test_the_tag_is_the_start_of_the_sha256_of_the_bytes_as_shipped(self):
        # The same bytes and tag as host_mock/test_asset_tag.cpp, the sidekick's side of the rule.
        self.assertEqual(build.asset_tag(b"abc"), "ba7816bf8f01cfea")
        for name, tag in self.tags.items():
            self.assertEqual(tag, build.asset_tag((self.root / name).read_bytes()), name)

    def test_scripts_data_and_the_stylesheet_are_tagged_and_nothing_else(self):
        self.assertEqual(sorted(self.tags), ["load.js", "look.css", "places.json"])

    def test_a_page_names_each_by_its_tag(self):
        page = self.shipped("app.html")
        js, css, data = self.tags["load.js"], self.tags["look.css"], self.tags["places.json"]
        self.assertIn(f"<script src=load.js?v={js}></script>", page)
        self.assertIn(f'<script src="load.js?v={js}"></script>', page)
        self.assertIn(f"href=look.css?v={css}>", page)
        self.assertIn(f'fetch("places.json?v={data}")', page)

    def test_a_script_names_the_data_it_fetches_and_its_own_tag_covers_that(self):
        script = self.shipped("load.js")
        self.assertIn(f"fetch('places.json?v={self.tags['places.json']}')", script)

    def test_the_pack_carries_each_tag_beside_its_asset_and_zeros_for_the_rest(self):
        data = build.write_pack(self.root, Path(self.tmp.name) / "out" / "app.pack", "d18f9b2 2026-11-29", self.tags)
        _, entries = app_pack.read(data)
        self.assertEqual({name: tag for name, _, tag in entries if int(tag, 16)}, self.tags)
        self.assertEqual(sorted(name for name, _, tag in entries if not int(tag, 16)),
                         ["app.html", "icon.png", "other.html"])
        for name, body, tag in entries:
            if name in self.tags:
                self.assertEqual(tag, app_pack.tag_of(body), name)  # of the bytes the sidekick sends
                self.assertIn(f"{name}?v={tag}", self.shipped("app.html") + self.shipped("load.js"))

    def test_what_is_not_a_reference_is_left_alone(self):
        page = self.shipped("app.html")
        self.assertIn("<script src=/pairing.js></script>", page)  # the sidekick's own, not the app's
        self.assertIn("href=icon.png>", page)
        self.assertIn("<a href=other.html>", page)  # a page is fetched each time
        self.assertIn("'see places.json and load.js'", page)

    def test_a_changed_file_changes_its_tag_and_those_of_what_names_it(self):
        again = Path(self.tmp.name) / "again"
        again.mkdir()
        (again / "look.css").write_text("p{color:red}" * 40)
        (again / "load.js").write_text(self.SCRIPT)
        (again / "places.json").write_text(self.DATA.replace("Chicago", "Milwaukee"))
        tags = build.stamp_assets(again)
        self.assertEqual(tags["look.css"], self.tags["look.css"])
        self.assertNotEqual(tags["places.json"], self.tags["places.json"])
        # The script is the same source, and ships naming other data: other bytes, another tag.
        self.assertNotEqual(tags["load.js"], self.tags["load.js"])


class RefusesAPlainAssetThatLooksCompressed(unittest.TestCase):
    def test_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "odd.json").write_bytes(build.GZIP_MAGIC + b"not gzip")
            with self.assertRaises(SystemExit):
                build.stamp_assets(Path(tmp))


class PrebuiltPack(unittest.TestCase):
    """build.py --pack with MICROFT8_APP_PACK set, as CI's sidekick job runs it in a container with
    no Node: it embeds the pack the runner built, and only if it is stamped as the image is."""

    def run_build(self, tmp, version):
        ready = Path(tmp) / "ready.pack"
        ready.write_bytes(app_pack.pack([("app.html", b"<p>hi</p>")], "b1322+d18f9b2"))
        out = Path(tmp) / "out.pack"
        argv, env = sys.argv, os.environ.get("MICROFT8_APP_PACK")
        sys.argv = ["build.py", "--pack", str(out), "--version", version]
        os.environ["MICROFT8_APP_PACK"] = str(ready)
        try:
            build.main()
        finally:
            sys.argv = argv
            if env is None:
                del os.environ["MICROFT8_APP_PACK"]
            else:
                os.environ["MICROFT8_APP_PACK"] = env
        return ready, out

    def test_a_pack_stamped_as_the_image_is_copied_as_it_is(self):
        with tempfile.TemporaryDirectory() as tmp:
            ready, out = self.run_build(tmp, "b1322+d18f9b2")
            self.assertEqual(out.read_bytes(), ready.read_bytes())

    def test_a_pack_stamped_otherwise_stops_the_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(SystemExit):
                self.run_build(tmp, "b1323+e6e4d88")
            self.assertFalse((Path(tmp) / "out.pack").exists())


class BuildId(unittest.TestCase):
    def test_a_build_is_stamped_with_its_commit(self):
        self.assertEqual(build.stamp("d18f9b2", False, "2026-11-13"), "d18f9b2 2026-11-13")
        self.assertEqual(build.stamp("d18f9b2", True, "2026-11-13"), "d18f9b2-dirty 2026-11-13")

    def test_a_release_is_stamped_with_its_version(self):
        self.assertEqual(build.stamp("d18f9b2", False, "2026-11-13", "0.1.0+d18f9b2"), "0.1.0+d18f9b2 2026-11-13")
        # git's short SHA grows with the repository; the version's is always seven.
        self.assertEqual(build.stamp("d18f9b2c4", False, "2026-11-13", "0.1.0+d18f9b2"), "0.1.0+d18f9b2 2026-11-13")

    def test_a_changed_tree_never_takes_a_version(self):
        self.assertEqual(build.stamp("d18f9b2", True, "2026-11-13", "0.1.0+d18f9b2"), "d18f9b2-dirty 2026-11-13")

    def test_refuses_a_version_that_is_not_a_release_of_the_commit(self):
        for version in ("0.1.0+e6e4d88", "b1322+d18f9b2", "0.1.0", "d18f9b2"):
            with self.assertRaises(SystemExit):
                build.stamp("d18f9b2", False, "2026-11-13", version)


if __name__ == "__main__":
    unittest.main()
