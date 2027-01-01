"""Tests for sigscan.py on a made-up PE image, and on the mod's real signature file: `task test`."""

import struct
import unittest
import unittest.mock

import sigscan

TEXT_RVA, TEXT_RAW = 0x1000, 0x400
DATA_RVA, DATA_RAW = 0x2000, 0x600
IMAGE_BASE = 0x140000000


def image(code: bytes, data: bytes = b"") -> bytes:
    """A PE32+ image with an executable .text (code) and a data section."""
    pe = 0x40
    opt_size = 0xF0
    out = bytearray(0x800)
    out[0:2] = b"MZ"
    struct.pack_into("<I", out, 0x3C, pe)
    out[pe : pe + 4] = b"PE\0\0"
    struct.pack_into("<HH12xH2x", out, pe + 4, 0x8664, 2, opt_size)
    struct.pack_into("<Q", out, pe + 24 + 24, IMAGE_BASE)  # OptionalHeader.ImageBase
    table = pe + 24 + opt_size
    for i, (name, rva, raw, flags) in enumerate(
        [(b".text", TEXT_RVA, TEXT_RAW, 0x60000020), (b".data", DATA_RVA, DATA_RAW, 0xC0000040)]
    ):
        struct.pack_into("<8sIIII12xI", out, table + 40 * i, name, 0x200, rva, 0x200, raw, flags)
    out[TEXT_RAW : TEXT_RAW + len(code)] = code
    out[DATA_RAW : DATA_RAW + len(data)] = data
    return bytes(out)


def sig(pattern: str, offset: int = 0, resolve: str = "kNone", **expect: int) -> str:
    lines = [f'CVAP_SIGNATURE(s, "a signature", "{pattern}", {offset}, {resolve})']
    lines += [f'CVAP_EXPECT(s, "{build}", {rva:#x})' for build, rva in expect.items()]
    return "\n".join(lines)


def implementation(within: int = 0x20, **thunks: int) -> str:
    lines = [f'CVAP_IMPLEMENTATION(i, "C:F", "48 89 7B 20 E8 ?? ?? ?? ??", 5, kRip32, {within:#x})']
    lines += [f'CVAP_THUNK(i, "{build}", {rva:#x})' for build, rva in thunks.items()]
    return "\n".join(lines)


def thunk_code() -> bytes:
    """Two thunks at .text+0x10 and +0x30, each `mov [rbx+0x20], rdi; call rel32` at +8.

    The first calls a jmp stub at .text+0x80 that jumps to 0x1100; the second calls 0x1180.
    """
    code = bytearray(0x100)
    for thunk, target in ((0x10, 0x1080), (0x30, 0x1180)):
        call = TEXT_RVA + thunk + 8 + 4  # the call's own RVA
        code[thunk + 8 : thunk + 17] = bytes.fromhex("48 89 7B 20 E8") + struct.pack(
            "<i", target - (call + 5)
        )
    code[0x80:0x85] = b"\xe9" + struct.pack("<i", 0x1100 - 0x1085)
    return bytes(code)


def member(**lines: dict[str, int]) -> str:
    """A kVtable implementation: `48 89 F1 FF 90 <disp32>` (mov rcx, rsi; call [rax+disp]).

    `lines` maps CVAP_THUNK, CVAP_VTABLE and CVAP_EXPECT to their RVAs by build.
    """
    out = ['CVAP_IMPLEMENTATION(m, "C:F", "48 89 F1 FF 90 ?? ?? ?? ??", 3, kVtable, 0x20)']
    for what, rvas in lines.items():
        out += [f'CVAP_{what}(m, "{build}", {rva:#x})' for build, rva in rvas.items()]
    return "\n".join(out)


def member_image() -> bytes:
    """A member thunk at .text+0x10 whose call at +0x13 reads slot 0x18 of the vtable at 0x2000.

    The slot holds a jmp stub at .text+0x80 to 0x1100 (as an address: the image base added).
    """
    code = bytearray(0x100)
    code[0x10:0x19] = bytes.fromhex("48 89 F1 FF 90 18 00 00 00")
    code[0x80:0x85] = b"\xe9" + struct.pack("<i", 0x1100 - 0x1085)
    data = bytearray(0x20)
    struct.pack_into("<Q", data, 0x18, IMAGE_BASE + 0x1080)
    return image(bytes(code), bytes(data))


