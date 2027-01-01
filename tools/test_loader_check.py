"""Tests for loader_check.py: the release candidate's ZIP.

The PE images are built here from the PE format (Microsoft's PE/COFF specification: the export and
import directories), not by the tool.
"""

import hashlib
from pathlib import Path
import struct
import tempfile
import unittest
from unittest import mock
import zipfile

import loader_check

VERSION = "1.2.3"
EXPECTED = {
    "timeGetTime": r"\\.\GLOBALROOT\SystemRoot\System32\winmm.dll.timeGetTime",
    "PlaySoundW": r"\\.\GLOBALROOT\SystemRoot\System32\winmm.dll.PlaySoundW",
}
PLAY_SOUND = EXPECTED["PlaySoundW"]
SECTION_RVA = 0x1000
SECTION_RAW = 0x200


def pe(exports, imports=(), text=b"", unnamed=(), slots=None):
    """A PE32+ image with one section: `exports` {name: forwarder, None or ZERO}, `imports` DLLs.

    An export's forwarder is a string, None is code outside the export directory and ZERO an RVA
    of 0. `unnamed` are function table entries after the named ones that no name points at
    (exported by ordinal only): each RVA, 0 for an unused slot, or None for code outside the
    directory. `slots` {name: index} overrides the function table index a name's ordinal holds.
    """
    names = sorted(exports)
    functions = len(names) + len(unnamed)
    body = bytearray(40)  # the export directory, filled in below
    functions_at = len(body)
    body += bytes(4 * functions)
    names_at = len(body)
    body += bytes(4 * len(names))
    ordinals_at = len(body)
    body += b"".join(struct.pack("<H", (slots or {}).get(n, i)) for i, n in enumerate(names))

    def add(data):
        at = len(body)
        body.extend(data + b"\0")
        return SECTION_RVA + at

    for i, name in enumerate(names):
        struct.pack_into("<I", body, names_at + 4 * i, add(name.encode()))
        target = exports[name]
        rva = add(target.encode()) if isinstance(target, str) else 0
        struct.pack_into("<I", body, functions_at + 4 * i, rva)
    export_size = len(body)
    for i, name in enumerate(names):
        if exports[name] is None:  # code: outside the export directory's range
            struct.pack_into("<I", body, functions_at + 4 * i, SECTION_RVA + 0xF00)
    for i, rva in enumerate(unnamed, len(names)):
        struct.pack_into(
            "<I", body, functions_at + 4 * i, SECTION_RVA + 0xF00 if rva is None else rva
        )
    struct.pack_into(
        "<7I",
        body,
        12,
        0,
        1,
        functions,
        len(names),
        SECTION_RVA + functions_at,
        SECTION_RVA + names_at,
        SECTION_RVA + ordinals_at,
    )
    import_rva = 0
    if imports:
        descriptors = len(body)
        body += bytes(20 * (len(imports) + 1))
        import_rva = SECTION_RVA + descriptors
        for i, dll in enumerate(imports):
            struct.pack_into("<I", body, descriptors + 20 * i + 12, add(dll.encode()))
    body += text
    body += bytes(-len(body) % 0x200 + 0x1000)

    optional = bytearray(240)
    struct.pack_into("<H", optional, 0, 0x20B)
    struct.pack_into("<II", optional, 112, SECTION_RVA, export_size)
    struct.pack_into("<II", optional, 120, import_rva, 0)
    section = bytearray(40)
    struct.pack_into("<IIII", section, 8, len(body), SECTION_RVA, len(body), SECTION_RAW)
    header = bytearray(0x40)
    struct.pack_into("<I", header, 0x3C, 0x40)
    header += b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, 1, 0, 0, 0, len(optional), 0x2022)
    header += optional + section
    header += bytes(SECTION_RAW - len(header))
    return bytes(header + body)


ZERO = object()  # pe(): an export whose function table entry is 0


def good_dll(unnamed=(), slots=None, **changes):
    exports = {**EXPECTED, "gml_mod_init": None, "gml_mod_shutdown": None}
    exports.update(changes)
    return pe(
        {k: v for k, v in exports.items() if v != "drop"},
        ["kernel32.dll"],
        f"code-vein-ap {VERSION} loaded".encode(),
        unnamed,
        slots,
    )


def license_text(library):
    if library.startswith(("Zydis ", "Zycore-C ")):
        year = 2014 if library.startswith("Zydis ") else 2018
        return (
            f"The MIT License (MIT)\n\nCopyright (c) {year}-2024 Florian Bernd\n"
            f"Copyright (c) {year}-2024 Joel Höner\n\nlicense text\nSOFTWARE.\n\n"
        )
    return "license text\n"


NOTICES = b"icon\n" + b"".join(
    f"\n{library}\n\n{license_text(library)}".encode() for library in loader_check.LIBRARIES
)


