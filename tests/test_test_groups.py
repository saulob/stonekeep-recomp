"""tools/test_groups.json is the one list of automatic tests that tools/test.ps1 and tools/test.sh both run."""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import test_groups as helper  # noqa: E402

MANIFEST = helper.load()
PRESETS = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
CMAKE = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
WORKERS_PER_AGENT = 4


def preset_tests(preset):
    for entry in PRESETS["testPresets"]:
        if entry["name"] == preset:
            return set(re.fullmatch(r"\^\((.*)\)\$", entry["filter"]["include"]["name"]).group(1).split("|"))
    raise AssertionError(preset)


def ctest_groups(platform):
    return {test for group in helper.select(MANIFEST, platform) if group["kind"] == "ctest" for test in group["tests"]}


class ManifestTests(unittest.TestCase):
    def test_every_test_and_test_file_is_classified(self):
        self.assertEqual(helper.problems(MANIFEST), [])

    def test_the_test_presets_run_exactly_the_self_contained_ctest_groups(self):
        self.assertEqual(preset_tests("windows-clang64-tests"), ctest_groups("windows"))
        self.assertEqual(preset_tests("linux-clang-tests"), ctest_groups("linux"))

    def test_the_two_platforms_differ_only_by_declared_platforms(self):
        windows = {group["name"] for group in helper.select(MANIFEST, "windows")}
        linux = {group["name"] for group in helper.select(MANIFEST, "linux")}
        declared = {group["name"] for group in MANIFEST["groups"] if "platforms" in group}
        self.assertEqual(windows ^ linux, declared)
        self.assertEqual(declared, {"update_helper", "test-runner", "test-progress", "test-validation", "test-validation-sh"})

    def test_at_most_four_lanes_so_a_run_never_exceeds_the_workers_one_agent_may_use(self):
        lanes = {group["lane"] for group in MANIFEST["groups"]}
        self.assertEqual(lanes, {"main", "b", "c", "d"})
        self.assertLessEqual(len(lanes), WORKERS_PER_AGENT)

    def test_every_group_target_is_a_target_of_the_build(self):
        declared = set(re.findall(r"add_(?:executable|library)\(\s*(\w+)", CMAKE)) | set(re.findall(r"add_custom_target\(\s*(\w+)", CMAKE))
        loop = re.search(r"foreach\(audio_test ([\w ]+)\)", CMAKE)
        declared |= {"stonekeep_%s_tests" % name for name in loop.group(1).split()}
        for group in MANIFEST["groups"]:
            for target in group.get("targets", ()):
                self.assertIn(target, declared, group["name"])

    def test_every_focus_has_members_and_the_default_is_one_of_them(self):
        for name, members in MANIFEST["focus"].items():
            self.assertTrue(members, name)
        self.assertIn(MANIFEST["default_focus"], MANIFEST["focus"])

    def test_the_quick_checks_run_in_every_focus(self):
        always = [group["name"] for group in MANIFEST["groups"] if group.get("always")]
        self.assertIn("git-diff-check", always)
        for focus in MANIFEST["focus"]:
            names = {group["name"] for group in helper.select(MANIFEST, "linux", focus=focus)}
            self.assertTrue(set(always) <= names, focus)

    def test_a_named_group_that_does_not_exist_stops_the_run(self):
        with self.assertRaises(SystemExit):
            helper.select(MANIFEST, "linux", names=["no-such-group"])
        with self.assertRaises(SystemExit):
            helper.select(MANIFEST, "linux", focus="no-such-focus")

    def test_the_research_tests_are_never_part_of_a_group(self):
        research = MANIFEST["research"]
        self.assertTrue(research["checks"])
        grouped = {test for group in MANIFEST["groups"] for test in group.get("tests", ())}
        self.assertEqual(set(research["melee_flow"]["tests"]) & grouped, set())

    def test_the_registered_names_follow_the_audio_foreach(self):
        text = "add_test(NAME a COMMAND x)\nforeach(t IN ITEMS b c)\n  add_test(NAME ${t} COMMAND y)\nendforeach()\n"
        self.assertTrue({"a"} <= helper.ctest_names_in_cmake(text))


