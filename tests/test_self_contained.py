"""The automatic tests need no original game file, installer, save or personal folder, on Windows and on Linux.

What proves it: the groups the runners run never name a research check, every variable a test reads to find game data is one the
runners remove, no personal path is written in a test or a runner, the runners start from a checkout in a folder with spaces and
accents with no data variable and an empty home, and the trailer that the earlier matrix refused is gone."""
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
TOOLS = ROOT / "tools"
MANIFEST = json.loads((TOOLS / "test_groups.json").read_text(encoding="utf-8"))
DATA_VARIABLES = set(MANIFEST["data_environment"])
# Read by a test or a tool, but only to place output, pick a device or find the checkout: they hand over no game data.
LAYOUT_VARIABLES = {"STONEKEEP_AUDIO_DIAG", "STONEKEEP_FILE_CHOOSER", "STONEKEEP_PORTABLE_DIR", "STONEKEEP_REQUIRE_GPU",
                    "STONEKEEP_RESEARCH_PYTHON", "STONEKEEP_SCENE_DUMP"}
READS = (r'getenv\("(\w+)"', r'os\.environ\.get\("(\w+)"', r'os\.environ\["(\w+)"\]', r'environ\.get\("(\w+)"')
PERSONAL = re.compile(r"Decomp_Downloads|/mnt/[a-z]/|\b[A-Za-z]:[\\/]+VisualStudio|ClaudeTemp|Users[\\/]+SauloB", re.I)
SOURCE_SUFFIXES = (".c", ".cpp", ".h", ".py", ".ps1", ".sh", ".json")


def read(*parts):
    return SourceText(ROOT.joinpath(*parts).read_text(encoding="utf-8"), "/".join(map(str, parts)))


def sources(folder, suffixes=SOURCE_SUFFIXES):
    for path in sorted((ROOT / folder).rglob("*")):
        if path.is_file() and path.suffix in suffixes and "__pycache__" not in path.parts:
            yield path


def env_reads(path):
    text = path.read_text(encoding="utf-8", errors="replace")
    return {name for pattern in READS for name in re.findall(pattern, text) if name.startswith("STONEKEEP_")}


def research_modules():
    names = set()
    research = MANIFEST["research"]
    for check in research["checks"] + research["capture_checks"] + [research["edition_text"]]:
        for part in check["command"]:
            match = re.match(r"(?:tests\.|tests/)(\w+)", part)
            if match:
                names.add(match.group(1))
    return names


def self_contained_modules():
    return {module for group in MANIFEST["groups"] if group["kind"] == "python" and not group.get("real_data") for module in group["modules"]}


