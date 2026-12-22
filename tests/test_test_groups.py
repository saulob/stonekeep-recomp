"""tools/test_groups.json is the one list of automatic tests that tools/test.ps1 and tools/test.sh both run."""
import copy
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import french_text  # noqa: E402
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
    return {test for group in helper.select(MANIFEST, platform) if group["kind"] == "ctest" and not helper.real_data(group)
            for test in group["tests"]}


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


class RealDataGroupTests(unittest.TestCase):
    """The groups that read the original executable are opt-in, essential, and never pass when they could not run."""

    ALLY_HEALTH = {"ally_flow", "python-ally-health"}
    SAVE_CRASH = {"save_click_flow", "save_flow", "save_load_flow", "python-save-crash"}
    GERMAN_TEXT = {"german_text_release", "python-german-text"}
    FRENCH = {"french_text_release", "python-french-text", "french_campaign", "french_resources", "french_speech"}
    NPC_ANIMATION = {"npc_animation_flow", "python-npc-animation"}
    REAL = ALLY_HEALTH | SAVE_CRASH | GERMAN_TEXT | FRENCH | NPC_ANIMATION | {"journal_flow"}

    def names(self, *args, **options):
        return {group["name"] for group in helper.select(MANIFEST, *args, **options)}

    def test_only_the_french_release_groups_join_the_default_focus_and_the_full_run(self):
        optional = {group["name"] for group in MANIFEST["groups"] if group.get("default_when_available")}
        self.assertEqual(optional, {"french_text_release", "python-french-text", "french_campaign", "french_resources",
                                    "french_speech"})
        for platform in ("windows", "linux"):
            for focus in (None, "importer"):
                self.assertEqual(self.names(platform, focus=focus) & self.REAL, optional)
                self.assertTrue({"french_text", "product_compile"} <= self.names(platform, focus=focus))
        by_name = {group["name"]: group for group in MANIFEST["groups"]}
        for name in optional:
            self.assertTrue(helper.optional(MANIFEST, by_name[name]))
            self.assertTrue(helper.optional(MANIFEST, by_name[name], focus="importer"))
            self.assertFalse(helper.optional(MANIFEST, by_name[name], focus="french"))
            self.assertFalse(helper.optional(MANIFEST, by_name[name], names=[name]))
        self.assertFalse(helper.optional(MANIFEST, by_name["ally_flow"]))

    def test_the_ally_health_focus_and_the_named_groups_select_them(self):
        for platform in ("windows", "linux"):
            focus = self.names(platform, focus="ally-health")
            self.assertEqual(focus & self.REAL, self.ALLY_HEALTH)
            self.assertTrue({"infinite_health", "core", "present", "launcher", "l10n", "python-contracts", "save_editor"} <= focus)
            self.assertEqual(self.names(platform, names=["ally_flow"]), {"ally_flow"})

    def test_the_save_crash_focus_selects_its_real_data_and_the_save_groups(self):
        for platform in ("windows", "linux"):
            focus = self.names(platform, focus="save-crash")
            self.assertEqual(focus & self.REAL, self.SAVE_CRASH)
            self.assertTrue({"save_click", "save_redirect", "persistence", "dos32_files", "storage", "save_editor", "present", "crash_guard", "python-contracts"} <= focus)

    def test_the_persistence_focus_loads_what_it_saves(self):
        for platform in ("windows", "linux"):
            self.assertEqual(self.names(platform, focus="persistence") & self.REAL, {"save_load_flow"})
        group = next(group for group in MANIFEST["groups"] if group["name"] == "save_load_flow")
        self.assertEqual(group["requires"], ["lifted", "prepared_game"])

    def test_the_german_text_focus_selects_its_real_data_and_the_text_groups(self):
        for platform in ("windows", "linux"):
            focus = self.names(platform, focus="german-text")
            self.assertEqual(focus & self.REAL, self.GERMAN_TEXT)
            self.assertTrue({"german_text", "l10n", "present", "core", "storage", "inventory", "python-contracts"} <= focus)

    def test_the_french_focus_selects_the_release_and_what_a_campaign_needs(self):
        for platform in ("windows", "linux"):
            focus = self.names(platform, focus="french")
            self.assertEqual(focus & self.REAL, self.FRENCH | self.GERMAN_TEXT | {"journal_flow", "save_flow", "save_load_flow"})
            self.assertTrue({"french_text", "retail", "discovery", "edition_diagnostics", "inventory", "persistence"} <= focus)
        for name in self.FRENCH:
            self.assertIn("french_release", next(group for group in MANIFEST["groups"] if group["name"] == name)["requires"])

    def test_the_npc_animation_focus_selects_its_real_data_and_the_renderer_groups(self):
        for platform in ("windows", "linux"):
            focus = self.names(platform, focus="npc-animation")
            self.assertEqual(focus & self.REAL, self.NPC_ANIMATION)
            self.assertTrue({"npc_animation", "gfx_scene", "sprite_code", "inventory", "python-contracts"} <= focus)

    def test_a_group_that_cannot_run_names_its_reason(self):
        self.assertEqual(helper.unmet({"requires": ["no-such-need"]}), ["unknown requirement no-such-need"])
        with tempfile.TemporaryDirectory(prefix="Sem jogo ") as folder:
            with mock.patch.object(helper, "ROOT", folder):
                self.assertIn("generated recompilation", " ".join(helper.unmet({"requires": ["lifted"]})))
                self.assertIn("game/prepared", " ".join(helper.unmet({"requires": ["prepared_game"]})))
            environment = {key: value for key, value in os.environ.items() if key != "STONEKEEP_CODE_EXE"}
            environment["STONEKEEP_GAME_DIR"] = folder
            with mock.patch.dict(os.environ, environment, clear=True):
                self.assertIn("original SK.EXE", " ".join(helper.unmet({"requires": ["original_exe"]})))
            for value in (folder, os.path.join(folder, "missing"), ""):
                with mock.patch.dict(os.environ, {"STONEKEEP_EDITIONS": value}):
                    self.assertIn("German release", " ".join(helper.unmet({"requires": ["german_release"]})))
                    with mock.patch.object(french_text, "ROOT", folder):
                        self.assertIn("French release", " ".join(helper.unmet({"requires": ["french_release"]})))
        with mock.patch("importlib.util.find_spec", return_value=None):
            self.assertIn("unicorn and capstone", " ".join(helper.unmet({"requires": ["unicorn"]})))

    def test_the_validation_refuses_a_real_data_group_in_the_default_focus_or_without_a_requirement(self):
        broken = copy.deepcopy(MANIFEST)
        broken["focus"][broken["default_focus"]].append("ally_flow")
        self.assertTrue(any("default focus runs the real-data group" in line for line in helper.problems(broken)))
        broken = copy.deepcopy(MANIFEST)
        next(group for group in broken["groups"] if group["name"] == "ally_flow").pop("requires")
        self.assertTrue(any("names no requirement" in line for line in helper.problems(broken)))
        broken = copy.deepcopy(MANIFEST)
        next(group for group in broken["groups"] if group["name"] == "ally_flow").pop("essential")
        self.assertTrue(any("not essential" in line for line in helper.problems(broken)))

    def test_an_essential_python_group_that_skips_is_incomplete_not_a_pass(self):
        with tempfile.TemporaryDirectory(prefix="módulo ") as folder:
            Path(folder, "test_probe_essential.py").write_text(
                "import unittest\nclass T(unittest.TestCase):\n    def test_a(self):\n        pass\n"
                "    def test_b(self):\n        self.skipTest('ESSENTIAL: nothing to read')\n", encoding="utf-8")
            Path(folder, "test_probe_import.py").write_text(
                "import unittest\nraise unittest.SkipTest('ESSENTIAL: Unicorn is missing')\n", encoding="utf-8")
            code = ("import sys; sys.path.insert(0, %r); sys.path.insert(0, %r); import test_groups; "
                    "sys.exit(test_groups.run_python([%r], %s))")
            for module, require, expected in (("test_probe_essential", "False", 0), ("test_probe_essential", "True", 3),
                                              ("test_probe_import", "False", 0), ("test_probe_import", "True", 3)):
                done = subprocess.run([sys.executable, "-B", "-c", code % (folder, str(ROOT / "tools"), module, require)],
                                      capture_output=True, text=True, timeout=60)
                self.assertEqual(done.returncode, expected, module + require + done.stdout + done.stderr)
                self.assertIn("skipped 1", done.stdout + done.stderr)
                if expected == 3:
                    self.assertIn("INCOMPLETE", done.stdout + done.stderr)

    def test_the_runners_block_and_end_incomplete_instead_of_passing(self):
        ps = (ROOT / "tools" / "test.ps1").read_text(encoding="utf-8")
        runner = (ROOT / "tools" / "_test_runner.ps1").read_text(encoding="utf-8")
        sh = (ROOT / "tools" / "test.sh").read_text(encoding="utf-8")
        for text in (ps, sh):
            self.assertIn("essential group did not run", text)
            self.assertIn("INCOMPLETE", text)
            self.assertRegex(text, r"exit 2")
        self.assertIn("BLOCKED", runner)
        self.assertIn("--require-all", ps)
        self.assertIn("--require-all", sh)
        self.assertIn("PASS, %d FAIL, %d SKIPPED, %d BLOCKED", sh)


