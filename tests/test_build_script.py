import os
import re
import shutil
import subprocess
import tempfile
import unittest

from source_text import SourceText

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def script():
    with open(os.path.join(ROOT, "tools", "build.ps1"), encoding="utf-8") as handle:
        return SourceText(handle.read(), "tools/build.ps1")


class BuildScriptTests(unittest.TestCase):
    def parameter_names(self):
        block = script()[script().index("param("):]
        block = block[:block.index("\n)")]
        return {name.lower() for name in re.findall(r"\$(\w+)\s*(?:=|,|$)", block, re.M)}

    def test_no_variable_shadows_a_parameter(self):
        text = script()
        body = text[text.index("\n)") + 2:]
        assigned = set()
        for match in re.finditer(r"foreach\s*\(\s*\$(\w+)\s+in|^\s*\$(\w+)\s*=", body, re.M):
            assigned.add((match.group(1) or match.group(2)).lower())
        clash = self.parameter_names() & assigned
        self.assertFalse(clash, "case-insensitive clash with parameters: %s" % sorted(clash))

    def test_one_product_and_run_starts_it(self):
        text = script()
        self.assertNotIn("$Target", text)
        self.assertNotIn("stonekeep_launcher", text)
        self.assertIn("'stonekeep.exe'", text[text.index("$game = Join-Path") - 10:text.index("$game = Join-Path") + 120])

    def test_tools_build_script_is_the_only_one(self):
        self.assertFalse(os.path.exists(os.path.join(ROOT, "build.ps1")))
        text = script()
        self.assertNotIn("@args", text)
        self.assertIn("_common.ps1", text)

    def test_paths_come_from_the_script_location_not_the_working_directory(self):
        self.assertNotIn("Set-Location", script())
        self.assertNotIn("Get-Location", script())
        with open(os.path.join(ROOT, "tools", "_common.ps1"), encoding="utf-8") as handle:
            self.assertIn("$PSScriptRoot", SourceText(handle.read(), "tools/_common.ps1"))

    def test_clean_is_limited_to_the_selected_build_directory(self):
        text = script()
        step = text[text.index("if ($Clean) {"):]
        step = step[:step.index("\n    }")]
        self.assertIn("Remove-BuildOutput $script:BuildDir", step)
        for kept in ("StageDir", "StampFile", "GenDir"):
            self.assertNotIn(kept, step)

    def test_release_and_development_use_separate_build_directories(self):
        text = script()
        self.assertIn("cmake\\clang64$script:ConfigSuffix", text)
        self.assertIn("'Release' { '-release' }", text)

    def test_run_waits_and_returns_the_exit_code(self):
        text = script()
        self.assertIn("-Wait -PassThru", text)
        self.assertIn("$exitCode = Start-Game $game", text)

    def test_a_built_dll_is_never_also_staged_from_msys2(self):
        text = script()
        self.assertIn("$built -notcontains $name.ToLowerInvariant()", text)
        self.assertIn("Get-RuntimeDlls $executables $builtDlls", text)

    def test_headless_tests_reuse_a_configured_build_directory(self):
        with open(os.path.join(ROOT, "tools", "test.ps1"), encoding="utf-8") as handle:
            text = handle.read()
        self.assertEqual(1, text.count("& cmake --preset windows-clang64-tests"))
        # Every build goes through Build-TestTargets, which configures first; -UpdaterUI builds inside Invoke-UpdaterUi.
        step = r"& cmake --build --preset windows-clang64-tests\b"
        function = re.search(r"function Build-TestTargets.*?\n}\n", text, re.S)
        self.assertIsNotNone(function)
        builds = list(re.finditer(step, text))
        self.assertGreaterEqual(len(builds), 2)
        for build in builds:
            self.assertTrue(function.start() < build.start() < function.end(), "a build outside Build-TestTargets")
        self.assertTrue(function.group(0).split("\n", 1)[1].lstrip().startswith("Initialize-TestBuild"))
        with open(os.path.join(ROOT, "tools", "_updater_ui.ps1"), encoding="utf-8") as handle:
            helper = handle.read()
        self.assertIn("& cmake --build --preset windows-clang64-tests --parallel 2 ", helper)
        self.assertNotIn("& cmake --preset", helper)


class CopyIfChangedTests(unittest.TestCase):
    def run_copy(self, folder, source, destination):
        common = os.path.join(ROOT, "tools", "_common.ps1")
        command = ". '%s'; if (Copy-IfChanged '%s' '%s') { 'copied' } else { 'current' }" % (common, source, destination)
        shell = shutil.which("pwsh")
        if not shell:
            self.skipTest("pwsh not available")
        result = subprocess.run([shell, "-NoProfile", "-Command", command], capture_output=True, text=True, timeout=60, cwd=folder)
        self.assertEqual(0, result.returncode, result.stderr)
        return result.stdout.strip().splitlines()[-1]

    def test_identical_files_are_not_copied_and_changed_ones_are(self):
        with tempfile.TemporaryDirectory() as folder:
            source = os.path.join(folder, "source.bin")
            destination = os.path.join(folder, "destination.bin")
            with open(source, "wb") as handle:
                handle.write(b"aaaa")
            self.assertEqual("copied", self.run_copy(folder, source, destination))
            self.assertEqual("current", self.run_copy(folder, source, destination))
            with open(destination, "wb") as handle:
                handle.write(b"bbbb")
            os.utime(destination, (os.path.getatime(source), os.path.getmtime(source)))
            self.assertEqual("copied", self.run_copy(folder, source, destination))
            with open(destination, "rb") as handle:
                self.assertEqual(b"aaaa", handle.read())
            with open(source, "wb") as handle:
                handle.write(b"cc")
            self.assertEqual("copied", self.run_copy(folder, source, destination))


if __name__ == "__main__":
    unittest.main()