class GroupTests(unittest.TestCase):
    def test_no_self_contained_group_runs_a_research_check(self):
        research = research_modules()
        self.assertTrue(research)
        self.assertEqual(research & self_contained_modules(), set())
        for group in MANIFEST["groups"]:
            text = json.dumps({key: value for key, value in group.items() if key not in ("modules", "interpreter", "requires")})
            for forbidden in ("edition_matrix", "STONEKEEP_EDITIONS", "--editions", "research-venv", "unicorn", "default_game_dir"):
                self.assertNotIn(forbidden, text, group["name"])
            if not group.get("real_data"):
                self.assertNotIn("interpreter", group, group["name"])
                self.assertNotIn("requires", group, group["name"])
        research_tests = set(MANIFEST["research"]["melee_flow"]["tests"])
        grouped = {test for group in MANIFEST["groups"] for test in group.get("tests", ())}
        self.assertEqual(research_tests & grouped, set())

    def test_a_real_data_group_is_opt_in_essential_and_never_edition_matrix_research(self):
        real = [group for group in MANIFEST["groups"] if group.get("real_data")]
        self.assertTrue(real)
        default = set(MANIFEST["focus"][MANIFEST["default_focus"]])
        research = research_modules()
        for group in real:
            self.assertNotIn(group["name"], default)
            self.assertTrue(group.get("essential"), group["name"])
            self.assertTrue(group.get("requires"), group["name"])
            self.assertEqual(set(group.get("modules", ())) & research, set(), group["name"])
            self.assertTrue(any(group["name"] in members for focus, members in MANIFEST["focus"].items() if focus != MANIFEST["default_focus"]))
        ps = read("tools", "test.ps1")
        self.assertIn("-notin 'STONEKEEP_CODE_EXE', 'STONEKEEP_EDITIONS'", ps)
        self.assertIn("scrub_real", read("tools", "test.sh"))

    def test_a_self_contained_python_module_never_looks_for_game_data(self):
        for module in sorted(self_contained_modules()):
            path = ROOT / "tests" / (module + ".py")
            if module == Path(__file__).stem or not path.exists():
                continue
            text = path.read_text(encoding="utf-8")
            self.assertNotIn("default_game_dir", text, module)
            self.assertNotIn("sk_maps", text, module)
            self.assertEqual(env_reads(path) & DATA_VARIABLES - {"STONEKEEP_GAME_DIR"}, set(), module)

    def test_every_variable_a_test_reads_is_classified(self):
        unclassified = {}
        for folder in ("tests", "tools"):
            for path in sources(folder, (".c", ".cpp", ".h", ".py")):
                if path.name == Path(__file__).name:
                    continue
                for name in env_reads(path) - DATA_VARIABLES - LAYOUT_VARIABLES:
                    unclassified.setdefault(name, []).append(path.relative_to(ROOT).as_posix())
        self.assertEqual(unclassified, {}, "add each variable to data_environment of tools/test_groups.json, which the runners remove, "
                                           "or to LAYOUT_VARIABLES here when it hands over no game data")

    def test_the_runners_remove_exactly_the_data_variables(self):
        script = read("tools", "test.sh")
        self.assertIn('data-environment', script)
        self.assertRegex(script, r'scrub\+=\(-u "\$name"\)')
        self.assertIn('scrubbing=("${scrub[@]}")', script)
        self.assertIn('"${scrubbing[@]}" "${cmd[@]}"', script)
        runner = read("tools", "_test_runner.ps1")
        self.assertIn("EnvironmentVariables.Remove($name)", runner)
        self.assertIn("foreach ($name in $Scrub)", runner)
        self.assertIn("ScrubbedEnvironment = @($manifest.data_environment)", read("tools", "test.ps1"))
        self.assertGreaterEqual(len(DATA_VARIABLES), 15)

    def test_the_real_media_runner_is_started_only_on_request(self):
        ps = read("tools", "test.ps1")
        self.assertEqual(len(re.findall(r"Join-Path \$PSScriptRoot 'edition_matrix\.py'", ps)), 1)
        self.assertEqual(len(re.findall(r"Invoke-RealDataValidation", ps)), 2)
        self.assertRegex(ps, r"if \(\$EditionsRoot -or \$ResearchGame\) \{\s*try \{ Invoke-RealDataValidation \}")
        sh = read("tools", "test.sh")
        starts = [m.start() for m in re.finditer(r'"\$root/tools/edition_matrix\.py"', sh)]
        self.assertEqual(len(starts), 1)
        self.assertLess(sh.index("    research)"), starts[0])
        for path in list(sources("packaging", (".sh", ".ps1"))) + [TOOLS / n for n in os.listdir(TOOLS) if n.startswith(("package", "build"))]:
            if path.is_file() and path.suffix in (".sh", ".ps1"):
                text = path.read_text(encoding="utf-8")
                for forbidden in ("edition_matrix", "EditionsRoot", "--editions", "ResearchGame", "--research-game"):
                    self.assertNotIn(forbidden, text, path.name)
        self.assertNotIn("test.ps1", read("CMakeLists.txt"))

    def test_real_data_is_only_ever_an_explicit_argument(self):
        for name in ("test.ps1", "test.sh"):
            text = read("tools", name)
            self.assertNotRegex(text, r"Downloads|Decomp|Get-ChildItem[^\n]*Desktop|find /", name)
        matrix = read("tools", "edition_matrix.py")
        self.assertIn("--editions-root is not a folder", matrix)
        self.assertNotIn("expanduser", matrix)
        self.assertNotIn("default_game_dir", matrix)


class PersonalPathTests(unittest.TestCase):
    ALLOWED = {"test_linux_port.py": "lists the local paths a release must not contain", "test_self_contained.py": "this file"}

    def test_no_test_or_runner_names_a_personal_path(self):
        found = []
        scanned = list(sources("tests")) + [TOOLS / name for name in ("test.ps1", "test.sh", "_test_runner.ps1", "_progress.ps1",
                                                                       "_test_history.ps1", "test_groups.py", "test_groups.json",
                                                                       "edition_matrix.py")]
        for path in scanned:
            if path.name in self.ALLOWED:
                continue
            for number, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                if PERSONAL.search(line):
                    found.append("%s:%d: %s" % (path.relative_to(ROOT).as_posix(), number, line.strip()[:100]))
        self.assertEqual(found, [])

    def test_the_trailer_the_earlier_matrix_refused_is_gone(self):
        found = []
        for folder in ("tests", "tools", "docs"):
            for path in sources(folder, SOURCE_SUFFIXES + (".md", ".txt")):
                if path.name == "test_self_contained.py":
                    continue
                text = path.read_text(encoding="utf-8", errors="replace").lower()
                if "sksample.zip" in text or "trailer" in text:
                    found.append(path.relative_to(ROOT).as_posix())
        for name in ("README.md", "CMakeLists.txt"):
            if "sksample.zip" in read(name).lower() or "trailer" in read(name).lower():
                found.append(name)
        self.assertEqual(found, [])
        spec = importlib.util.spec_from_file_location("edition_matrix_probe", TOOLS / "edition_matrix.py")
        matrix = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(matrix)
        self.assertFalse(hasattr(matrix, "REJECTIONS"))
        self.assertFalse(hasattr(matrix, "check_rejection"))