def run(img: bytes, text: str, build: str = "") -> sigscan.Result:
    results = sigscan.scan(img, sigscan.parse(text), build)
    if len(results) != 1:
        raise AssertionError(f"expected one signature, got {len(results)}")
    return results[0]


class SigscanTest(unittest.TestCase):
    def test_match_and_resolve(self) -> None:
        # lea rcx, [rip + 0x0FF0] at .text+0x10: the target is 0x1010 + 7 + 0x0FF0 = 0x2007.
        code = bytes(0x10) + bytes.fromhex("48 8D 0D F0 0F 00 00 C3")
        r = run(image(code), sig("48 8D 0D ?? ?? ?? ?? C3"))
        self.assertEqual([rva for _, rva in r.matches], [0x1010])
        self.assertEqual(r.resolved, 0x1010)
        r = run(image(code), sig("48 8D 0D ?? ?? ?? ?? C3", 3, "kRip32"))
        self.assertEqual(r.resolved, 0x2007)
        self.assertEqual(r.matches[0][0].name, ".text")

    def test_counts_only_executable_sections(self) -> None:
        r = run(image(b"\xaa\xbb", data=b"\xaa\xbb"), sig("AA BB"))
        self.assertEqual(len(r.matches), 1)
        r = run(image(b"\xcc\xdd", data=b"\xcc\xdd"), sig("AA BB"))
        self.assertEqual(r.matches, [])

    def test_overlapping_matches_count(self) -> None:
        r = run(image(b"\xaa\xaa\xaa"), sig("AA AA"))
        self.assertEqual(len(r.matches), 2)
        self.assertIsNone(r.resolved)

    def test_report(self) -> None:
        img = image(b"\x90\xaa\xbb")
        good = sigscan.scan(img, sigscan.parse(sig("AA BB", **{"Build 1": 0x1001})))
        bad = sigscan.scan(img, sigscan.parse(sig("AA BB", **{"Build 1": 0x1234})))
        with unittest.mock.patch("builtins.print"):
            self.assertTrue(sigscan.report(good, "Build 1"))
            self.assertFalse(sigscan.report(bad, "Build 1"))
            self.assertTrue(sigscan.report(bad, "another build"))

    def test_rejects_bad_files(self) -> None:
        for text in [
            sig("AA ZZ"),
            sig(""),
            sig("AA", resolve="rip64"),
            sig("AA") + "\n" + sig("BB"),
            'CVAP_EXPECT(t, "Build 1", 0x10)',
        ]:
            with self.assertRaises(ValueError, msg=text):
                sigscan.parse(text)

    def test_implementation_is_searched_in_its_thunk_and_its_stubs_followed(self) -> None:
        img = image(thunk_code())
        r = run(img, implementation(**{"Build 1": 0x1010}), "Build 1")
        self.assertEqual([rva for _, rva in r.matches], [0x1018])
        self.assertEqual(r.resolved, 0x1100)  # past the stub at 0x1080
        r = run(img, implementation(**{"Build 1": 0x1030}), "Build 1")
        self.assertEqual(r.resolved, 0x1180)

    def test_implementation_window_and_build(self) -> None:
        img = image(thunk_code())
        # Long enough to reach the second thunk's call: two matches, which fails.
        r = run(img, implementation(0x40, **{"Build 1": 0x1010}), "Build 1")
        self.assertEqual(len(r.matches), 2)
        self.assertIsNone(r.resolved)
        # No thunk for this build: skipped, which doesn't fail.
        r = run(img, implementation(**{"Build 1": 0x1010}), "another build")
        self.assertEqual(r.matches, [])
        self.assertTrue(r.skipped)
        with unittest.mock.patch("builtins.print"):
            self.assertTrue(sigscan.report([r], "another build"))

    def test_rejects_bad_implementations(self) -> None:
        for text in [
            implementation(0),
            'CVAP_THUNK(i, "Build 1", 0x10)',
            sig("AA") + '\nCVAP_THUNK(s, "Build 1", 0x10)',  # a signature has no thunk
        ]:
            with self.assertRaises(ValueError, msg=text):
                sigscan.parse(text)

    def test_virtual_call_offset(self) -> None:
        # As research/engine.md's thunks have them ("Hooking a member function").
        for code, disp in [
            ("FF 90 80 04 00 00", 0x480),  # call [rax+0x480]
            ("48 FF A0 F0 05 00 00", 0x5F0),  # jmp [rax+0x5F0]
            ("48 FF 60 08", 8),  # jmp [rax+8]
            ("FF 51 F8", -8),  # call [rcx-8]
            ("E8 10 00 00 00", None),  # a direct call
            ("FF 10 00", None),  # call [rax]: no displacement
            ("FF 54 24 08", None),  # a SIB byte
            ("FF B0 80 04 00 00", None),  # push
        ]:
            self.assertEqual(sigscan.virtual_call_offset(bytes.fromhex(code)), disp, code)

    def test_member_implementation_is_its_vtable_entry(self) -> None:
        img = member_image()
        build = {"Build 1": 0x1010}
        r = run(img, member(THUNK=build, VTABLE={"Build 1": 0x2000}, EXPECT={"Build 1": 0x1100}),
                "Build 1")  # fmt: skip
        self.assertEqual(r.slot, 0x18)
        self.assertEqual(r.resolved, 0x1100)  # past the stub at 0x1080
        with unittest.mock.patch("builtins.print"):
            self.assertTrue(sigscan.report([r], "Build 1"))

        # Without the vtable, only the slot.
        r = run(img, member(THUNK=build), "Build 1")
        self.assertEqual(r.slot, 0x18)
        self.assertIsNone(r.resolved)

        # A match that isn't a virtual call fails.
        text = member(THUNK=build).replace(", 3, kVtable", ", 0, kVtable")
        r = run(img, text, "Build 1")
        self.assertIn("no virtual call at 0x1010", r.error)

    def test_rejects_bad_vtables(self) -> None:
        for text in [
            sig("AA", resolve="kVtable"),  # a signature has no vtable
            implementation() + '\nCVAP_VTABLE(i, "Build 1", 0x10)',  # nor a kRip32 implementation
            'CVAP_VTABLE(m, "Build 1", 0x10)',
        ]:
            with self.assertRaises(ValueError, msg=text):
                sigscan.parse(text)

    def test_mod_signatures_parse(self) -> None:
        sigs = sigscan.parse(sigscan.SIGNATURES.read_text(encoding="utf-8"))
        self.assertEqual(
            [s.name for s in sigs],
            [
                "gnames",
                "guobjectarray",
                "process_event",
                "receive_hit",
                "on_player_death",
                "set_game_progress",
                "set_game_progress_int",
                "rpc_server_gain_item",
                "get_memory_residue_name",
                "multicast_gain_rewards",
                "pickup_input",
                "chest_input",
                "set_hold_bool",
                "set_chest_state",
                "spawn_chest_contents",
                "award_article",
                "set_buddy",
                "trade_item_row",
                "buy_item",
                "save_character",
                "save_character_async",
                "character_slot",
                "character_save_task",
                "text_initialize",
                "text_destroy",
                "property_copy",
                "text_copy",
                "object_set",
                "string_initialize",
                "string_destroy",
                "button_pressed",
                "button_released",
                "button_clicked",
            ],
        )
        self.assertTrue(all(s.expect for s in sigs))
        self.assertTrue(
            all(s.thunks.keys() == s.expect.keys() for s in sigs if s.is_implementation)
        )
        self.assertTrue(
            all(s.vtables.keys() == s.expect.keys() for s in sigs if s.resolve == "kVtable")
        )


if __name__ == "__main__":
    unittest.main()
