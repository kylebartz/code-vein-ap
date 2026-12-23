"""Tests for frida_bundle.py on a made-up script and signature file: `task test`."""

import json
from pathlib import Path
import tempfile
import unittest
import unittest.mock

import frida_bundle

SIGNATURES = """
CVAP_SIGNATURE(gnames, "the name pool", "48 8B 05 ?? ?? ?? ??", 3, kRip32)
CVAP_EXPECT(gnames, "steam", 0x1000)
CVAP_SIGNATURE(body, "a function", "40 55 56", 0, kNone)
"""


class BundleTest(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.sigs = self.dir / "signatures.inc"
        self.sigs.write_text(SIGNATURES, encoding="utf-8")
        self.script = self.dir / "hello.js"
        self.script.write_text("function main(params) { console.log('hi'); }\n", encoding="utf-8")

    def test_signatures_helper_script_and_footer_in_order(self) -> None:
        text = frida_bundle.bundle(self.script, self.sigs)
        start = text.index("const SIGNATURES = ") + len("const SIGNATURES = ")
        table, _ = json.JSONDecoder().raw_decode(text[start:])
        self.assertEqual(
            table,
            [
                {
                    "name": "gnames",
                    "pattern": "48 8B 05 ?? ?? ?? ??",
                    "offset": 3,
                    "resolve": "kRip32",
                },
                {"name": "body", "pattern": "40 55 56", "offset": 0, "resolve": "kNone"},
            ],
        )
        helper = text.index("const ue = ")
        script = text.index("function main(params)")
        footer = text.index("rpc.exports.init")
        self.assertLess(start, helper)
        self.assertLess(helper, script)
        self.assertLess(script, footer)

    def test_real_signatures_and_scripts_bundle(self) -> None:
        for path in frida_bundle.SCRIPTS.glob("*.js"):
            if path != frida_bundle.HELPER:
                with self.subTest(path.name):
                    self.assertIn("function main(", frida_bundle.bundle(path))

    def test_find_script_by_name_or_path(self) -> None:
        self.assertEqual(frida_bundle.find_script("trace"), frida_bundle.SCRIPTS / "trace.js")
        self.assertEqual(frida_bundle.find_script(str(self.script)), self.script)
        with self.assertRaises(SystemExit):
            frida_bundle.find_script("ue")
        with self.assertRaises(SystemExit):
            frida_bundle.find_script("no-such-script")

    def test_main_writes_the_bundle(self) -> None:
        out = self.dir / "out/hello.js"
        with unittest.mock.patch("sys.stdout"):
            frida_bundle.main([str(self.script), "-o", str(out)])
        self.assertIn("console.log('hi')", out.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
