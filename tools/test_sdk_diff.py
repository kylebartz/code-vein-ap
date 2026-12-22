"""Tests for sdk_diff.py on a made-up dump and Dumpspace folder: `task test`."""

import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path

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

    member = lambda off, size, dim, *bit: [["int32", "D", "", []], off, size, dim, *bit]  # noqa: E731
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
