"""The Linux port's build, packaging and parity contract, checked from the sources (no build, no window)."""
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def read(*parts):
    return (ROOT.joinpath(*parts)).read_bytes().decode("utf-8").replace("\r\n", "\n")


CMAKE = read("CMakeLists.txt")


class BuildTests(unittest.TestCase):
    def test_the_game_builds_on_linux_with_its_own_backends(self):
        self.assertNotIn("Windows x64 only", CMAKE)
        for source in ("src/runtime/present/present_sdl.c", "src/runtime/present/present_pad_sdl.c",
                       "src/runtime/present/present_video_sdl.c", "src/runtime/present/scene_gpu_sdl.c",
                       "src/runtime/crash_guard_posix.c", "src/common/sk_gpu_vulkan.c", "src/common/sk_monitors_sdl.c",
                       "third_party/imgui/backends/imgui_impl_sdlgpu3.cpp", "src/core/instance.cpp",
                       "src/launcher/folder_browser.cpp", "src/runtime/present/sdl_keys.c"):
            self.assertIn(source, CMAKE, source)
            self.assertTrue((ROOT / source).is_file(), source)
        for windows in ("src/runtime/present/present_d3d.c", "src/runtime/present/scene_gpu_d3d11.c", "src/runtime/crash_guard.c"):
            self.assertIn(windows, CMAKE)

    def test_linux_needs_clang_and_openssl(self):
        self.assertIn('CMAKE_C_COMPILER_ID MATCHES "Clang"', CMAKE)
        self.assertIn("find_package(OpenSSL REQUIRED)", CMAKE)
        self.assertNotIn("find_package(OpenSSL QUIET)", CMAKE)
        self.assertIn("-ffile-prefix-map=", CMAKE)

    def test_every_shader_is_compiled_and_every_header_has_a_shader(self):
        shaders = sorted(p.name for p in (ROOT / "src/runtime/present/shaders").iterdir() if p.suffix in (".vert", ".frag"))
        listed = re.search(r"foreach\(shader ([^)]*)\)", CMAKE).group(1).split()
        self.assertEqual(sorted(listed), shaders)
        for source in ("present_sdl.c", "present_video_sdl.c", "scene_gpu_sdl.c"):
            for header in re.findall(r'#include "(\w+)\.spv\.h"', read("src", "runtime", "present", source)):
                stem, stage = header.rsplit("_", 1)
                self.assertIn(f"{stem}.{stage}", shaders, header)

    def test_the_presets_build_and_run_the_linux_tests(self):
        presets = json.loads(read("CMakePresets.json"))
        names = {p["name"] for p in presets["configurePresets"]}
        self.assertTrue({"linux-clang", "linux-clang-release", "linux-clang-tests"} <= names)
        build = next(p for p in presets["buildPresets"] if p["name"] == "linux-clang-tests")
        self.assertIn("stonekeep_platform_tests", build["targets"])
        self.assertIn("stonekeep_present_tests", build["targets"])
        windows = next(p for p in presets["buildPresets"] if p["name"] == "windows-clang64-tests")
        self.assertIn("stonekeep_platform_tests", windows["targets"])
        test = next(p for p in presets["testPresets"] if p["name"] == "linux-clang-tests")
        self.assertIn("platform", test["filter"]["include"]["name"])

    def test_each_test_preset_runs_every_suite(self):
        names = re.findall(r"add_test\(NAME (\S+)", CMAKE)
        audio = re.search(r"foreach\(audio_test ([^)]*)\)", CMAKE).group(1).split()
        names = [name for name in names if name != "${audio_test}"] + audio
        self.assertGreater(len(names), 40)
        for preset in json.loads(read("CMakePresets.json"))["testPresets"]:
            pattern = re.compile(preset["filter"]["include"]["name"])
            self.assertEqual([], [name for name in names if not pattern.search(name)], preset["name"])
        programs = re.findall(r"add_executable\((stonekeep_\w+_tests)\b", CMAKE) + ["stonekeep_nav_evidence"]
        programs = [program for program in programs if "$" not in program]
        for preset in json.loads(read("CMakePresets.json"))["buildPresets"]:
            if preset["name"].endswith("-tests"):
                self.assertEqual([], sorted(set(programs) - set(preset["targets"])), preset["name"])

    def test_the_build_and_test_scripts_never_start_the_game_by_themselves(self):
        build = read("tools", "build.sh")
        self.assertIn("((run)) || exit 0", build)
        self.assertIn("jobs > 4", build)
        test = read("tools", "test.sh")
        self.assertNotIn("stonekeep --", test)
        self.assertIn("--timeout 120", test)


