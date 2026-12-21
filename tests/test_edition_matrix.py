"""tools/edition_matrix.py: what it may delete, how it reads the importer's output, and what the parity report demands of it."""
import contextlib
import importlib.util
import io
import json
import os
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


matrix = load("edition_matrix")
report = load("linux_parity_report")


class RemovalTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.work = os.path.realpath(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def own_folder(self, name="gog-en-x"):
        path = os.path.join(self.work, name)
        os.makedirs(os.path.join(path, "install", "DATA"))
        Path(path, matrix.MARKER).write_text("x")
        Path(path, "install", "DATA", "GROUP01").write_bytes(b"data")
        return path

    def test_it_removes_a_folder_it_made(self):
        path = self.own_folder()
        matrix.remove_own_folder(path, self.work)
        self.assertFalse(os.path.exists(path))
        self.assertTrue(os.path.isdir(self.work))

    def test_it_refuses_a_folder_without_its_marker(self):
        path = os.path.join(self.work, "someone-elses")
        os.makedirs(path)
        with self.assertRaises(RuntimeError):
            matrix.remove_own_folder(path, self.work)
        self.assertTrue(os.path.isdir(path))

    def test_it_refuses_the_work_folder_its_parents_and_the_repository(self):
        Path(self.work, matrix.MARKER).write_text("x")
        for path in (self.work, os.path.dirname(self.work), str(ROOT), os.path.join(self.work, "..")):
            with self.assertRaises(RuntimeError, msg=path):
                matrix.remove_own_folder(path, self.work)
        self.assertTrue(ROOT.joinpath("tools").is_dir())

    def test_it_refuses_a_marked_folder_outside_the_work_folder(self):
        with tempfile.TemporaryDirectory() as other:
            Path(other, matrix.MARKER).write_text("x")
            with self.assertRaises(RuntimeError):
                matrix.remove_own_folder(other, self.work)
            self.assertTrue(os.path.isdir(other))

    def test_inside_is_strict(self):
        self.assertTrue(matrix.inside(os.path.join(self.work, "a"), self.work))
        self.assertFalse(matrix.inside(self.work, self.work))
        self.assertFalse(matrix.inside(self.work + "-sibling", self.work))


class ReadingTests(unittest.TestCase):
    def test_the_importers_lines_become_keys(self):
        text = "  5% a\nimport ok: yes\nversion: GOG.com English v1.2\noriginal: 1.2 prepared: 1.2\nofficial patch added: no\n"
        values = matrix.parse_import(text)
        self.assertEqual(values["import ok"], "yes")
        self.assertEqual(values["version"], "GOG.com English v1.2")
        self.assertEqual(values["official patch added"], "no")

    def test_a_lower_case_german_import_is_found(self):
        with tempfile.TemporaryDirectory() as folder:
            os.makedirs(os.path.join(folder, "cd", "data"))
            Path(folder, "cd", "data", "voices").write_bytes(b"v")
            found = matrix.find_ignoring_case(folder, "CD", "DATA", "VOICES")
            self.assertEqual(os.path.normcase(found), os.path.normcase(os.path.join(folder, "cd", "data", "voices")))
            self.assertTrue(os.path.isfile(found))

    def test_every_supported_edition_has_a_source(self):
        commercial = [row for row in matrix.EDITIONS if row[3] or row[2] not in matrix.DIRECT_SOURCES]
        self.assertEqual(len(commercial), 13)
        ids = {edition for edition, _label, _tail, _options in commercial}
        self.assertEqual(ids, {"gog-en", "gog-fr", "gog-de", "gog-ptbr", "retail-en"})
        retail = [(tail, options) for edition, _label, tail, options in commercial if edition == "retail-en"]
        self.assertEqual(len(retail), 5, "the installed copy with its ISO, the CUE with and without the patch ZIP, the ISO and the CUE alone")
        self.assertIn(("Stonekeep_1995/stonkeep/STONKEEP", ("--no-official-patch",)), retail)
        self.assertIn(("Stonekeep (1995)(Interplay).iso", ("--cd-alone", "--no-official-patch")), retail)
        alone = {edition for edition, _label, _tail, options in matrix.EDITIONS if "--cd-alone" in options}
        self.assertEqual(alone, ids, "every edition is also imported from its CD alone")
        self.assertEqual(len({matrix.row_id(row) for row in matrix.EDITIONS}), len(matrix.EDITIONS))

    def test_direct_media_passes_only_the_selected_file(self):
        self.assertEqual({Path(name).suffix.lower() for name in matrix.DIRECT_SOURCES}, {".bin", ".cue", ".exe", ".iso", ".zip"})
        direct = {(row[0], row[2]) for row in matrix.EDITIONS}
        self.assertIn(("repack-ru", "STONEKEEP.RUS.WINDOWS7.iso"), direct)
        for edition in ("gog-en", "gog-fr", "gog-de", "gog-ptbr"):
            self.assertIn((edition, "din-stonekeepgogwin.iso"), direct, "every installer on the GOG.com ISO is imported")
        self.assertIn(("gog-en", "ik-skeep.bin"), direct)
        self.assertIn(("gog-en", "ik-skeep.cue"), direct)
        for row in matrix.EDITIONS:
            if row[3] or row[2] not in matrix.DIRECT_SOURCES:
                continue
            with tempfile.TemporaryDirectory() as work, mock.patch.object(matrix, "run", return_value=(1, "", "stop", 0)) as run:
                matrix.validate_edition("validate", "originals", row, work, False, 30, [])
                command = run.call_args.args[0]
                self.assertEqual(Path(command[2]), Path("originals") / row[2])
                self.assertNotIn("--root", command)

    def test_the_cd_alone_line_is_read(self):
        values = matrix.parse_import("import ok: yes\nhard-disk files made from the CD: yes\n")
        self.assertEqual(values["hard-disk files made from the CD"], "yes")

    def test_the_script_lines_are_read(self):
        values = matrix.parse_import("import ok: yes\nscripts made from the release: WAHOOKA.S02, DOMBUR.S10\n")
        self.assertEqual(values["scripts made from the release"], "WAHOOKA.S02, DOMBUR.S10")

    def test_one_installation_with_and_without_the_patch_gives_the_same_files(self):
        same = [{"source": "A", "folder": "A", "ok": True, "manifest": "1"},
                {"source": "A --no-official-patch", "folder": "A", "ok": True, "manifest": "1"},
                {"source": "B", "folder": "B", "ok": True, "manifest": "2"}]
        for row in same:
            row["edition"] = "gog-en"
        self.assertEqual(matrix.same_source_problems(same), [])
        same[1]["manifest"] = "3"
        self.assertEqual(len(matrix.same_source_problems(same)), 1)

    def test_a_bin_and_its_cue_give_the_same_files_and_editions_of_one_iso_may_differ(self):
        rows = [{"source": "ik.bin", "folder": "ik.bin", "edition": "retail-en", "ok": True, "manifest": "1"},
                {"source": "ik.cue", "folder": "ik.cue", "edition": "retail-en", "ok": True, "manifest": "1"},
                {"source": "gog.iso [gog-en]", "folder": "gog.iso", "edition": "gog-en", "ok": True, "manifest": "2"},
                {"source": "gog.iso [gog-fr]", "folder": "gog.iso", "edition": "gog-fr", "ok": True, "manifest": "3"}]
        self.assertEqual(matrix.same_source_problems(rows), [])
        rows[1]["manifest"] = "9"
        self.assertEqual(len(matrix.same_source_problems(rows)), 1)

    def test_the_2012_installer_must_give_the_files_of_the_cd_it_holds(self):
        ids = {matrix.row_id(row): row[0] for row in matrix.EDITIONS}
        for source, reference in matrix.SAME_FILES.items():
            self.assertEqual(ids[source], ids[reference])
        rows = [{"source": source, "folder": source, "edition": "gog-en", "ok": True, "manifest": "1"}
                for source in ("ik-skeep.bin", "ik-skeep.cue")]
        rows.append({"source": "EnglishGOG/CD --cd-alone", "folder": "EnglishGOG/CD", "edition": "gog-en", "ok": True,
                     "manifest": "1"})
        self.assertEqual(matrix.same_source_problems(rows), [])
        rows[-1]["manifest"] = "2"
        self.assertEqual(len(matrix.same_source_problems(rows)), 2)

    def test_a_filter_keeps_the_rows_it_names_and_their_reference(self):
        self.assertEqual(len(matrix.selected_rows([])), len(matrix.EDITIONS))
        chosen = [matrix.row_id(row) for _index, row in matrix.selected_rows(["ik-skeep"])]
        self.assertEqual(chosen, ["EnglishGOG/CD --cd-alone", "ik-skeep.bin", "ik-skeep.cue"])
        for index, row in matrix.selected_rows(["ik-skeep"]):
            self.assertIs(matrix.EDITIONS[index], row)
        self.assertEqual(matrix.selected_rows(["nothing like this"]), [])

    def test_only_the_official_1_2_executable_is_given_to_the_emulated_checks(self):
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "EnglishGOG").mkdir()
            Path(folder, "EnglishGOG", "SK.EXE").write_bytes(b"not the 1.2 executable")
            self.assertIsNone(matrix.find_code_exe(folder))

    def test_russian_iso_filter_and_check_environment(self):
        rows = matrix.selected_rows(["STONEKEEP.RUS.WINDOWS7.iso"])
        self.assertEqual([row[0] for _index, row in rows], ["repack-ru"])
        seen = {}

        def fake_run(command, **kwargs):
            seen["env"] = kwargs["env"]
            return mock.Mock(returncode=0, stdout="OK\n", stderr="")

        with tempfile.TemporaryDirectory() as folder, mock.patch.object(matrix.subprocess, "run", side_effect=fake_run):
            installed = os.path.join(folder, "prepared", "repack-ru")
            os.makedirs(installed)
            results = matrix.run_checks([("localization", ["python", "-m", "unittest", "tests.test_localization"])],
                                        installed, "repack-ru", 900, code_exe="/code/SK.EXE")
        self.assertTrue(results["localization"]["ok"])
        self.assertEqual(seen["env"]["STONEKEEP_VOICES_EDITION"], "repack-ru")
        self.assertEqual(seen["env"]["STONEKEEP_CODE_EXE"], "/code/SK.EXE")
        self.assertEqual(seen["env"]["STONEKEEP_L10N_PREPARED"], os.path.join(folder, "prepared"))

    def test_check_timeout_reports_limit_and_elapsed_without_truncation(self):
        timeout_error = matrix.subprocess.TimeoutExpired(["python", "-m", "unittest", "tests.test_localization"], -26207.1)
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(matrix.subprocess, "run", side_effect=timeout_error):
            results = matrix.run_checks([("localization", ["python", "-m", "unittest", "tests.test_localization"])],
                                        folder, "repack-ru", 900)
        self.assertFalse(results["localization"]["ok"])
        self.assertIn("timeout after 900 s (elapsed ", results["localization"]["last"])
        self.assertNotIn("timed out after -", results["localization"]["last"])


