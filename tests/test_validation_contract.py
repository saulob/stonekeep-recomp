"""The terminal experience of the test runners: one compact run area with logs per run, on Windows and on Linux.

What proves it: both runners wrap themselves in a validation run, each Windows option has its Linux option, the Linux step of a full
Windows run is the full Linux runner, the markers one side prints are the ones the other reads, and the new files hold no foreign
project names (personal paths are checked for every test file by test_self_contained)."""
import json
import re
import unittest
from pathlib import Path

from source_text import SourceText

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
FOREIGN = re.compile(r"dragon|\bdcp\b|DCP_|android|\bapk\b|gradle|zipalign", re.I)
NEW_FILES = ("tools/_validation.ps1", "tools/_validation.sh", "tools/_test_runner.ps1", "tools/test.ps1", "tools/test.sh",
             "tests/test_runner_tests.ps1", "tests/progress_script_tests.ps1", "tests/validation_tests.ps1", "tests/validation_sh_tests.sh")
OPTIONS = {"Full": "--full", "FullSequential": "--full-sequential", "List": "--list", "Focus": "--focus", "Groups": "--groups",
           "NavigationOnly": "--navigation", "LocalizationOnly": "--localization", "BugReportOnly": "--bug-report",
           "SaveEditorOnly": "--save-editor", "NoClipOnly": "--noclip", "UpdaterOnly": "--updater", "PlatformOnly": "--platform",
           "UpdaterUI": "--updater-ui", "Scenario": "--scenario", "SceneParity": "--scene-parity", "EditionsRoot": "--editions", "OriginalReleases": "--releases",
           "ResearchGame": "--research-game", "SceneCaptures": "--scene-captures", "AudioBlocks": "--audio-blocks", "Jobs": "--jobs"}


def read(path):
    return SourceText((ROOT / path).read_text(encoding="utf-8"), path)


class ValidationContractTests(unittest.TestCase):
    def test_every_windows_option_has_its_linux_option(self):
        ps, sh = read("tools/test.ps1"), read("tools/test.sh")
        declared = set(re.findall(r"^\s+\[(?:switch|string|int|ValidateSet\([^\]]*\)\]\s*\[string)\]\$(\w+)", ps, re.M))
        windows_only = {"SkipLinux", "WithLinux", "BootGamePath", "BootExecutable", "Verbose"}
        self.assertEqual(declared - windows_only - set(OPTIONS), set(), "a Windows option without a Linux twin in this table")
        for name, option in OPTIONS.items():
            self.assertIn("$" + name, ps, name)
            self.assertIn(option + ")", sh, option)
        self.assertIn("--verbose)", sh)

    def test_both_runners_wrap_themselves_in_a_validation_run_unless_a_run_already_owns_them(self):
        ps, sh = read("tools/test.ps1"), read("tools/test.sh")
        self.assertRegex(ps, r"Invoke-CompactScript \$PSCommandPath \$PSBoundParameters")
        self.assertRegex(ps, r"\$env:STONEKEEP_VALIDATION_CHILD -or \$env:CI -or \$showVerbose")
        self.assertIn("validation_start", sh)
        self.assertRegex(sh, r"-z \$\{STONEKEEP_VALIDATION_CHILD:-\} && -z \$\{CI:-\}")
        self.assertRegex(sh, r"validation_step LINUX 'Tests' \"\$step_limit\" tests\.log")

    def test_only_the_edition_matrix_gets_a_longer_linux_limit_and_its_own_timeout_fires_first(self):
        sh, matrix = read("tools/test.sh"), read("tools/edition_matrix.py")
        editions, others = map(int, re.search(r"editions_limit=(\d+) step_limit=(\d+)", sh).groups())
        margin = re.search(r"\[\[ -z \$editions_root \]\] \|\| step_limit=\$\(\(editions_limit \+ (\d+)\)\)", sh)
        self.assertEqual(others, 3600)
        self.assertEqual(editions, 18000)
        self.assertGreater(int(margin.group(1)), 0)
        self.assertIn('timeout "$editions_limit" "$python" -B "$root/tools/edition_matrix.py"', sh)
        self.assertIn('"--timeout", type=int, default=900', matrix)
        self.assertIn("max(timeout, 1800)", matrix)

    def test_the_full_windows_run_ends_with_the_full_linux_runner_and_only_there(self):
        ps = read("tools/test.ps1")
        self.assertEqual(len(re.findall(r"function New-LinuxStep", ps)), 1)
        self.assertIn("bash tools/test.sh $option --jobs $workers", ps)
        self.assertIn("$option = if ($Sequential) { '--full-sequential' } else { '--full' }", ps)
        self.assertIn("skipped with -SkipLinux", ps)
        self.assertEqual(len(re.findall(r"New-LinuxStep", ps)), 2, "defined once, used once")
        self.assertIn("$runLinux = [bool]($Full -or $FullSequential -or $WithLinux)", ps)

    def test_the_markers_one_side_prints_are_the_ones_the_other_reads(self):
        sh, ps = read("tools/test.sh"), read("tools/_validation.ps1") + read("tools/_test_runner.ps1")
        self.assertIn("LINUX-STEP|%s|ms=%s", sh)
        self.assertIn("LINUX-STEP|%s|FAIL|exit=%s|ms=%s", sh)
        self.assertIn("LINUX-GATE|FAIL|", sh)
        self.assertRegex(ps, r"LINUX-STEP\\\|")
        for marker in ("@@stonekeep-plan", "@@stonekeep-running", "@@stonekeep-result", "@@stonekeep-extra"):
            self.assertIn(marker, ps, marker)
        self.assertNotIn("@@dcp-", ps)

    def test_the_new_test_scripts_are_groups_of_the_suite(self):
        manifest = json.loads(read("tools/test_groups.json"))
        groups = {group["name"]: group for group in manifest["groups"]}
        for name, path, platform in (("test-runner", "tests/test_runner_tests.ps1", "windows"),
                                     ("test-progress", "tests/progress_script_tests.ps1", "windows"),
                                     ("test-validation", "tests/validation_tests.ps1", "windows"),
                                     ("test-validation-sh", "tests/validation_sh_tests.sh", "linux")):
            self.assertEqual(groups[name]["kind"], "script", name)
            self.assertEqual(groups[name][platform], [path], name)
            self.assertEqual(groups[name]["platforms"], [platform], name)
            self.assertTrue((ROOT / path).is_file(), path)
            self.assertIn(name, manifest["focus"]["test-infra"])

    def test_the_runs_keep_their_logs_in_one_folder_that_git_ignores(self):
        self.assertIn("validation", read("tools/_validation.ps1"))
        self.assertIn("build/logs/validation", read("docs/TESTING.md").replace("\\", "/"))
        ignored = read(".gitignore").replace("\\", "/")
        self.assertRegex(ignored, r"(?m)^/?build/?\s*$|build/logs")

    def test_no_foreign_project_name_came_with_the_port(self):
        for path in NEW_FILES:
            text = read(path)
            self.assertIsNone(FOREIGN.search(text), path + ": " + str(FOREIGN.search(text)))


if __name__ == "__main__":
    unittest.main()