class StartFromAnotherCheckoutTests(unittest.TestCase):
    """The runners list their groups from a copy in a folder with spaces and accents, no data variable and an empty home."""

    FILES = ("test.ps1", "test.sh", "_common.ps1", "_linux_env.sh", "_progress.ps1", "_test_history.ps1", "_test_runner.ps1",
             "_updater_ui.ps1", "_validation.ps1", "_validation.sh", "test_groups.py", "test_groups.json")

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="Stonekeep c\u00f3pia \u00e1rvore ")
        base = Path(os.path.realpath(self.temp.name))
        self.checkout = base / "Checkout (c\u00f3pia)" / "stonekeep recomp"
        (self.checkout / "tools").mkdir(parents=True)
        for name in self.FILES:
            shutil.copy2(TOOLS / name, self.checkout / "tools" / name)
        self.home = base / "home vazio"
        self.home.mkdir()
        keep = {"PATH", "SYSTEMROOT", "SystemRoot", "COMSPEC", "PATHEXT", "TEMP", "TMP", "TMPDIR", "LANG", "LC_ALL"}
        self.environment = {key: value for key, value in os.environ.items() if key in keep}
        for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME"):
            self.environment[key] = str(self.home)
        self.environment["DOTNET_CLI_HOME"] = str(self.home)
        self.environment["UB_RUN_ID"] = "test"

    def tearDown(self):
        self.temp.cleanup()

    def listing(self, platform):
        manifest_names = [group["name"] for group in MANIFEST["groups"] if platform in group.get("platforms", ("windows", "linux"))]
        focus = set(MANIFEST["focus"][MANIFEST["default_focus"]])
        focus |= {group["name"] for group in MANIFEST["groups"] if group.get("always") or group.get("default_when_available")}
        return [name for name in manifest_names if name in focus]

    def test_the_windows_runner_lists_its_groups_from_another_checkout(self):
        shell = shutil.which("pwsh")
        if not shell:
            self.skipTest("PowerShell 7 is not installed")
        done = subprocess.run([shell, "-NoProfile", "-NonInteractive", "-File", str(self.checkout / "tools" / "test.ps1"), "-List"],
                              capture_output=True, text=True, encoding="utf-8", env=self.environment, timeout=120, cwd=str(self.home))
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        names = [line.split()[0] for line in done.stdout.splitlines()[1:] if line.strip()]
        self.assertEqual(names, self.listing("windows"))
        self.assertEqual(sorted(p.name for p in self.checkout.iterdir()), ["tools"], "listing wrote beside the checkout")

    def test_the_linux_runner_lists_its_groups_from_another_checkout(self):
        shell = shutil.which("bash")
        if os.name == "nt" or not shell or not shutil.which("python3"):
            self.skipTest("the Linux runner starts on Linux (bash and python3)")
        done = subprocess.run([shell, str(self.checkout / "tools" / "test.sh"), "--list"], capture_output=True, text=True,
                              encoding="utf-8", env=self.environment, timeout=120, cwd=str(self.home))
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        names = [line.split()[0] for line in done.stdout.splitlines()[1:] if line.strip()]
        self.assertEqual(names, self.listing("linux"))
        self.assertEqual(sorted(p.name for p in self.checkout.iterdir()), ["tools"], "listing wrote beside the checkout")

    def test_the_helper_works_from_another_checkout_and_never_reads_data(self):
        done = subprocess.run([sys.executable, "-I", str(self.checkout / "tools" / "test_groups.py"), "data-environment"],
                              capture_output=True, text=True, env=self.environment, timeout=60, cwd=str(self.home))
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(set(done.stdout.split()), DATA_VARIABLES)


@unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 is not installed")
class HermeticChildTests(unittest.TestCase):
    """The Windows runner starts a group without the variables that hand it game data, and only when the group is hermetic."""

    def run_child(self, hermetic):
        script = r'''
$ErrorActionPreference = 'Stop'
. '%s'; . '%s'; . '%s'; . '%s'
$script:Progress = New-ProgressReporter @() 0 $false { param([string]$Text, [bool]$NoNewline) } 3600
$script:Clock = [Diagnostics.Stopwatch]::StartNew()
$scrub = %s
$arguments = @('-c', 'import os; print(os.environ.get("STONEKEEP_GAME", "absent"), os.environ.get("STONEKEEP_KEEP", "absent"))')
(Invoke-Native '%s' $arguments $true '' @{ STONEKEEP_KEEP = 'kept' } $scrub).Lines -join '|'
''' % (TOOLS / "_common.ps1", TOOLS / "_progress.ps1", TOOLS / "_test_history.ps1", TOOLS / "_test_runner.ps1",
       "@('STONEKEEP_GAME', 'STONEKEEP_VOICES')" if hermetic else "@()", sys.executable.replace("'", "''"))
        environment = dict(os.environ, STONEKEEP_GAME="C:/an original game", STONEKEEP_VOICES="C:/voices")
        done = subprocess.run([shutil.which("pwsh"), "-NoProfile", "-NonInteractive", "-Command", script], capture_output=True, text=True,
                              encoding="utf-8", env=environment, timeout=120)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        return done.stdout.strip().splitlines()[-1]

    def test_the_game_variables_never_reach_a_hermetic_group(self):
        self.assertEqual(self.run_child(True), "absent kept")

    def test_a_group_that_asks_for_them_gets_them(self):
        self.assertEqual(self.run_child(False), "C:/an original game kept")


if __name__ == "__main__":
    unittest.main()