class HistoryTests(unittest.TestCase):
    def test_the_estimate_is_the_median_of_the_own_mode_then_any_mode_then_the_nominal(self):
        data = {"schema": 1, "groups": {"linux|full|g": [{"seconds": 10}, {"seconds": 30}, {"seconds": 20}],
                                        "linux|focus|h": [{"seconds": 5}]}, "runs": {}}
        self.assertEqual(helper.estimate(data, "linux", "full", "g", 99), (20.0, True, 20.0))
        self.assertEqual(helper.estimate(data, "linux", "focus", "g", 99)[:2], (20.0, False))
        self.assertEqual(helper.estimate(data, "linux", "focus", "other", 7)[:2], (7.0, False))

    def test_only_the_last_eight_samples_are_kept(self):
        table = {}
        for number in range(12):
            helper.append_sample(table, "k", {"seconds": number})
        self.assertEqual([sample["seconds"] for sample in table["k"]], list(range(4, 12)))

    def test_the_history_round_trips_and_a_newer_schema_is_never_overwritten(self):
        with tempfile.TemporaryDirectory(prefix="Histórico de testes ") as folder:
            path = os.path.join(folder, "sub", "timings.json")
            data, writable = helper.read_history(path)
            self.assertTrue(writable)
            helper.append_sample(data["groups"], "linux|full|g", {"seconds": 3.5})
            helper.write_history(path, data)
            again, writable = helper.read_history(path)
            self.assertTrue(writable)
            self.assertEqual(again["groups"]["linux|full|g"][0]["seconds"], 3.5)
            Path(path).write_text(json.dumps({"schema": 99, "groups": {}}), encoding="utf-8")
            self.assertFalse(helper.read_history(path)[1])
            Path(path).write_text("{ not json", encoding="utf-8")
            self.assertEqual(helper.read_history(path)[0]["groups"], {})

    def test_the_helper_keeps_the_schema_of_the_powershell_history(self):
        script = (ROOT / "tools" / "_test_history.ps1").read_text(encoding="utf-8")
        match = re.search(r"\$script:HistorySchema\s*=\s*(\d+)", script)
        self.assertIsNotNone(match)
        self.assertEqual(int(match.group(1)), helper.HISTORY_SCHEMA)


class PythonGroupTests(unittest.TestCase):
    def test_a_group_reports_what_it_skipped(self):
        with tempfile.TemporaryDirectory(prefix="módulo ") as folder:
            Path(folder, "test_probe_skip.py").write_text(
                "import unittest\nclass T(unittest.TestCase):\n    def test_a(self):\n        pass\n"
                "    @unittest.skip('nothing to read')\n    def test_b(self):\n        pass\n", encoding="utf-8")
            code = "import sys; sys.path.insert(0, %r); sys.path.insert(0, %r); import test_groups; sys.exit(test_groups.run_python(['test_probe_skip']))"
            result = subprocess.run([sys.executable, "-B", "-c", code % (folder, str(ROOT / "tools"))],
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("1 skipped", result.stdout + result.stderr)
            self.assertIn("nothing to read", result.stdout + result.stderr)


class ListingParityTests(unittest.TestCase):
    def names(self, argv, **options):
        result = subprocess.run(argv, capture_output=True, text=True, timeout=120, **options)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return set(re.findall(r"^\s*([a-z][\w-]+)\b", result.stdout, re.M))

    def test_the_windows_listing_names_the_manifest_groups(self):
        shell = shutil.which("pwsh")
        if os.name != "nt" or not shell:
            self.skipTest("PowerShell 7 on Windows")
        listed = self.names([shell, "-NoProfile", "-File", str(ROOT / "tools" / "test.ps1"), "-List", "-Full"])
        expected = {group["name"] for group in helper.select(MANIFEST, "windows")}
        self.assertTrue(expected <= listed, sorted(expected - listed))

    def test_the_linux_listing_names_the_manifest_groups(self):
        shell = shutil.which("bash")
        if os.name == "nt" or not shell or not shutil.which("python3"):
            self.skipTest("bash and python3 on Linux")
        listed = self.names([shell, str(ROOT / "tools" / "test.sh"), "--list", "--full"])
        expected = {group["name"] for group in helper.select(MANIFEST, "linux")}
        self.assertTrue(expected <= listed, sorted(expected - listed))


if __name__ == "__main__":
    unittest.main()