class ReuseTests(unittest.TestCase):
    """A check is not run twice on files with the same manifest, edition and test version in one run; nothing else is reused."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.folder = os.path.join(os.path.realpath(self.temp.name), "prepared", "gog-en")
        os.makedirs(self.folder)
        self.script = Path(self.temp.name, "check.py")
        self.script.write_text("print('one')\n")
        self.runs = []

    def tearDown(self):
        self.temp.cleanup()

    def fake_run(self, command, **kwargs):
        self.runs.append(command)
        return mock.Mock(returncode=int(self.exit_code), stdout="out\n", stderr="")

    exit_code = 0

    def run_checks(self, reuse, identity="m1", edition="gog-en", label="row", **extra):
        with mock.patch.object(matrix.subprocess, "run", side_effect=self.fake_run):
            return matrix.run_checks([("speech", [str(self.script)])], self.folder, edition, 30, identity=identity, reuse=reuse,
                                     label=label, **extra)

    def test_the_same_files_edition_and_test_run_once_and_name_their_source(self):
        reuse = {"hashes": {}, "results": {}}
        first = self.run_checks(reuse, label="first row")
        second = self.run_checks(reuse, label="second row")
        self.assertEqual(len(self.runs), 1)
        self.assertNotIn("reused_from", first["speech"])
        self.assertEqual(second["speech"]["reused_from"], "first row")
        self.assertTrue(second["speech"]["ok"])

    def test_other_files_another_edition_or_a_changed_test_run_again(self):
        reuse = {"hashes": {}, "results": {}}
        self.run_checks(reuse)
        self.run_checks(reuse, identity="m2")
        self.run_checks(reuse, edition="gog-fr")
        self.assertEqual(len(self.runs), 3)
        self.script.write_text("print('two')\n")
        self.run_checks({"hashes": {}, "results": reuse["results"]})
        self.assertEqual(len(self.runs), 4)

    def test_two_jobs_keep_the_check_order_and_run_timed_checks_alone(self):
        running, seen, lock = [], {}, threading.Lock()
        beside = threading.Barrier(2)

        def fake(command, **kwargs):
            with lock:
                running.append(command[-1])
            if command[-1] in ("a", "b"):
                beside.wait(timeout=10)
            with lock:
                seen[command[-1]] = len(running)
            if command[-1] in ("a", "b"):
                beside.wait(timeout=10)
            with lock:
                running.remove(command[-1])
            return mock.Mock(returncode=0, stdout="ok\n", stderr="")

        checks = [(name, ["tool", name]) for name in ("a", "speech", "b")]
        stages = []
        with mock.patch.object(matrix.subprocess, "run", side_effect=fake):
            results = matrix.run_checks(checks, self.folder, "gog-en", 30, jobs=2, report=stages.append)
        self.assertEqual(list(results), ["a", "speech", "b"])
        self.assertEqual(seen, {"speech": 1, "a": 2, "b": 2})
        self.assertEqual(len(stages), 3)

    def test_markers_give_the_progress_area_a_plan_and_one_result_per_source(self):
        work, out = self.folder + "-work", self.folder + "-out.json"
        originals = os.path.join(self.temp.name, "originals")
        os.makedirs(originals)

        def fake(_validate, _root, row, *_rest):
            return {"edition": row[0], "label": row[1], "source": row[2], "ok": True, "manifest": "1"}

        argv = ["edition_matrix.py", "--validate", "unused", "--editions-root", originals, "--work", work, "--out", out,
                "--only", "STONEKEEP.RUS", "--markers"]
        text = io.StringIO()
        with mock.patch.object(matrix, "validate_edition", fake), mock.patch("sys.argv", argv), contextlib.redirect_stdout(text):
            self.assertEqual(matrix.main(), 0)
        lines = text.getvalue().splitlines()
        self.assertIn("@@stonekeep-plan|1", lines)
        result = next(line for line in lines if line.startswith("@@stonekeep-result|")).split("|")
        self.assertEqual((len(result), result[2], result[4]), (7, "passed", "STONEKEEP.RUS.WINDOWS7.iso"))

    def test_nothing_is_reused_without_a_reuse_table_or_an_identity(self):
        self.run_checks(None)
        self.run_checks(None)
        self.run_checks({"hashes": {}, "results": {}}, identity=None)
        self.assertEqual(len(self.runs), 3)

    def test_a_failure_is_reused_as_a_failure(self):
        reuse = {"hashes": {}, "results": {}}
        self.exit_code = 1
        first = self.run_checks(reuse)
        second = self.run_checks(reuse, label="second row")
        self.assertFalse(first["speech"]["ok"])
        self.assertFalse(second["speech"]["ok"])
        self.assertEqual(second["speech"]["reused_from"], "row")

    def test_the_research_checks_come_from_the_group_manifest_and_say_what_cannot_run(self):
        checks, unavailable = matrix.expand_checks(str(ROOT / "tools" / "test_groups.json"), "/b", "/py", None, None, None)
        names = {name for name, _command in checks}
        self.assertIn("speech", names)
        self.assertNotIn("campaign", names)
        reasons = dict(unavailable)
        self.assertIn("campaign", reasons)
        self.assertIn("scene_captures", reasons)
        self.assertIn("audio_sources", reasons)
        commands = dict(checks)
        suffix = ".exe" if os.name == "nt" else ""
        self.assertEqual(commands["speech"], [os.path.join("/b", "stonekeep_speech_tests" + suffix)])
        self.assertEqual(commands["objectives_retail"][0], "/py")
        checks, unavailable = matrix.expand_checks(str(ROOT / "tools" / "test_groups.json"), "/b", "/py", "/rpy", "/captures", "/blocks")
        self.assertEqual(dict(checks)["campaign"][0], "/rpy")
        self.assertIn("scene_captures", dict(checks))
        self.assertEqual(unavailable, [])

    def test_a_prepared_folder_is_checked_without_importing_anything(self):
        calls = []

        def fake(command, timeout):
            calls.append(command[1])
            if command[1] == "--install":
                return 0, "ok: yes\nid: gog-en\n", "", 0
            return 0, "manifest: abc files=2 bytes=10\n", "", 0

        with mock.patch.object(matrix, "run", side_effect=fake):
            result = matrix.check_prepared("validate", self.folder, "gog-en", 30, [], {})
        self.assertTrue(result["ok"])
        self.assertEqual(calls, ["--install", "--manifest"])
        self.assertNotIn("--import-to", calls)
        with mock.patch.object(matrix, "run", return_value=(0, "ok: yes\nid: gog-fr\n", "", 0)):
            self.assertFalse(matrix.check_prepared("validate", self.folder, "gog-en", 30, [], {})["ok"])


class OriginalsTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.base = Path(os.path.realpath(self.temp.name))
        self.root = self.base / "originals"
        (self.root / "gog").mkdir(parents=True)
        self.exe = self.root / "gog" / "SK.EXE"
        self.exe.write_bytes(b"one")
        self.other = self.root / "gog" / "CONFIG"
        self.other.write_bytes(b"cfg")

    def tearDown(self):
        self.temp.cleanup()

    def found(self, before):
        return {(c["path"].replace(os.sep, "/"), c["change"].split(" (")[0]) for c in
                matrix.changes(before, matrix.snapshot(self.root))}

    def test_reading_changes_nothing(self):
        before = matrix.snapshot(self.root)
        self.exe.read_bytes()
        self.assertEqual(self.found(before), set())

    def test_new_content_with_the_old_size_and_time_is_found_by_its_hash(self):
        before = matrix.snapshot(self.root)
        times = os.stat(self.exe)
        self.exe.write_bytes(b"two")
        os.utime(self.exe, ns=(times.st_atime_ns, times.st_mtime_ns))
        self.assertEqual(self.found(before), {("gog/SK.EXE", "content changed")})
        change = matrix.changes(before, matrix.snapshot(self.root))[0]
        self.assertNotEqual(change["before"]["sha256"], change["after"]["sha256"])

    def test_a_new_time_alone_is_told_apart(self):
        before = matrix.snapshot(self.root)
        os.utime(self.exe, ns=(0, 1000000000))
        self.assertEqual(self.found(before), {("gog/SK.EXE", "timestamp only")})

    def test_created_and_removed_files_and_folders_are_found(self):
        os.utime(self.root / "gog", ns=(0, 1000000000))
        os.utime(self.root, ns=(0, 1000000000))
        before = matrix.snapshot(self.root)
        self.other.unlink()
        (self.root / "added").mkdir()
        (self.root / "added.iso").write_bytes(b"image")
        self.assertEqual(self.found(before), {("gog/CONFIG", "removed"), ("added", "created"), ("added.iso", "created"),
                                              (".", "folder touched"), ("gog", "folder touched")})

    def test_the_report_names_the_file_with_sizes_times_and_hashes(self):
        before = matrix.snapshot(self.root)
        self.exe.write_bytes(b"three")
        change = next(c for c in matrix.changes(before, matrix.snapshot(self.root)) if c["path"].endswith("SK.EXE"))
        text = matrix.describe_change(str(self.root), change)
        for expected in ("content changed", str(self.exe), "3 bytes", "5 bytes", "modified ", change["before"]["sha256"],
                         change["after"]["sha256"]):
            self.assertIn(expected, text)

    def run_matrix(self, work, out, step):
        def fake(_validate, _root, row, *_rest):
            step()
            return {"edition": row[0], "label": row[1], "source": row[2], "ok": True, "manifest": "1"}

        argv = ["edition_matrix.py", "--validate", "unused", "--editions-root", str(self.root), "--work", str(work),
                "--out", str(out)]
        text = io.StringIO()
        with mock.patch.object(matrix, "validate_edition", fake), mock.patch("sys.argv", argv), \
                contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = matrix.main()
        return code, text.getvalue()

    def test_a_run_that_touches_an_original_fails_and_says_which(self):
        out = self.base / "out.json"
        code, text = self.run_matrix(self.base / "work", out, lambda: (self.root / "stray.iso").write_bytes(b"x"))
        summary = json.loads(out.read_text(encoding="utf-8"))
        self.assertEqual(code, 1)
        self.assertFalse(summary["originals_untouched"])
        stray = next(c for c in summary["original_changes"] if c["path"].endswith("stray.iso"))
        self.assertEqual(stray["change"], "created")
        self.assertIn("after " + matrix.EDITIONS[0][1], stray["seen"])
        self.assertIn(str(self.root / "stray.iso"), text)

    def test_a_run_that_only_reads_passes(self):
        out = self.base / "out.json"
        code, _text = self.run_matrix(self.base / "work", out, lambda: self.exe.read_bytes())
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(out.read_text(encoding="utf-8"))["original_changes"], [])

    def test_nothing_may_be_written_among_the_originals(self):
        for work, out in ((self.root, self.base / "out.json"), (self.root / "work", self.base / "out.json"),
                          (self.base / "work", self.root / "out.json")):
            with self.assertRaises(SystemExit):
                self.run_matrix(work, out, lambda: None)
        self.assertEqual(sorted(os.listdir(self.root)), ["gog"])


class ContractTests(unittest.TestCase):
    def setUp(self):
        self.contract = json.loads((ROOT / "tests" / "feature_contract.json").read_bytes().decode("utf-8"))

    def test_the_contract_lists_the_same_sources_as_the_tool(self):
        listed = {source["id"] for source in self.contract["edition_sources"]}
        self.assertEqual(listed, {matrix.row_id(row) for row in matrix.EDITIONS})

    def test_a_pending_source_needs_a_reason_and_no_result(self):
        broken = json.loads(json.dumps(self.contract))
        broken["edition_sources"].append({"id": "new", "edition": "gog-en", "label": "New", "pending": ""})
        self.assertTrue(any("pending needs a reason" in p for p in report.problems_of(broken)))
        broken["edition_sources"][-1]["pending"] = "not run yet"
        self.assertFalse(any("new" in p for p in report.problems_of(broken)))
        self.assertIn("not run yet", report.render(broken))

    def test_a_manifest_that_differs_between_platforms_is_a_problem(self):
        broken = json.loads(json.dumps(self.contract))
        broken["edition_results"]["linux"]["sources"][0]["manifest"] = "0" * 64
        self.assertTrue(any("differ between Windows and Linux" in p for p in report.problems_of(broken)))

    def test_a_modified_original_is_a_problem(self):
        broken = json.loads(json.dumps(self.contract))
        broken["edition_results"]["windows"]["originals_untouched"] = False
        self.assertTrue(any("not proven untouched" in p for p in report.problems_of(broken)))

    def test_a_verified_status_needs_a_passing_run_of_its_own_platform(self):
        broken = json.loads(json.dumps(self.contract))
        feature = next(f for f in broken["features"] if f["linux"]["status"] == "HEADLESS PASS")
        feature["linux"]["run"] = ["no-such-run"]
        self.assertTrue(any("not in the contract's runs" in p for p in report.problems_of(broken)))


if __name__ == "__main__":
    unittest.main()
