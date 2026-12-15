import configparser
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


GOG_EN_SHA256 = "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2"


def catalog():
    parser = configparser.ConfigParser(interpolation=None)
    parser.read(ROOT / "config" / "game_versions.ini", encoding="utf-8")
    return parser


def supported_sections(parser):
    return [(name, parser[name]) for name in parser.sections() if parser[name].get("supported") != "0" and "exe_sha256" in parser[name]]


class IdentityTests(unittest.TestCase):
    def test_russian_edition_has_english_data_and_russian_voices(self):
        data = catalog()
        repack = data["repack-ru"]
        retail = data["retail-en"]
        self.assertEqual(repack["name"], "Russian")
        # Shown as name + " v" + version (src/core/game_version.cpp).
        self.assertEqual("%s v%s" % (repack["name"], repack["version"]), "Russian v1.05")
        for word in ("Experimental", "Repack"):
            self.assertNotIn(word, repack["name"])
        self.assertEqual(repack["edition"], "Russian")
        self.assertNotIn("Interplay", repack["source"])
        self.assertEqual(repack["variant_of"], "retail-en")
        self.assertEqual(repack["text_language"], "English")
        self.assertEqual(repack["voice_language"], "Russian")
        self.assertEqual(repack["variant_marker"], "CD/MOVIES/FQUEEN6.MVE|173966|6023488ca12e644f63b7a3a87584c53bc7c20b50a84001af0fed91ffec814155")
        for field in ("version", "prepared_version", "exe_sha256", "run_as", "code_sha256", "script_fixes", "required"):
            self.assertEqual(repack[field], retail[field])
        self.assertIn("VOICES|336019726|70342415f2a0f1f76f969fde1aa5bc14560ce841fc223db2f14945eb7543e843", repack["key_files"])

    def test_known_gog_version(self):
        parser = catalog()
        self.assertIn("gog-en", parser)
        section = parser["gog-en"]
        self.assertEqual(section["exe"], "SK.EXE")
        self.assertEqual(section["exe_size"], "1203449")
        self.assertEqual(section["exe_sha256"], GOG_EN_SHA256)
        self.assertEqual(section["also_exe"], "CD/DATA/SK.EXE|1203449|" + GOG_EN_SHA256)
        self.assertNotIn("SK.EXE", section["required"].split("|"))
        self.assertIn("CD/DATA", section["required"].split("|"))
        self.assertIn("CD/DATA/VOICES", section["required"].split("|"))

    def test_each_release_is_identified_by_its_own_executable(self):
        for name, section in supported_sections(catalog()):
            self.assertTrue(section["exe"].upper().endswith("SK.EXE"), name)
            self.assertRegex(section["exe_sha256"], r"^[0-9a-f]{64}$", name)
            self.assertNotIn("PATCH/", section["required"], name)

    def test_releases_import_directly_from_the_cd(self):
        for name in ("retail-en", "gog-fr", "gog-de", "gog-ptbr"):
            self.assertIn("CD/DATA/SK.EXE", catalog()[name]["exe"], name)
            self.assertIn("CD/DATA", catalog()[name]["required"].split("|"), name)
        self.assertNotIn("SK.EXE", catalog()["retail-en"]["required"].split("|"))

    def test_no_release_needs_the_patch_archive(self):
        for line in (ROOT / "config" / "game_versions.ini").read_text(encoding="utf-8").splitlines():
            if not line.startswith((";", "#")):
                self.assertNotIn("SK_P12", line)
        for name, section in supported_sections(catalog()):
            for field in ("required", "key_files"):
                self.assertNotIn("SK_P12", section.get(field, ""), name)
                self.assertNotIn("PATCH/", section.get(field, ""), name)

    def test_official_1_2_fixes_are_applied_automatically(self):
        parser = catalog()
        for name, section in supported_sections(parser):
            if name != "gog-en":
                self.assertEqual(section["script_fixes"], "WAHOOKA.S02|DOMBUR.S10", name)
        for name in ("script.wahooka.s02", "script.dombur.s10"):
            self.assertIn(name, parser, name)
            self.assertTrue(parser[name]["edits"], name)

    def test_every_release_runs_the_shared_1_2_code(self):
        for name, section in supported_sections(catalog()):
            self.assertEqual(section.get("code_sha256", section["exe_sha256"]), GOG_EN_SHA256, name)

    def test_unknown_executables_are_rejected(self):
        sections = [section for _, section in supported_sections(catalog())]
        known = {section["exe_sha256"] for section in sections}
        known |= {section["also_exe"].split("|")[2] for section in sections if "also_exe" in section}
        self.assertNotIn("0" * 64, known)
        self.assertEqual(
            re.search(r'^KNOWN_SHA256 = "([0-9a-f]{64})"', (ROOT / "tools" / "run_lift.py").read_text(encoding="utf-8"), re.M).group(1),
            GOG_EN_SHA256,
        )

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
