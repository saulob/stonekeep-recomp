"""tools/edition_matrix.py: what it may delete, how it reads the importer's output, and what the parity report demands of it."""
import contextlib
import importlib.util
import io
import json
import os
import tempfile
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
        ids = {edition for edition, _label, _tail, _options in matrix.EDITIONS}
        self.assertEqual(ids, {"gog-en", "gog-fr", "gog-de", "gog-ptbr", "retail-en"})
        retail = [(tail, options) for edition, _label, tail, options in matrix.EDITIONS if edition == "retail-en"]
        self.assertEqual(len(retail), 5, "the installed copy with its ISO, the CUE with and without the patch ZIP, the ISO and the CUE alone")
        self.assertIn(("Stonekeep_1995/stonkeep/STONKEEP", ("--no-official-patch",)), retail)
        self.assertIn(("Stonekeep (1995)(Interplay).iso", ("--cd-alone", "--no-official-patch")), retail)
        alone = {edition for edition, _label, _tail, options in matrix.EDITIONS if "--cd-alone" in options}
        self.assertEqual(alone, ids, "every edition is also imported from its CD alone")
        self.assertEqual(len({matrix.source_id(t, o) for _e, _l, t, o in matrix.EDITIONS}), len(matrix.EDITIONS))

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
        self.assertEqual(matrix.same_source_problems(same), [])
        same[1]["manifest"] = "3"
        self.assertEqual(len(matrix.same_source_problems(same)), 1)

    def test_only_the_official_1_2_executable_is_given_to_the_emulated_checks(self):
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "EnglishGOG").mkdir()
            Path(folder, "EnglishGOG", "SK.EXE").write_bytes(b"not the 1.2 executable")
            self.assertIsNone(matrix.find_code_exe(folder))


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
        self.assertEqual(listed, {matrix.source_id(tail, options) for _edition, _label, tail, options in matrix.EDITIONS})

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
