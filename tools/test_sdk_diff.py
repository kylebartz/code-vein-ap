"""Tests for sdk_diff.py on a made-up dump and Dumpspace folder: `task test`."""

import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest

import sdk_diff

DUMP = "\n".join(
    [
        "class\t/Script/CoreUObject.Object\tClass\t-\t0x28\t0x8",
        "class\t/Script/Engine.Actor\tClass\t/Script/CoreUObject.Object\t0x31\t0x8",
        "prop\tbHidden\tBoolProperty\t0x30\t0x1\t1\t0x0\t0x02",
        "prop\tIndex\tIntProperty\t0x2C\t0x4\t1\t0x0\t0x00",
        "prop\tdebug\tIntProperty\t0x28\t0x4\t1\t0x0\t0x00",
        "func\tK2_Hide\t0x04420401\t0x8\t4\t0xABC",
        "param\tIndex\tIntProperty\t0x0\t0x4\t1\t0x80\t0x00",
        "param\tReturnValue\tIntProperty\t0x4\t0x4\t1\t0x580\t0x00",
        "struct\t/Script/Engine.Pair\tScriptStruct\t-\t0x8\t0x4",
        "prop\tValues\tIntProperty\t0x0\t0x4\t2\t0x0\t0x00",
        "enum\t/Script/Engine.NetMode\tEnum\t",
        "value\tNetMode::Standalone\t0",
        "value\tNetMode::NetMode_MAX\t1",
        "class\t/Game/Only.Only_C\tBlueprintGeneratedClass\t/Script/Engine.Actor\t0x40\t0x8",
    ]
)


def sdk(
    folder: Path,
    actor_size: int = 0x38,
    hide_flags: str = "Final|Native|HasOutParams|Public|BlueprintCallable",
) -> None:
    def write(name: str, data: list) -> None:
        (folder / name).write_text(json.dumps({"data": data}), encoding="utf-8")

    def member(off, size, dim, *bit):
        return [["int32", "D", "", []], off, size, dim, *bit]

    write(
        "ClassesInfo.json",
        [
            {"UObject": [{"__InheritInfo": []}, {"__MDKClassSize": 0x28}]},
            {
                "AActor": [
                    {"__InheritInfo": ["UObject"]},
                    {"__MDKClassSize": actor_size},
                    {"bHidden": member(0x30, 1, 1, 1)},
                    {"Index_0": member(0x2C, 4, 1)},
                    {"Debug": member(0x28, 4, 1)},
                ]
            },
        ],
    )
    write(
        "StructsInfo.json",
        [{"FPair": [{"__InheritInfo": []}, {"__MDKClassSize": 8}, {"Values": member(0, 8, 2)}]}],
    )
    write(
        "FunctionsInfo.json",
        [
            {
                "AActor": [
                    {
                        "K2_Hide": [
                            ["int32", "D", "", []],
                            [[["int32", "D", "", []], "", "Param_Index_0"]],
                            0xABC,
                            hide_flags,
                        ]
                    }
                ]
            }
        ],
    )
    write("EnumsInfo.json", [{"ENetMode": [[{"Standalone": 0}, {"NetMode_MAX_0": 1}], "uint8"]}])


def diff(**kwargs) -> sdk_diff.Diff:
    with tempfile.TemporaryDirectory() as d:
        sdk(Path(d), **kwargs)
        return sdk_diff.compare(sdk_diff.read_dump(DUMP), sdk_diff.read_sdk(Path(d)))


