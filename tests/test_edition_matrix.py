"""tools/edition_matrix.py: what it may delete, how it reads the importer's output, and what the parity report demands of it."""
import importlib.util
import json
import os
import tempfile
import unittest
from pathlib import Path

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

    def test_the_snapshot_sees_a_changed_original(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder, "SK.EXE")
            target.write_bytes(b"one")
            before = matrix.snapshot(folder)
            self.assertEqual(before, matrix.snapshot(folder))
            target.write_bytes(b"three")
            self.assertNotEqual(before, matrix.snapshot(folder))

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
