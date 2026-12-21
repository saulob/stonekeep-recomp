"""The manual updater test's tooling, checked headless: the fictitious release server, the scripts and their isolation."""
import hashlib
import importlib.util
import json
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from http.client import IncompleteRead
from pathlib import Path

from source_text import SourceText

ROOT = Path(__file__).resolve().parents[1]


def read(*parts):
    return SourceText((ROOT.joinpath(*parts)).read_text(encoding="utf-8"), "/".join(map(str, parts)))


def load_server():
    spec = importlib.util.spec_from_file_location("updater_ui_server", ROOT / "tools" / "updater_ui_server.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


SERVER = load_server()


class ReleaseServerTests(unittest.TestCase):
    PAYLOAD = bytes(range(256)) * 400

    def serve(self, scenario):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        package = Path(folder.name) / "Stonekeep-Recompiled-v0.1.1-windows-x64.zip"
        package.write_bytes(self.PAYLOAD)
        server = SERVER.make_server(package, "0.1.1", scenario, seconds=0)
        server.RequestHandlerClass.log_message = lambda *args: None
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.base = f"http://127.0.0.1:{server.server_address[1]}"
        self.name = package.name

    def get(self, path):
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        with opener.open(path if path.startswith("http") else self.base + path, timeout=10) as answer:
            return answer.read()

    def test_the_release_names_a_downloadable_package_and_its_checksum(self):
        self.serve("success")
        release = json.loads(self.get("/releases/latest"))
        self.assertEqual(("v0.1.1", False, False), (release["tag_name"], release["draft"], release["prerelease"]))
        package, checksum = release["assets"]
        self.assertEqual([self.name, self.name + ".sha256"], [package["name"], checksum["name"]])
        for asset in (package, checksum):
            self.assertTrue(asset["browser_download_url"].startswith(self.base + "/"))
            self.assertEqual(asset["size"], len(self.get(asset["browser_download_url"])))
        self.assertEqual(self.PAYLOAD, self.get(package["browser_download_url"]))
        self.assertTrue(self.get(checksum["browser_download_url"]).startswith(hashlib.sha256(self.PAYLOAD).hexdigest().encode()))
        self.assertIn(b"0.1.1", self.get(release["html_url"]))

    def test_the_failure_scenarios(self):
        for scenario, status in (("no-release", 404), ("server-error", 500)):
            self.serve(scenario)
            with self.assertRaises(urllib.error.HTTPError) as raised:
                self.get("/releases/latest")
            self.assertEqual(status, raised.exception.code)
        self.serve("bad-checksum")
        self.assertTrue(self.get(f"/download/{self.name}.sha256").startswith(b"0" * 64))
        self.serve("interrupted")
        with self.assertRaises(IncompleteRead):
            self.get(f"/download/{self.name}")

    def test_only_the_package_is_served(self):
        self.serve("success")
        for path in ("/", "/download/../updater_ui_server.py", "/download/other.zip", "/releases"):
            with self.assertRaises(urllib.error.HTTPError) as raised:
                self.get(path)
            self.assertEqual(404, raised.exception.code, path)


class IsolationTests(unittest.TestCase):
    def test_the_scripts_and_the_server_share_the_scenarios(self):
        scenarios = set(SERVER.SCENARIOS)
        table = re.search(r"\$script:UpdaterUiScenarios = \[ordered\]@\{(.*?)\n\}", read("tools", "_updater_ui.ps1"), re.S)[1]
        self.assertEqual(scenarios, set(re.findall(r"^\s+'([a-z-]+)' = ", table, re.M)))
        accepted = re.search(r"\[ValidateSet\((.*?)\)\]\s*\[string\]\$Scenario", read("tools", "test.ps1"), re.S)[1]
        self.assertEqual(scenarios, set(re.findall(r"'([a-z-]+)'", accepted)))
        self.assertEqual(scenarios, set(re.findall(r"^\s+\[([a-z-]+)\]='", read("tools", "updater-ui-linux.sh"), re.M)))

    def test_the_outcomes_looked_for_are_still_logged_by_the_updater(self):
        sources = "".join(path.read_text(encoding="utf-8") for path in (ROOT / "src" / "launcher" / "updater").glob("*.cpp"))
        for text in ("restart complete", "exit code: ", "No release has been published yet", "No update available",
                     "Update check failed", "does not match its SHA-256 checksum", "Update error: ",
                     "Update download cancelled", "rollback complete", "previous launcher restarted",
                     "Updated AppImage started", "Could not start the program"):
            self.assertIn(text, sources)

    def test_the_test_package_holds_what_the_updater_requires(self):
        required = re.search(r"required_staged_files = \{(.*?)\};", read("src", "launcher", "update_config.cpp"), re.S)[1]
        required = re.findall(r'"([^"]+)"', required) + ["stonekeep.exe"]
        script = read("tools", "_updater_ui.ps1").replace("\\", "/")
        for name in required:
            found = "libfluidsynth*.dll" if name.startswith("libfluidsynth") else f"'{name}'"
            self.assertIn(found, script)

    def test_nothing_of_the_test_reaches_the_program_or_a_package(self):
        for name in ("build.ps1", "build.sh", "package.ps1", "package-release.ps1", "package-linux.sh"):
            path = ROOT / "tools" / name
            if path.exists():
                self.assertNotRegex(path.read_text(encoding="utf-8"), "updater.ui|update_ui_config", name)
        cmake = read("CMakeLists.txt")
        self.assertIn("add_executable(stonekeep_updater_ui EXCLUDE_FROM_ALL", cmake)
        self.assertEqual(1, cmake.count("tests/update_ui_config.cpp"))
        for path in (ROOT / "src").rglob("*.cpp"):
            self.assertNotIn("updater-ui-test", path.read_text(encoding="utf-8", errors="replace"), str(path))
        self.assertIn("https://api.github.com/repos/saulob/stonekeep-recomp/releases/latest",
                      read("src", "launcher", "update_config.cpp"))


class ScriptTests(unittest.TestCase):
    def run_script(self, command):
        result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, errors="replace", timeout=120)
        self.assertEqual(0, result.returncode, result.stdout[-4000:] + result.stderr[-4000:])

    @unittest.skipUnless(sys.platform == "win32", "Windows script")
    def test_the_windows_script(self):
        shell = shutil.which("pwsh") or shutil.which("powershell")
        self.run_script([shell, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File",
                         str(ROOT / "tests" / "updater_ui_tests.ps1")])

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux script")
    def test_the_linux_script(self):
        self.run_script(["bash", str(ROOT / "tests" / "linux_updater_ui_tests.sh")])


if __name__ == "__main__":
    unittest.main()