class LoaderCheckTest(unittest.TestCase):
    def setUp(self):
        # Check the short fixture bodies against their own digests. The candidate ZIP
        # check exercises the production digests against the two upstream files.
        hashes = {
            name: hashlib.sha256(license_text(name + " (fixture)").encode()).hexdigest()
            for name in ("Zydis", "Zycore-C")
        }
        self.enterContext(mock.patch.dict(loader_check.LICENSE_SHA256, hashes))
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))

    def zip(self, members):
        path = self.folder / "candidate.zip"
        with zipfile.ZipFile(path, "w") as archive:
            for name, data in members.items():
                archive.writestr(name, data)
        return path

    def members(self, **replace):
        members = {
            loader_check.LOADER: good_dll(),
            loader_check.NOTICES: NOTICES,
            loader_check.PAK: b"pak",
        }
        members.update(replace)
        return {k: v for k, v in members.items() if v is not None}

    def problems(self, members):
        return loader_check.check(self.zip(members), VERSION, EXPECTED)

    def test_a_complete_candidate_passes(self):
        self.assertEqual(self.problems(self.members()), [])

    def test_the_checked_in_def_names_179_system_forwarders(self):
        found = loader_check.forwarders(loader_check.DEF.read_text(encoding="utf-8"))
        self.assertEqual(len(found), 179)  # the SDK's x64 WinMM.Lib (src/loader/winmm.def)
        for name in ("timeGetTime", "timeGetDevCaps", "timeBeginPeriod"):  # the game's imports
            self.assertEqual(found[name], rf"\\.\GLOBALROOT\SystemRoot\System32\winmm.dll.{name}")

    def test_a_missing_loader_or_pak_fails(self):
        for member in (loader_check.LOADER, loader_check.PAK, loader_check.NOTICES):
            with self.subTest(member):
                found = self.problems(self.members(**{member: None}))
                self.assertIn(f"has no {member}", "\n".join(found))

    def test_the_development_install_fails(self):
        for member in (
            "CodeVein/Binaries/Win64/scripts/code-vein-ap.dll",
            "CodeVein/Binaries/Win64/scripts/hot-reload-host.asi",
            "CodeVein/Binaries/Win64/hot-reload-host.ini",
        ):
            with self.subTest(member):
                found = self.problems({**self.members(), member: b"x"})
                self.assertEqual(
                    found, [f"candidate.zip: holds the development install's {member}"]
                )

    def test_an_extra_file_fails(self):
        found = self.problems({**self.members(), "CodeVein/Binaries/Win64/dinput8.dll": b"x"})
        self.assertEqual(
            found,
            ["candidate.zip: holds CodeVein/Binaries/Win64/dinput8.dll, which isn't in the layout"],
        )

    def test_a_missing_or_misdirected_forwarder_fails(self):
        for change in (
            {"PlaySoundW": "drop"},
            {"PlaySoundW": "winmm.PlaySoundW"},
            {"PlaySoundW": None},
        ):
            with self.subTest(change):
                found = self.problems(self.members(**{loader_check.LOADER: good_dll(**change)}))
                self.assertEqual(
                    found,
                    [f"{loader_check.LOADER}: PlaySoundW isn't forwarded to {PLAY_SOUND}"],
                )

    def test_an_extra_export_or_a_missing_contract_fails(self):
        found = self.problems(self.members(**{loader_check.LOADER: good_dll(OnInit=None)}))
        self.assertEqual(
            found,
            [f"{loader_check.LOADER}: exports OnInit, which isn't winmm's or the mod's contract"],
        )
        found = self.problems(
            self.members(**{loader_check.LOADER: good_dll(gml_mod_shutdown="drop")})
        )
        self.assertEqual(
            found, [f"{loader_check.LOADER}: gml_mod_shutdown is missing or forwarded"]
        )

    def test_an_unused_function_slot_passes(self):
        dll = good_dll(unnamed=[0])
        self.assertEqual(self.problems(self.members(**{loader_check.LOADER: dll})), [])

    def test_an_export_by_ordinal_alone_fails(self):
        # Ordinal base 1 and four named exports: slot 5 is unused, slot 6 (ordinal 6) is code.
        dll = good_dll(unnamed=[0, None])
        found = self.problems(self.members(**{loader_check.LOADER: dll}))
        self.assertEqual(
            found,
            [
                f"{loader_check.LOADER}: exports ordinal 6 with no name, "
                "which isn't winmm's or the mod's contract"
            ],
        )

    def test_a_name_past_the_function_table_fails_even_for_the_contract(self):
        # Four named exports in four slots: index 4 is past the table.
        dll = good_dll(slots={"gml_mod_init": 4})
        found = self.problems(self.members(**{loader_check.LOADER: dll}))
        self.assertEqual(
            found,
            [
                f"{loader_check.LOADER}: malformed: export gml_mod_init names function 4 "
                "of a table of 4"
            ],
        )

    def test_a_name_with_no_address_fails_even_for_the_contract(self):
        dll = good_dll(gml_mod_init=ZERO)
        found = self.problems(self.members(**{loader_check.LOADER: dll}))
        self.assertEqual(
            found, [f"{loader_check.LOADER}: malformed: export gml_mod_init has no address"]
        )

    def test_importing_winmm_fails(self):
        dll = pe(
            {**EXPECTED, "gml_mod_init": None, "gml_mod_shutdown": None},
            ["WINMM.dll"],
            f"code-vein-ap {VERSION} loaded".encode(),
        )
        found = self.problems(self.members(**{loader_check.LOADER: dll}))
        self.assertEqual(
            found, [f"{loader_check.LOADER}: imports winmm.dll, which would load itself"]
        )

    def test_another_version_or_the_development_commands_fail(self):
        dll = good_dll() + b"code-vein-ap development commands:"
        found = loader_check.check(
            self.zip(self.members(**{loader_check.LOADER: dll})), "9.9", EXPECTED
        )
        self.assertEqual(
            found,
            [
                f"{loader_check.LOADER}: doesn't report version 9.9",
                f"{loader_check.LOADER}: holds the development commands",
            ],
        )

    def test_a_malformed_dll_fails(self):
        found = self.problems(self.members(**{loader_check.LOADER: b"MZ" + bytes(100)}))
        self.assertEqual(len(found), 1)
        self.assertTrue(found[0].startswith(f"{loader_check.LOADER}: "), found)

    def test_notices_without_the_hook_libraries_fail(self):
        for library in ("safetyhook", "Zydis", "Zycore-C"):
            with self.subTest(library):
                notices = NOTICES.replace(f"\n{library} (".encode(), b"\nother (")
                found = self.problems(self.members(**{loader_check.NOTICES: notices}))
                self.assertEqual(len(found), 1)
                self.assertIn(f"no license for {library} (", found[0])

    def test_each_mit_notice_needs_its_own_complete_text(self):
        for year in ("2014", "2018"):
            for part in (year, "Joel Höner", "license text", "SOFTWARE."):
                with self.subTest(year=year, part=part):
                    start = NOTICES.index(year.encode())
                    notices = NOTICES[:start] + NOTICES[start:].replace(part.encode(), b"other", 1)
                    found = self.problems(self.members(**{loader_check.NOTICES: notices}))
                    self.assertEqual(len(found), 1)

    def test_a_damaged_zip_fails(self):
        path = self.folder / "candidate.zip"
        path.write_bytes(b"PK not a zip")
        self.assertEqual(len(loader_check.check(path, VERSION, EXPECTED)), 1)

    def smoke(self, name="winmm-smoke", replace=None):
        """A smoke folder as the candidate build leaves it; `replace` {member: bytes or None}."""
        folder = self.folder / name
        members = {
            "winmm-smoke.exe": b"runner",
            "case/winmm-smoke-case.exe": b"case",
            "case/winmm.dll": self.members()[loader_check.LOADER],
        }
        members.update(replace or {})
        for member, data in members.items():
            if data is not None:
                (folder / member).parent.mkdir(parents=True, exist_ok=True)
                (folder / member).write_bytes(data)
        return folder

    def smoke_problems(self, folder):
        return loader_check.check(self.zip(self.members()), VERSION, EXPECTED, smoke=folder)

    def test_a_smoke_folder_with_the_zips_loader_passes(self):
        self.assertEqual(self.smoke_problems(self.smoke()), [])

    def test_a_loader_beside_the_runner_fails_even_with_windows_casing(self):
        for index, name in enumerate(("winmm.dll", "WINMM.DLL")):
            with self.subTest(name):
                found = self.smoke_problems(self.smoke(f"smoke-{index}", {name: good_dll()}))
                self.assertEqual(found, [f"smoke-{index}: unexpected winmm.dll beside the runner"])

    def test_a_smoke_folder_missing_a_program_fails(self):
        for i, member in enumerate(
            ("winmm-smoke.exe", "case/winmm-smoke-case.exe", "case/winmm.dll")
        ):
            with self.subTest(member):
                found = self.smoke_problems(self.smoke(f"smoke-{i}", {member: None}))
                self.assertEqual(len(found), 1, found)
                self.assertTrue(found[0].startswith(f"smoke-{i}: has no {member} ("), found)

    def test_a_smoke_loader_other_than_the_zips_fails(self):
        found = self.smoke_problems(self.smoke(replace={"case/winmm.dll": good_dll() + b"stale"}))
        self.assertEqual(
            found,
            ["winmm-smoke: case/winmm.dll isn't the ZIP's winmm.dll, so it smokes other bytes"],
        )


if __name__ == "__main__":
    unittest.main()
