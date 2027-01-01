"""Tests of release.py: a complete set passes, a missing, corrupt or mismatched one fails."""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

import release

ROOT = Path(__file__).resolve().parent.parent
VERSION = "1.2.3-preview.1"
COMMIT = "0123456789abcdef0123456789abcdef01234567"
MTIME = 1767225601  # 2026-01-01 00:00:01 UTC: odd, as a ZIP rounds a time down to two seconds


def run(*command):
    subprocess.run(
        [sys.executable, "-E", "-s", *map(str, command)], check=True, stdout=subprocess.DEVNULL
    )


TEXTURE = release.texture()
# The notices as the build writes them: the icon's, then a section per library.
TEXTURE[release.NOTICES] += b"".join(
    f"\n{library}\n\nlicense text\n".encode() for library in release.LIBRARIES
)


def write_mod(path, dll, files=None):
    """A mod ZIP as cmake/package.cmake writes it: a made-up DLL, the checkout's pak and notices.

    `files` replaces the pak and notices when given.
    """
    members = {release.DLL: dll, **(TEXTURE if files is None else files)}
    with zipfile.ZipFile(path, "w") as archive:
        for name in sorted(members):
            archive.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), members[name])


def pack(path, version=VERSION, options=()):
    run(
        ROOT / "poptracker/package.py",
        "--output",
        path,
        "--version",
        version,
        "--mtime",
        MTIME,
        *options,
    )


class ReleaseCheckTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = Path(tempfile.mkdtemp())
        cls.good = cls.folder / "good"
        cls.good.mkdir()
        names = release.names(VERSION)
        write_mod(cls.good / names["mod"], b"MZ code-vein-ap " + VERSION.encode() + b" loaded")
        run(ROOT / "apworld/package.py", "--output", cls.good / names["apworld"], "--mtime", MTIME)
        pack(cls.good / names["pack"], options=["--public"])
        release.assemble(cls.good, VERSION, COMMIT, MTIME)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.folder)

    def setUp(self):
        # This fixture uses short license bodies. Pin the intact fixture before each mutation.
        digest = release.sha256(TEXTURE[release.NOTICES])
        self.enterContext(mock.patch.object(release, "NOTICES_SHA256", digest))
        self.dist = Path(tempfile.mkdtemp()) / "dist"
        self.addCleanup(shutil.rmtree, self.dist.parent)
        shutil.copytree(self.good, self.dist)
        self.names = release.names(VERSION)
        self.dll = b"MZ code-vein-ap " + VERSION.encode() + b" loaded"

    def check(self):
        return release.check(self.dist, VERSION, COMMIT, MTIME)

    def assertFails(self, text):
        found = self.check()
        self.assertTrue(any(text in line for line in found), found)

    def reassemble(self):
        """Checksums and provenance rewritten for the changed set: the check must still fail."""
        release.assemble(self.dist, VERSION, COMMIT, MTIME)

    def test_a_complete_set_passes(self):
        self.assertEqual(self.check(), [])
        sums = (self.dist / "SHA256SUMS").read_text(encoding="utf-8")
        for name in [*self.names.values(), release.DLL, release.PAK, release.NOTICES]:
            self.assertIn(f"  {name}\n", sums)
        self.assertEqual(release.PAK, "CodeVein/Content/Paks/CodeVeinAP-WindowsNoEditor.pak")
        self.assertEqual(release.NOTICES, "CodeVein/Binaries/Win64/scripts/THIRD-PARTY-NOTICES.txt")

    def test_duplicate_mod_member_fails(self):
        # One hash line per path cannot describe two members with the same path.
        member = zipfile.ZipInfo(release.PAK, (2026, 1, 1, 0, 0, 0))
        with (
            self.assertWarns(UserWarning),
            zipfile.ZipFile(self.dist / self.names["mod"], "a") as archive,
        ):
            archive.writestr(member, TEXTURE[release.PAK])
        self.reassemble()
        self.assertFails("members duplicated")

    def test_a_missing_download_fails(self):
        for name in [*self.names.values(), "SHA256SUMS", "provenance.json", "NOTES.md"]:
            with self.subTest(name=name):
                shutil.copytree(self.good, self.dist, dirs_exist_ok=True)
                (self.dist / name).unlink()
                self.assertEqual(self.check(), [f"missing: {name}"])

    def test_a_corrupt_download_fails(self):
        for key in self.names.values():
            with self.subTest(name=key):
                shutil.copytree(self.good, self.dist, dirs_exist_ok=True)
                path = self.dist / key
                data = bytearray(path.read_bytes())
                data[40] ^= 0xFF
                path.write_bytes(bytes(data))
                self.assertNotEqual(self.check(), [])

    def test_changed_checksums_or_provenance_fail(self):
        sums = self.dist / "SHA256SUMS"
        sums.write_text(sums.read_text(encoding="utf-8").replace("a", "b", 1), encoding="utf-8")
        self.assertFails("SHA256SUMS doesn't match")
        shutil.copy(self.good / "SHA256SUMS", sums)
        self.assertEqual(
            release.check(self.dist, VERSION, "f" * 40, MTIME)[0][:23], "provenance.json: commit"
        )

    def test_a_mod_of_another_version_fails(self):
        write_mod(self.dist / self.names["mod"], b"MZ code-vein-ap 1.2.2 loaded")
        self.reassemble()
        self.assertFails("doesn't report version")

    def test_a_pack_of_another_version_fails(self):
        pack(self.dist / self.names["pack"], version="1.2.2", options=["--public"])
        self.reassemble()
        self.assertFails("package_version 1.2.2")

    def test_a_pack_with_the_map_variant_fails(self):
        # Only the calibrated preview fixture still builds the map variant (#124).
        pack(self.dist / self.names["pack"], options=["--preview"])
        self.reassemble()
        self.assertFails("not checks alone")
        self.assertFails("leaves out")

    def test_a_pack_with_another_tracker_payload_fails(self):
        """Same data version, one check renamed: the whole payload is compared."""
        tracker = json.loads(release.shared_data()["tracker.json"])
        tracker["locations"][0]["name"] += " (old)"
        projection = self.dist.parent / "tracker.json"
        projection.write_text(json.dumps(tracker), encoding="utf-8")
        pack(self.dist / self.names["pack"], options=["--public", "--projection", projection])
        self.reassemble()
        self.assertFails("isn't the checkout's tracker projection")

    def test_a_stale_apworld_fails(self):
        path = self.dist / self.names["apworld"]
        with zipfile.ZipFile(path) as archive:
            members = [(info, archive.read(info)) for info in archive.infolist()]
        with zipfile.ZipFile(path, "w") as archive:
            for info, data in members:
                if info.filename == "codevein/world.json":
                    data = data.replace(b'"data_version": ', b'"data_version": 9', 1)
                archive.writestr(info, data)
        self.reassemble()
        self.assertFails("codevein/world.json differs")

    def test_a_mod_without_the_pak_or_notices_fails(self):
        for member in (release.PAK, release.NOTICES):
            with self.subTest(member=member):
                files = {name: data for name, data in TEXTURE.items() if name != member}
                write_mod(self.dist / self.names["mod"], self.dll, files)
                self.reassemble()
                self.assertFails(f"not {sorted([release.DLL, release.PAK, release.NOTICES])}")

    def test_a_mod_with_another_pak_fails(self):
        files = dict(TEXTURE)
        files[release.PAK] = files[release.PAK][:-1] + b"?"
        write_mod(self.dist / self.names["mod"], self.dll, files)
        self.reassemble()
        self.assertFails(f"{release.PAK} isn't the checkout's")

    def test_notices_without_the_icon_notice_fail(self):
        files = dict(TEXTURE)
        files[release.NOTICES] = files[release.NOTICES].replace(b"MIT License", b"License", 1)
        write_mod(self.dist / self.names["mod"], self.dll, files)
        self.reassemble()
        self.assertFails("doesn't open with the checkout's icon notice")

    def test_library_headings_without_the_licenses_fail(self):
        files = dict(TEXTURE)
        files[release.NOTICES] = files[release.NOTICES].replace(b"license text", b"")
        write_mod(self.dist / self.names["mod"], self.dll, files)
        self.reassemble()
        self.assertFails("license texts differ")

    def test_missing_icon_input_reports_the_failed_path(self):
        with mock.patch.object(release, "ROOT", self.dist):
            result = release.check_mod("mod", {release.DLL: self.dll, **TEXTURE}, VERSION)
        self.assertIn("cannot rebuild", result[0])
        self.assertIn("archipelago", result[0])

    def test_notices_without_a_library_fail(self):
        self.assertEqual(
            [library.split(" (", maxsplit=1)[0] for library in release.LIBRARIES],
            [
                "game-mod-libs",
                "apclientpp",
                "JSON for Modern C++",
                "IXWebSocket",
                "Mbed TLS",
                "zlib",
            ],
        )
        for library in release.LIBRARIES:
            with self.subTest(library=library):
                files = dict(TEXTURE)
                files[release.NOTICES] = files[release.NOTICES].replace(library.encode(), b"")
                write_mod(self.dist / self.names["mod"], self.dll, files)
                self.reassemble()
                self.assertFails(f"has no license for {library}")

    def test_an_undated_member_fails(self):
        with zipfile.ZipFile(self.dist / self.names["mod"], "w") as archive:
            archive.writestr(
                zipfile.ZipInfo(release.DLL, (2025, 5, 5, 0, 0, 0)),
                b"code-vein-ap " + VERSION.encode() + b" loaded",
            )
            for name in sorted(TEXTURE):
                archive.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), TEXTURE[name])
        self.reassemble()
        self.assertFails("not the commit's")

    def test_an_extra_file_fails(self):
        (self.dist / "old.zip").write_bytes(b"")
        self.assertEqual(self.check(), ["unexpected: old.zip"])


if __name__ == "__main__":
    unittest.main()
