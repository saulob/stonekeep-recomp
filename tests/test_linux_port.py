"""The Linux port's build, packaging and parity contract, checked from the sources (no build, no window)."""
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from source_text import SourceText

ROOT = Path(__file__).resolve().parent.parent


COMPONENT_ID = "io.github.saulob.stonekeep_recompiled"
DESKTOP_ENTRY = COMPONENT_ID + ".desktop"
APPDATA = COMPONENT_ID + ".appdata.xml"


def read(*parts):
    return SourceText((ROOT.joinpath(*parts)).read_bytes().decode("utf-8").replace("\r\n", "\n"), "/".join(map(str, parts)))


CMAKE = read("CMakeLists.txt")


class BuildTests(unittest.TestCase):
    def test_no_build_bakes_the_source_folder_into_file_names(self):
        self.assertIn('"-ffile-prefix-map=${CMAKE_SOURCE_DIR}=."', CMAKE)
        self.assertIn('"$<$<COMPILE_LANGUAGE:C,CXX>:-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=>"', CMAKE)
        windows = CMAKE.split('"-ffile-prefix-map=${CMAKE_SOURCE_DIR}=."', 1)[1].split("endif()", 1)[0]
        self.assertIn("else()", windows)
        self.assertIn("-fmacro-prefix-map", windows.split("else()", 1)[1])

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
        # The update helper is a Windows program; Linux replaces the AppImage itself.
        windows_only = {"update_helper", "stonekeep_update_helper_tests"}
        # melee_flow runs the code lifted from the original executable: a research test, outside the self-contained presets.
        manifest = json.loads(read("tools", "test_groups.json"))
        research = set(manifest["research"]["melee_flow"]["tests"])
        # The real-data groups run only when their focus or name is asked for.
        research.update(test for group in manifest["groups"] if group.get("real_data") for test in group.get("tests", ()))
        names = [name for name in names if name not in research]
        for preset in json.loads(read("CMakePresets.json"))["testPresets"]:
            pattern = re.compile(preset["filter"]["include"]["name"])
            skipped = windows_only if preset["name"].startswith("linux") else set()
            self.assertEqual([], [name for name in names if not pattern.search(name) and name not in skipped], preset["name"])
        programs = re.findall(r"add_executable\((stonekeep_\w+_tests)\b", CMAKE) + ["stonekeep_nav_evidence"]
        self_contained = {target for group in manifest["groups"] if not group.get("real_data") for target in group.get("targets", ())}
        opt_in = {target for group in manifest["groups"] if group.get("real_data") for target in group.get("targets", ())} - self_contained
        programs = [program for program in programs if "$" not in program and program not in opt_in]
        for preset in json.loads(read("CMakePresets.json"))["buildPresets"]:
            if preset["name"].endswith("-tests"):
                skipped = windows_only if preset["name"].startswith("linux") else set()
                self.assertEqual([], sorted(set(programs) - set(preset["targets"]) - skipped), preset["name"])

    @unittest.skipUnless(sys.platform.startswith("linux"), "build.sh runs on Linux")
    def test_the_lift_takes_the_executable_the_catalog_accepts(self):
        script = read("tools", "build.sh")
        functions = script[script.index("lift_hashes() {"):script.index("if ((skip_lift)); then")]
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            files = {"install/CD/DATA/SK.EXE": b"own executable", "install/PATCH/SK_V12.EXE": b"the 1.2 executable"}
            for name, content in files.items():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(content)
            (root / "config").mkdir()
            digest = hashlib.sha256(b"the 1.2 executable").hexdigest()
            (root / "config" / "game_versions.ini").write_text(f"[t]\nexe_sha256 = 00\ncode_sha256 = {digest}\n")
            run = subprocess.run(["bash", "-c", 'set -euo pipefail; root=$1\n' + functions + 'find_sk_exe "$1/install"',
                                  "bash", temp], capture_output=True, text=True, timeout=30)
            self.assertEqual(0, run.returncode, run.stderr)
            self.assertEqual(str(root / "install" / "PATCH" / "SK_V12.EXE"), run.stdout.strip())

    def test_the_linux_scripts_share_one_python_environment(self):
        for name in ("build.sh", "test.sh"):
            script = read("tools", name)
            self.assertIn('. "$root/tools/_linux_env.sh"', script, name)
            self.assertNotRegex(script, r'python3 (-\S+ )*"?\$root', name)
            self.assertNotIn("/opt/stonekeep-test/", script, name)
        self.assertIn('"$root/tools/build.sh" --release --skip-lift', read("tools", "package-linux.sh"))
        self.assertIn("bash tools/package-linux.sh", read("tools", "package-release-linux.sh"))
        self.assertIn("tools/package-release-linux.sh", read("tools", "package-release.ps1"))
        self.assertIn("\nprefix=/opt/stonekeep-test\n", read("packaging", "linux", "test-deps.sh"))
        self.assertIn("${STONEKEEP_TEST_DEPS:-/opt/stonekeep-test}", read("tools", "_linux_env.sh"))

    def test_the_linux_entry_scripts_enter_ub_run_in_the_shared_distribution(self):
        entering = ('[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run '
                    '--project stonekeep --config %s -- bash "$0" "$@"')
        for name, config in (("test.sh", "test"), ("build.sh", "dev"), ("package-linux.sh", "release"),
                             ("package-release-linux.sh", "release"), ("import-appimage-runtime.sh", "release")):
            self.assertIn("\nset -euo pipefail\n" + entering % config + "\n", read("tools", name), name)
        self.assertIn("mirror=${STONEKEEP_WSL_BUILD_DIR:-${UB_WORK:-", read("tools", "package-release-linux.sh"))
        self.assertIn("[string]$WslDistro = 'UbuntuBuild'", read("tools", "package-release.ps1"))
        self.assertIn("else { 'UbuntuBuild' }", read("tools", "_common.ps1"))
        for name in ("build-appimage-runtime.sh", "package-linux.sh", "fetch-soundfont.sh"):
            self.assertIn("UB_DL_CACHE", read("tools", name), name)
        for name in ("build-appimage-runtime.sh", "import-appimage-runtime.sh"):
            self.assertIn("UB_RUNTIME_STORE", read("tools", name), name)

    @unittest.skipUnless(sys.platform.startswith("linux"), "build.sh runs on Linux")
    def test_the_lift_runs_on_the_prepared_python_without_any_setup(self):
        def stub(path, body):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("#!/bin/sh\n" + body + "\n")
            path.chmod(0o755)

        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            for name in ("build.sh", "_linux_env.sh"):
                (root / "tools").mkdir(exist_ok=True)
                (root / "tools" / name).write_bytes(read("tools", name).encode("utf-8"))
            (root / "game").mkdir()
            (root / "game" / "SK.EXE").write_bytes(b"the 1.2 executable")
            (root / "config").mkdir()
            digest = hashlib.sha256(b"the 1.2 executable").hexdigest()
            (root / "config" / "game_versions.ini").write_text(f"[t]\nexe_sha256 = 00\ncode_sha256 = {digest}\n")
            for tool in ("clang", "clang++", "cmake", "ninja", "pkg-config", "glslangValidator"):
                stub(root / "bin" / tool, "exit 0")
            stub(root / "bin" / "python3", "exit 1")
            stub(root / "deps" / "venv" / "bin" / "python", 'echo "prepared $*" >> "$SK_CALLS"')
            stub(root / "own", 'echo "own $*" >> "$SK_CALLS"')
            calls = root / "calls"
            env = {"PATH": f"{root}/bin:/usr/bin:/bin", "STONEKEEP_TEST_DEPS": str(root / "deps"), "SK_CALLS": str(calls),
                   "UB_RUN_ID": "test"}
            for override, expected in (({}, "prepared"), ({"STONEKEEP_RESEARCH_PYTHON": str(root / "own")}, "own")):
                calls.write_text("")
                run = subprocess.run(["bash", str(root / "tools" / "build.sh"), "--game", str(root / "game")],
                                     env={**env, **override}, capture_output=True, text=True, timeout=30)
                self.assertIn("did not produce recomp_dispatch.c", run.stderr)
                lines = calls.read_text().splitlines()
                self.assertEqual(f"{expected} -c import capstone, pefile", lines[0])
                self.assertTrue(lines[1].startswith(f"{expected} {root}/tools/run_lift.py --exe "), lines)
            run = subprocess.run(["bash", str(root / "tools" / "build.sh"), "--game", str(root / "game")],
                                 env={**env, "STONEKEEP_TEST_DEPS": str(root / "none")}, capture_output=True, text=True,
                                 timeout=30)
            self.assertNotEqual(0, run.returncode)
            self.assertIn("python3 lacks capstone or pefile", run.stderr)

    def test_the_build_and_test_scripts_never_start_the_game_by_themselves(self):
        build = read("tools", "build.sh")
        self.assertIn("((run)) || exit 0", build)
        self.assertIn("jobs > 4", build)
        test = read("tools", "test.sh")
        self.assertNotIn("stonekeep --", test.replace("--project stonekeep --config", ""))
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
        desktop = read("packaging", "linux", DESKTOP_ENTRY)
        self.assertIn("StartupWMClass=stonekeep-recompiled", desktop)
        self.assertIn("Icon=stonekeep-recompiled", desktop)
        for parts in (("src", "launcher", "main.cpp"), ("src", "runtime", "present", "present_sdl.c")):
            self.assertIn('"stonekeep-recompiled")', read(*parts), parts)

    def test_the_folder_picker_is_translated(self):
        keys = ("Choose this folder", "No folders here.", "This folder cannot be read.", "Program folder",
                "Import Game File", "Import Game Folder", "Select your Stonekeep game file", "Stonekeep game files",
                "No matching files or folders here.", "Choose the file. Controller: D-pad to move, A to choose, B to cancel.",
                "Open the folder, then choose it. Controller: D-pad to move, A to open, B to cancel.",
                "No file picker was found. Install zenity or kdialog, or set STONEKEEP_FILE_CHOOSER=builtin.")
        for language in ("en", "pt-BR"):
            rows = dict(line.split("\t", 1) for line in read("assets", "translations", f"{language}.interface.txt").splitlines()
                        if "\t" in line)
            for key in keys:
                self.assertIn(key, rows, (language, key))
                self.assertTrue(rows[key].strip(), (language, key))

    def test_the_launcher_names_the_linux_renderer_on_linux(self):
        pages = read("src", "launcher", "launcher_pages.cpp")
        windows, _, linux = pages.partition("#else\n#define SK_GPU_API")
        linux = linux.partition("#endif")[0]
        self.assertIn('#define SK_GPU_API "Direct3D 11"', windows)
        self.assertNotIn("Direct3D", linux)
        self.assertNotIn("Windows", linux)
        self.assertNotIn("Needs Direct3D 11", pages)
        keys = ("No Vulkan graphics card was found: the game draws with the SDL renderer.",
                "Vulkan through SDL3 (the original 320x200 picture, scaled)",
                "Catmull-Rom. Off shows the player's own picture through the Filter. Needs Vulkan.",
                "interface and anything else the game draws are shown as it draws them. Needs Vulkan; Original is used "
                "when it cannot run.",
                "the 1995 DOS game runs as native x86_64 code on Linux, presented with Vulkan through SDL3.")
        for language in ("en", "pt-BR"):
            rows = dict(line.split("\t", 1) for line in read("assets", "translations", f"{language}.interface.txt").splitlines()
                        if "\t" in line)
            for key in keys:
                found = [text for english, text in rows.items() if english == key or english.endswith(key) or key in english]
                self.assertEqual(1, len(found), (language, key))
                self.assertTrue(found[0].strip(), (language, key))
                self.assertNotIn("Direct3D", found[0], (language, key))