class LiftTests(unittest.TestCase):
    """The real-data groups compile src/recomp/gen, which the focus generates again when the lifter is newer than it."""

    def tree(self, folder):
        root = Path(folder)
        for name in ("recomp_0000.c", "recomp_dispatch.c", "image_data.c"):
            (root / "src" / "recomp" / "gen").mkdir(parents=True, exist_ok=True)
            (root / "src" / "recomp" / "gen" / name).write_text("", encoding="utf-8")
        for parts in helper.LIFT_FILES:
            (root.joinpath(*parts)).parent.mkdir(parents=True, exist_ok=True)
            (root.joinpath(*parts)).write_text("", encoding="utf-8")
        for parts in helper.LIFT_FOLDERS:
            (root.joinpath(*parts)).mkdir(parents=True, exist_ok=True)
            (root.joinpath(*parts) / "module.py").write_text("", encoding="utf-8")
        return root

    def stamp(self, root, generated, inputs):
        for path in helper.generated_files():
            os.utime(path, (generated, generated))
        for path in helper.lift_inputs():
            os.utime(path, (inputs, inputs))

    def test_the_generated_code_is_stale_only_when_an_input_is_newer(self):
        with tempfile.TemporaryDirectory(prefix="Größe ") as folder, mock.patch.object(helper, "ROOT", folder):
            root = self.tree(folder)
            self.stamp(root, 2000, 1000)
            self.assertEqual(helper.lift_staleness(), "")
            self.assertEqual(helper.refresh_lift(check_only=True), 0)
            run_lift = root / "tools" / "run_lift.py"
            os.utime(run_lift, (3000, 3000))
            self.assertIn("older than tools/run_lift.py", helper.lift_staleness())
            self.assertEqual(helper.refresh_lift(check_only=True), 1)
            self.stamp(root, 2000, 1000)
            newest = root / "third_party" / "pcrecomp" / "tools" / "lift" / "module.py"
            os.utime(newest, (2001, 2001))
            self.assertIn("older than third_party/pcrecomp/tools/lift/module.py", helper.lift_staleness())

    def test_no_generated_code_is_stale_and_a_pycache_is_not_an_input(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(helper, "ROOT", folder):
            self.assertIn("no generated recompilation", helper.lift_staleness())
            root = self.tree(folder)
            cache = root / "third_party" / "pcrecomp" / "tools" / "lift" / "__pycache__"
            cache.mkdir()
            (cache / "module.cpython.pyc").write_text("", encoding="utf-8")
            self.assertFalse(any("__pycache__" in path for path in helper.lift_inputs()))
            (root / "src" / "recomp" / "gen" / "recomp_dispatch.c").unlink()
            self.assertIn("no generated recompilation", helper.lift_staleness())

    def test_the_lift_inputs_are_what_the_build_fingerprints(self):
        build = (ROOT / "tools" / "build.ps1").read_text(encoding="utf-8")
        for parts in helper.LIFT_FOLDERS + helper.LIFT_FILES:
            self.assertIn("\\".join(parts), build)

    def test_a_group_that_compiles_the_lift_asks_for_it_in_both_runners(self):
        compiled = {group["name"] for group in MANIFEST["groups"] if "lifted" in group.get("requires", ())}
        self.assertTrue({"ally_flow", "save_click_flow", "save_flow", "save_load_flow", "npc_animation_flow"} <= compiled)
        self.assertIn("test_groups.py') lift --names", (ROOT / "tools" / "test.ps1").read_text(encoding="utf-8"))
        self.assertIn("test_groups.py\" lift --names", (ROOT / "tools" / "test.sh").read_text(encoding="utf-8"))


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
