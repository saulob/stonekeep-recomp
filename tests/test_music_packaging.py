"""The Enhanced music ships with the game: pinned SoundFont and FluidSynth, their licences, the staging that copies them, and
nothing that points at the developer's machine."""
import hashlib
import json
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOUNDFONT = ROOT / "third_party" / "soundfont"


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class MusicPackagingTests(unittest.TestCase):
    def setUp(self):
        self.manifest = json.loads((SOUNDFONT / "manifest.json").read_text(encoding="utf-8"))

    def test_manifest_pins_origin_version_and_hash(self):
        m = self.manifest
        self.assertEqual(m["name"], "GeneralUser GS")
        self.assertRegex(m["commit"], r"^[0-9a-f]{40}$")
        self.assertIn(m["commit"], m["url"])
        self.assertRegex(m["sha256"], r"^[0-9a-f]{64}$")
        self.assertGreater(m["size"], 30_000_000)

    def test_licence_is_kept_and_matches(self):
        licence = SOUNDFONT / self.manifest["license_file"]
        self.assertEqual(sha256(licence), self.manifest["license_sha256"])
        self.assertIn("GeneralUser GS", licence.read_text(encoding="utf-8", errors="replace"))

    def test_fetched_soundfont_matches_its_hash(self):
        font = SOUNDFONT / self.manifest["file"]
        if not font.exists():
            self.skipTest("tools/fetch-soundfont.ps1 has not run")
        self.assertEqual(font.stat().st_size, self.manifest["size"])
        self.assertEqual(sha256(font), self.manifest["sha256"])

    def test_soundfont_is_not_committed(self):
        self.assertIn("*.sf2", (ROOT / ".gitignore").read_text(encoding="utf-8"))

    def test_notices_cover_what_ships(self):
        notices = (ROOT / "packaging" / "licenses" / "THIRD-PARTY-NOTICES.txt").read_text(encoding="utf-8")
        for needed in ("FluidSynth", "LGPL", "GeneralUser GS", self.manifest["sha256"], "SDL3", "libc++", "winpthreads"):
            self.assertIn(needed, notices)
        for name in ("FluidSynth-LGPL-2.1.txt", "SDL3-zlib.txt", "libc++-LLVM-Apache-2.0.txt", "winpthreads-MIT.txt"):
            self.assertTrue((ROOT / "packaging" / "licenses" / name).is_file(), name)

    def test_fluidsynth_is_pinned_and_built_without_system_libraries(self):
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertRegex(cmake, r"STONEKEEP_FLUIDSYNTH_COMMIT [0-9a-f]{40}")
        self.assertIn("set(osal cpp11", cmake)
        for driver in ("libsndfile", "readline", "portaudio", "sdl3", "wasapi"):
            self.assertRegex(cmake, r"\b%s\b" % driver)
        self.assertIn("libfluidsynth", cmake)

    def test_sdl_mixer_is_pinned_static_and_licensed(self):
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertRegex(cmake, r"STONEKEEP_SDL_MIXER_COMMIT [0-9a-f]{40}")
        self.assertIn("SDLMIXER_VENDORED ON", cmake)
        self.assertIn("SDLMIXER_DEPS_SHARED OFF", cmake)
        for decoder in ("AIFF", "WAVE", "VOC", "AU", "FLAC", "GME", "MOD", "MP3", "MIDI", "OPUS", "VORBIS_STB", "VORBIS_VORBISFILE", "WAVPACK"):
            self.assertIn(decoder, cmake)
        self.assertTrue((ROOT / "packaging" / "licenses" / "SDL3_mixer-zlib.txt").is_file())
        notices = (ROOT / "packaging" / "licenses" / "THIRD-PARTY-NOTICES.txt").read_text(encoding="utf-8")
        self.assertIn("SDL3_mixer 3.2.4", notices)

    def test_staging_copies_the_synth_soundfont_and_licences(self):
        build = (ROOT / "tools" / "build.ps1").read_text(encoding="utf-8")
        for needed in ("libfluidsynth*.dll", "soundfonts\\GeneralUser-GS.sf2", "licenses\\", "fetch-soundfont.ps1", "Get-RuntimeDlls"):
            self.assertIn(needed, build)

    def test_game_looks_for_the_soundfont_next_to_itself(self):
        main = (ROOT / "src" / "runtime" / "main.cpp").read_text(encoding="utf-8")
        self.assertIn('ExecutableDir() / "soundfonts" / "GeneralUser-GS.sf2"', main)

    def test_nothing_points_at_the_developers_machine(self):
        absolute = re.compile(r"[A-Za-z]:[\\/](Users|VisualStudio|msys64)[\\/]|/home/\w+/", re.IGNORECASE)
        allowed = set()  # the PowerShell build scripts name MSYS2 as the build tool; nothing the game runs does
        for folder in ("src", "third_party/soundfont", "packaging/licenses"):
            for path in (ROOT / folder).rglob("*"):
                if not path.is_file() or path.suffix.lower() in {".bin", ".sf2", ".png", ".ico", ".svg", ".dat", ".ps1"}:
                    continue
                if "recomp" in path.parts and "gen" in path.parts or path.name in allowed or path.name == "test_music_packaging.py":
                    continue
                text = path.read_text(encoding="utf-8", errors="ignore")
                self.assertIsNone(absolute.search(text), f"{path} names a path on a development machine")


if __name__ == "__main__":
    unittest.main()