class PackagingTests(unittest.TestCase):
    SCRIPTS = sorted(p for folder in ("tools", "packaging", "server") for p in (ROOT / folder).rglob("*.ps1")
                     if "node_modules" not in p.parts)

    def test_no_script_interpolates_a_variable_followed_by_a_colon(self):
        scopes = {"env", "script", "global", "local", "using", "private", "variable", "function", "alias"}
        string = re.compile(r'"(?:[^"`]|`.)*"')
        scoped = re.compile(r"\$([A-Za-z_]\w*):(?!:)")
        for script in self.SCRIPTS:
            for number, line in enumerate(read(script.relative_to(ROOT)).split("\n"), 1):
                for text in string.findall(line):
                    for name in scoped.findall(text):
                        self.assertIn(name.lower(), scopes, f"{script.name}:{number}: write ${{{name}}}:")

    def test_every_powershell_script_parses(self):
        shell = shutil.which("pwsh")
        if not shell:
            self.skipTest("PowerShell 7 is not installed")
        check = ("$failed = 0; foreach ($f in ($env:SK_PS_SCRIPTS -split \"`n\")) { $t = $null; $e = $null; "
                 "[void][System.Management.Automation.Language.Parser]::ParseFile($f, [ref]$t, [ref]$e); "
                 "foreach ($x in $e) { $failed++; \"${f}:$($x.Extent.StartLineNumber): $($x.Message)\" } }; exit $failed")
        env = dict(os.environ, SK_PS_SCRIPTS="\n".join(map(str, self.SCRIPTS)))
        run = subprocess.run([shell, "-NoProfile", "-NonInteractive", "-Command", check], env=env,
                             capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertGreater(len(self.SCRIPTS), 5)

    def test_the_files_the_appimage_copies_have_lf_endings(self):
        for path in (*(ROOT / "packaging" / "linux").iterdir(), ROOT / "packaging" / "README-linux.txt"):
            self.assertNotIn(b"\r", path.read_bytes(), path.name)

    def test_release_names(self):
        release = json.loads(read("config", "release.json"))
        version = read("VERSION").strip()
        self.assertEqual(f"{release['asset_prefix']}-v{version}-{release['windows_suffix']}.zip",
                         "Stonekeep-Recompiled-v0.1.3-windows-x64.zip")
        self.assertEqual(f"{release['asset_prefix']}-v{version}-{release['linux_suffix']}.AppImage",
                         "Stonekeep-Recompiled-v0.1.3-x86_64.AppImage")
        self.assertIn("name=Stonekeep-Recompiled-v$version-x86_64", read("tools", "package-linux.sh"))

    def test_the_appimage_carries_validated_appstream_metadata(self):
        metainfo = read("packaging", "linux", APPDATA)
        self.assertRegex(COMPONENT_ID, r"^[a-z0-9_]+(\.[a-z0-9_]+){2,}$")
        self.assertIn(f"<id>{COMPONENT_ID}</id>", metainfo)
        self.assertIn(f'<launchable type="desktop-id">{DESKTOP_ENTRY}</launchable>', metainfo)
        self.assertNotIn("<supports>", metainfo)
        self.assertIn("<project_license>MIT</project_license>", metainfo)
        self.assertIn('<release version="@VERSION@" date="@DATE@"/>', metainfo)
        self.assertIn("https://github.com/saulob/stonekeep-recomp", metainfo)
        self.assertNotIn("Verified", metainfo)
        linux = read("tools", "package-linux.sh")
        self.assertIn(f"component_id={COMPONENT_ID}\n", linux)
        self.assertIn("desktop_file=$component_id.desktop", linux)
        self.assertIn("metainfo=usr/share/metainfo/$component_id.appdata.xml", linux)
        self.assertIn('appstreamcli validate --no-net "$appdir/$metainfo"', linux)
        self.assertIn('"$metainfo" usr/bin/stonekeep', linux)

    def test_appstreamcli_reports_nothing_on_the_packaged_metadata(self):
        tool = shutil.which("appstreamcli")
        if not tool:
            self.skipTest("appstreamcli is not installed")
        with tempfile.TemporaryDirectory(prefix="sk-appstream-") as folder:
            applications, metainfo = Path(folder, "usr/share/applications"), Path(folder, "usr/share/metainfo")
            applications.mkdir(parents=True)
            metainfo.mkdir(parents=True)
            shutil.copy(ROOT / "packaging" / "linux" / DESKTOP_ENTRY, applications)
            filled = read("packaging", "linux", APPDATA).replace("@VERSION@", read("VERSION").strip()).replace("@DATE@", "2026-01-01")
            (metainfo / APPDATA).write_text(filled, encoding="utf-8")
            for command in (["validate", "--no-net", str(metainfo / APPDATA)], ["validate-tree", "--no-net", folder]):
                run = subprocess.run([tool, *command], capture_output=True, text=True, timeout=60)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertNotRegex(run.stdout, r"(?m)^\s*[EWI]: ")

    def test_both_packages_carry_every_licence_the_notices_name(self):
        self.assertTrue((ROOT / "third_party" / "trg-launcher" / "LICENSE").is_file())
        notices = read("packaging", "licenses", "THIRD-PARTY-NOTICES.txt")
        self.assertNotIn("in the source tree", notices)
        for name in ("NOTICE.txt", "TRG-Launcher/LICENSE", "pcrecomp/LICENSE", "Dear-ImGui/LICENSE.txt", "nanosvg/LICENSE.txt"):
            self.assertIn(name, notices)
        linux = read("tools", "package-linux.sh")
        windows = read("tools", "package.ps1")
        self.assertIn('install -m644 NOTICE "$licenses/NOTICE.txt"', linux)
        self.assertIn("[TRG-Launcher]=third_party/trg-launcher/LICENSE", linux)
        self.assertIn("'licenses\\NOTICE.txt'", windows)
        self.assertIn("@('TRG-Launcher', 'third_party\\trg-launcher\\LICENSE')", windows)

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
            self.assertIn("Decomp_Downloads", text)
        self.assertIn("utf16_pattern", linux)
        self.assertRegex(linux, r'grep -a -q -P -- "\$\{patterns\[\$i\]\}"')
        self.assertIn("[Text.Encoding]::Unicode.GetBytes($text)", windows)
        self.assertIn("foreach ($needle in $localNeedles)", windows)
        self.assertIn("max_glibc=2.31", linux)
        self.assertIn("objcopy --only-keep-debug", linux)

    def test_both_packages_keep_debug_information_outside(self):
        linux = read("tools", "package-linux.sh")
        windows = read("tools", "package.ps1")
        self.assertIn('objcopy --strip-debug', linux)
        self.assertIn("& $objcopy --strip-debug $binary", windows)
        self.assertIn("$builtBinaries = $release.program, 'libfluidsynth-3.dll', 'libnukedopl3.dll'", windows)
        self.assertIn('$symbols = Join-Path $dist "$name-symbols"', windows)
        self.assertIn("$text.Contains('.debug_info')", windows)

    def test_pending_work_is_read_past_the_glob_check(self):
        linux = read("tools", "package-linux.sh")
        windows = read("tools", "package.ps1")
        self.assertIn('ninja -C "$build_dir" build.ninja', linux)
        self.assertIn('ninja -C "$build_dir" -f "$manifest" -n stonekeep', linux)
        self.assertIn("& $ninja -C $buildDir build.ninja", windows)
        self.assertIn("& $ninja -C $buildDir -f $manifest -n stonekeep trg-updater", windows)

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
        self.assertIn("platforms-Windows%20%7C%20Linux%20experimental%20%7C%20Steam%20Deck%20experimental", readme)
        self.assertNotRegex(readme, r"(?i)deck(%20|-)verified|virustotal-(clean|passed|0)")
        for parts in (("README.md",), ("docs", "LINUX.md"), ("docs", "RELEASE_NOTES_v0.1.0.md"), ("docs", "RELEASE_NOTES_v0.1.1.md"), ("docs", "RELEASE_NOTES_v0.1.2.md"), ("docs", "RELEASE_NOTES_v0.1.3.md"),
                      ("packaging", "README-linux.txt")):
            text = read(*parts)
            self.assertIn("xperimental", text, parts)
            self.assertNotRegex(text, r"(?i)(validated|verified|tested) on (a |the )?steam deck", parts)
            self.assertNotRegex(text, r"(?i)steam deck (support )?(is |was )?(validated|verified|fully supported)", parts)


if __name__ == "__main__":
    unittest.main()