class SdkDiffTest(unittest.TestCase):
    def test_dumper_conventions_are_no_differences(self) -> None:
        # Renames (_0, Param_, case), array sizes, aligned sizes, flag names, enum E prefixes.
        d = diff()
        self.assertEqual({k: v for k, v in d.counts.items() if v}, {"only in the dump (class)": 1})
        self.assertEqual(d.compared["member"], 4)
        self.assertEqual(d.compared["function parameters"], 1)
        self.assertEqual(d.compared["enum values"], 1)

    def test_differences_are_reported(self) -> None:
        d = diff(actor_size=0x30, hide_flags="Final|Native")
        self.assertEqual(d.counts["size"], 1)
        self.assertEqual(d.counts["function flags"], 1)
        self.assertIn("size\tActor: 0x38 vs 0x30", d.lines)

    def test_declared_compares_only_what_it_names(self) -> None:
        # The `types` reply: Actor with one declared member, its group and decl records skipped.
        declared = "\n".join(
            [
                "group\tplayer\tok",
                "decl\tActor\tclass\tok",
                "class\t/Script/Engine.Actor\tClass\t/Script/CoreUObject.Object\t0x31\t0x8",
                "decl\tActor.Index\tint32\tok",
                "prop\tIndex\tIntProperty\t0x2C\t0x4\t1\t0x0\t0x00",
            ]
        )
        with tempfile.TemporaryDirectory() as d:
            sdk(Path(d))
            theirs = sdk_diff.read_sdk(Path(d))
        ours = sdk_diff.read_dump(declared)
        d = sdk_diff.compare(ours, theirs, declared=True)
        self.assertEqual({k: v for k, v in d.counts.items() if v}, {})
        self.assertEqual(d.compared["member"], 1)
        # Without --declared, the SDK's other types and members are differences.
        self.assertTrue(sdk_diff.compare(ours, theirs).counts["member only in one"])

        # A class declared by two groups is listed twice: its members from both are compared.
        twice = (
            declared
            + "\n"
            + "\n".join(
                [
                    "group\tother\tok",
                    "class\t/Script/Engine.Actor\tClass\t/Script/CoreUObject.Object\t0x31\t0x8",
                    "prop\tbHidden\tBoolProperty\t0x30\t0x1\t1\t0x0\t0x02",
                ]
            )
        )
        d = sdk_diff.compare(sdk_diff.read_dump(twice), theirs, declared=True)
        self.assertEqual(d.compared["member"], 2)
        self.assertEqual(d.compared["size"], 1)

        # Against a new build's dump, where Index moved.
        moved = sdk_diff.read_dump(
            DUMP.replace("Index\tIntProperty\t0x2C", "Index\tIntProperty\t0x24")
        )
        d = sdk_diff.compare(ours, moved, declared=True)
        self.assertEqual(d.counts["member"], 1)
        self.assertEqual(d.compared["member"], 1)

    def test_main_takes_a_dump_as_the_other(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            first, second, out = Path(d) / "a.txt", Path(d) / "b.txt", Path(d) / "diff.txt"
            first.write_text(DUMP, encoding="utf-8")
            second.write_text(DUMP.replace("0x31\t0x8", "0x41\t0x8"), encoding="utf-8")
            with contextlib.redirect_stdout(io.StringIO()) as printed:
                code = sdk_diff.main([str(first), str(second), "--declared", "-o", str(out)])
            self.assertEqual(code, 0)
            self.assertIn("size: 1 of 4 different", printed.getvalue())  # 4 types
            self.assertIn("size\tActor: 0x38 vs 0x48", out.read_text(encoding="utf-8"))

    def test_identifier(self) -> None:
        self.assertEqual(sdk_diff.identifier("98"), "Nine8")
        self.assertEqual(sdk_diff.identifier("Create Bullet/Event"), "Create_Bullet_Event")

    def test_main_writes_the_details(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d) / "Dumpspace"
            folder.mkdir()
            sdk(folder)
            dump, out = Path(d) / "types.txt", Path(d) / "diff.txt"
            dump.write_text(DUMP, encoding="utf-8")
            with contextlib.redirect_stdout(io.StringIO()) as printed:
                code = sdk_diff.main([str(dump), str(folder), "-o", str(out)])
            self.assertEqual(code, 0)
            self.assertIn("member: 0 of 4 different", printed.getvalue())
            self.assertIn("Only_C", out.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
