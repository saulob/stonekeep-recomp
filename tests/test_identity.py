import configparser
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class IdentityTests(unittest.TestCase):
    def test_known_gog_version(self):
        parser = configparser.ConfigParser(interpolation=None)
        parser.read(ROOT / "config" / "game_versions.ini", encoding="utf-8")
        self.assertIn("gog-en", parser)
        section = parser["gog-en"]
        self.assertEqual(section["exe"], "SK.EXE")
        self.assertEqual(section["exe_size"], "1203449")
        self.assertEqual(
            section["exe_sha256"],
            "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2",
        )
        self.assertIn("SK.EXE", section["required"])
        self.assertIn("CD/DATA/VOICES", section["required"])

    def test_no_original_install_path_is_hardcoded(self):
        needles = ("S:" + "\\GOG Galaxy", "S:" + "/GOG Galaxy", "GOG Galaxy" + "\\Games\\Stonekeep")
        pruned = {".git", "build", "game", "user", "logs", "__pycache__"}
        for folder, subfolders, names in os.walk(ROOT):
            subfolders[:] = [name for name in subfolders if name not in pruned]
            for name in names:
                path = Path(folder) / name
                if path.suffix.lower() in {".png", ".jpg", ".bmp", ".ico", ".exe", ".dll", ".pyc"}:
                    continue
                try:
                    text = path.read_text(encoding="utf-8", errors="ignore")
                except OSError:
                    continue
                for needle in needles:
                    self.assertNotIn(needle, text, str(path))

    @unittest.skipUnless(importlib.util.find_spec("capstone"), "capstone is not installed")
    def test_unsupported_executable_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            fake = Path(directory) / "SK.EXE"
            fake.write_bytes(b"not stonekeep")
            result = subprocess.run(
                [sys.executable, str(ROOT / "tools" / "run_lift.py"), "--exe", str(fake)],
                cwd=ROOT,
                capture_output=True,
                text=True,
                env={**os.environ, "PYTHONPATH": str(ROOT / "third_party" / "pcrecomp" / "tools")},
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("unsupported SK.EXE", result.stderr + result.stdout)


if __name__ == "__main__":
    unittest.main()