class PortTests(unittest.TestCase):
    def test_the_linux_crash_report_is_text_only(self):
        guard = read("src", "runtime", "crash_guard_posix.c")
        self.assertNotIn("MiniDump", guard)
        self.assertNotIn('.dmp"', guard)
        self.assertIn("dos32_posix_fault", guard)
        self.assertIn("dos32_on_fault(&fault)", read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c"))

    def test_locks_are_real_on_linux(self):
        for parts in (("src", "runtime", "gfx_scene.c"), ("src", "runtime", "midi_out.c")):
            self.assertIn("pthread_mutex_lock", read(*parts), parts)

    def test_one_session_lock_replaces_the_named_mutex(self):
        for parts in (("src", "runtime", "main.cpp"), ("src", "launcher", "main.cpp")):
            self.assertNotIn("CreateMutex", read(*parts), parts)
        self.assertIn("AcquireGameLock", read("src", "runtime", "main.cpp"))
        self.assertIn("sk::GameRunning()", read("src", "launcher", "main.cpp"))

    def test_the_app_id_matches_the_desktop_entry(self):
        desktop = read("packaging", "linux", "stonekeep-recompiled.desktop")
        self.assertIn("StartupWMClass=stonekeep-recompiled", desktop)
        self.assertIn("Icon=stonekeep-recompiled", desktop)
        for parts in (("src", "launcher", "main.cpp"), ("src", "runtime", "present", "present_sdl.c")):
            self.assertIn('"stonekeep-recompiled")', read(*parts), parts)

    def test_the_folder_picker_is_translated(self):
        keys = ("Choose this folder", "No folders here.", "This folder cannot be read.", "Program folder",
                "Open the folder, then choose it. Controller: D-pad to move, A to open, B to cancel.",
                "No file picker was found. Install zenity or kdialog, or set STONEKEEP_FILE_CHOOSER=builtin.")
        for language in ("en", "pt-BR", "fr", "de"):
            rows = dict(line.split("\t", 1) for line in read("assets", "translations", f"{language}.interface.txt").splitlines()
                        if "\t" in line)
            for key in keys:
                self.assertIn(key, rows, (language, key))
                self.assertTrue(rows[key].strip(), (language, key))


class PackagingTests(unittest.TestCase):
    def test_release_names(self):
        release = json.loads(read("config", "release.json"))
        version = read("VERSION").strip()
        self.assertEqual(f"{release['asset_prefix']}-v{version}-{release['windows_suffix']}.zip",
                         "Stonekeep-Recompiled-v0.1.0-windows-x64.zip")
        self.assertEqual(f"{release['asset_prefix']}-v{version}-{release['linux_suffix']}.AppImage",
                         "Stonekeep-Recompiled-v0.1.0-x86_64.AppImage")
        self.assertIn("name=Stonekeep-Recompiled-v$version-x86_64", read("tools", "package-linux.sh"))

    def test_packages_exclude_the_players_data(self):
        linux = read("tools", "package-linux.sh")
        windows = read("tools", "package.ps1")
        for text in (linux, windows):
            names = re.search(r"forbidden_?[Nn]ames\s*=\s*'([^']+)'", text).group(1)
            for name in ("game", "user", "logs", "cache", "prepared", "savegame", r"sk\.exe"):
                self.assertIn(name, names)
            for extension in ("dmp", "pdb", "debug", "log", "ini", "sav"):
                self.assertRegex(text, r"[(|]%s[|)]" % extension)
            self.assertIn("DEBUG_SAULO", text)
        self.assertIn("max_glibc=2.31", linux)
        self.assertIn("objcopy --only-keep-debug", linux)

    def test_the_appimage_tools_are_pinned(self):
        baseline = read("patches", "appimage-runtime", "baseline.env")
        self.assertIn("RUNTIME_COMMIT=dd6cebedcbddde9c82f89b011e8e1d40b6e43868", baseline)
        self.assertIn("RUNTIME_SHA256=9e458da0e30e2dd06a206af0f345d98a872bf7c1ce69eba31d44e139488e4ab8", baseline)
        self.assertTrue((ROOT / "patches/appimage-runtime/0001-extract-and-run-when-fuse-fails.patch").is_file())
        self.assertIn("appimagetool_sha256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0",
                      read("tools", "package-linux.sh"))

    def test_apprun_starts_the_bundled_program(self):
        apprun = read("packaging", "linux", "AppRun")
        self.assertIn('exec "$here/usr/bin/stonekeep" "$@"', apprun)
        self.assertIn("usr/lib/compat", apprun)

    @unittest.skipUnless(sys.platform.startswith("linux"), "AppRun runs on Linux only")
    def test_apprun_adds_the_bundled_libstdcxx_only_for_older_hosts(self):
        with tempfile.TemporaryDirectory() as folder:
            app = Path(folder).resolve() / "App Dir"
            (app / "usr" / "bin").mkdir(parents=True)
            stub = app / "usr" / "bin" / "stonekeep"
            stub.write_text('#!/bin/sh\nprintf "%s|%s|%s" "$LD_LIBRARY_PATH" "$1" "$2"\n')
            stub.chmod(0o755)
            for needed, added in (("1", False), ("999999", True)):
                script = app / "AppRun"
                text = read("packaging", "linux", "AppRun").replace("@GLIBCXX_NEED@", needed).replace("@GCC_NEED@", needed)
                script.write_bytes(text.encode("utf-8"))
                script.chmod(0o755)
                out = subprocess.run([str(script), "a b", "--x"], capture_output=True, text=True, timeout=10, check=True,
                                     env={"PATH": os.environ["PATH"]}).stdout
                self.assertEqual((f"{app}/usr/lib/compat" if added else "") + "|a b|--x", out)


class ParityContractTests(unittest.TestCase):
    def test_the_contract_is_consistent_and_the_report_current(self):
        spec = importlib.util.spec_from_file_location("linux_parity_report", ROOT / "tools" / "linux_parity_report.py")
        report = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(report)
        contract = json.loads(read("tests", "feature_contract.json"))
        self.assertEqual(report.problems_of(contract), [])
        self.assertEqual(read("docs", "LINUX_PARITY.md"), report.render(contract))

    def test_steam_deck_is_not_called_validated(self):
        contract = json.loads(read("tests", "feature_contract.json"))
        deck = next(f for f in contract["features"] if f["id"] == "steam-deck")
        self.assertNotIn(deck["linux"]["status"], ("RUNTIME VERIFIED", "HEADLESS PASS"))

    def test_the_docs_call_linux_and_the_deck_experimental(self):
        readme = read("README.md")
        for badge in ("Linux%20x86__64-experimental", "Steam%20Deck-experimental"):
            self.assertIn(badge, readme)
        for parts in (("README.md",), ("docs", "LINUX.md"), ("docs", "RELEASE_NOTES_v0.1.0.md"),
                      ("packaging", "README-linux.txt")):
            text = read(*parts)
            self.assertIn("xperimental", text, parts)
            self.assertNotRegex(text, r"(?i)(validated|verified|tested) on (a |the )?steam deck", parts)
            self.assertNotRegex(text, r"(?i)steam deck (support )?(is |was )?(validated|verified|fully supported)", parts)


if __name__ == "__main__":
    unittest.main()
