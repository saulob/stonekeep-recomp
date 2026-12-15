"""Original/prepared install validation in tools/build.ps1, run against synthetic installs in a temp folder."""
import hashlib
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
POWERSHELL = shutil.which("pwsh") or shutil.which("powershell")
FUNCTIONS = ("Write-Note", "Write-Warn", "Read-Ini", "Get-IniValue", "Get-Sha256", "Get-CatalogExecutables", "Get-KnownExeHashes", "Get-ExeCandidates",
             "Get-InstallRoot", "Get-PathKey", "Test-InsideFolder", "Get-SearchFolders", "Get-CdRoot", "Resolve-EntryPath",
             "Resolve-Original", "Test-KeyFile", "Test-OriginalInstall", "Show-Original")
EXE = b"stonekeep 1.2 executable"
PATCH = ("PATCH/SK_V12.EXE", "PATCH/WAHOOKA.S02", "PATCH/DOMBUR.S10")
COMMON = ("CONFIG", "DATA/GROUP01", "DATA/GROUP24", "CD/DATA/MASTER", "CD/DATA/VOICES")
EDITIONS = {"gog-en": None, "gog-fr": b"fr", "gog-de": b"de", "gog-ptbr": b"pt"}


def win(path):
    return path.replace("/", "\\")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def function_source():
    text = ""
    for name in ("_common.ps1", "build.ps1"):
        with open(os.path.join(ROOT, "tools", name), encoding="utf-8") as handle:
            text += handle.read() + "\n"
    parts = []
    for name in FUNCTIONS:
        start = text.index("function %s" % name)
        end = text.find("\nfunction ", start + 1)
        parts.append(text[start:end if end > 0 else len(text)])
    return ("[Console]::OutputEncoding = [Text.Encoding]::UTF8\n$script:DiscoveryDepth = 5\n$script:DiscoveryFolders = 20000\n" +
            "\n".join(parts))


def master(key):
    return b"master " + (key or b"en")


def native(key):
    return b"localized executable " + key


# As config/game_versions.ini: a localized release is identified by its own CD/DATA/SK.EXE, or by the official 1.2
# executable its PATCH folder keeps, which is the one the recompilation is lifted from.
def catalog():
    lines = []
    for section, key in EDITIONS.items():
        if key is None:
            exe, exe_data, required, extra = "SK.EXE", EXE, [], []
        else:
            exe, exe_data, required = "CD/DATA/SK.EXE", native(key), []
            extra = ["also_exe = PATCH/SK_V12.EXE|%d|%s" % (len(EXE), sha(EXE)), "code_sha256 = %s" % sha(EXE)]
        required += COMMON
        keys = ["%s|%d|%s" % (exe, len(exe_data), sha(exe_data)), "CD/DATA/VOICES|%d|" % len(b"CD/DATA/VOICES"), "CD/DATA/MASTER|%d|%s" % (len(master(key)), sha(master(key)))]
        lines += ["[%s]" % section, "name = Edition %s" % section, "version = 1.2", "exe = %s" % exe, "exe_size = %d" % len(exe_data),
                  "exe_sha256 = %s" % sha(exe_data)] + extra + ["required = %s" % "|".join(required), "key_files = %s" % ";".join(keys), ""]
    lines += ["[unsupported]", "name = Old", "exe = SK.EXE", "exe_sha256 = %s" % sha(EXE), "supported = 0",
              "required = SK.EXE|NEVER", "key_files = ", ""]
    return "\n".join(lines)


def populate(folder, edition, skip=()):
    key = EDITIONS[edition]
    names = set(COMMON) | ({"SK.EXE"} if key is None else set(PATCH) | {"CD/DATA/SK.EXE"})
    for rel in names - set(skip):
        path = os.path.join(folder, *rel.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as handle:
            handle.write(EXE if rel in ("SK.EXE", "PATCH/SK_V12.EXE") else native(key) if rel == "CD/DATA/SK.EXE" else
                         master(key) if rel == "CD/DATA/MASTER" else rel.encode())


@unittest.skipUnless(POWERSHELL, "PowerShell is not available")
class OriginalValidationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = os.path.realpath(self.temp.name)
        os.makedirs(os.path.join(self.base, "root", "config"))
        with open(os.path.join(self.base, "root", "config", "game_versions.ini"), "w", encoding="utf-8") as handle:
            handle.write(catalog())
        self.count = 0

    def folder(self, edition, skip=(), prepared=False, extra=None):
        self.count += 1
        path = os.path.join(self.base, "game%d" % self.count)
        populate(path, edition, skip)
        if prepared:
            with open(os.path.join(path, "install.ini"), "w", encoding="utf-8") as handle:
                handle.write("[install]\nname = Edition %s v1.2\nexe_sha256 = %s\n" % (edition, sha(EXE)))
        for rel, data in (extra or {}).items():
            target = os.path.join(path, *rel.split("/"))
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as handle:
                handle.write(data)
        return path

    def run_ps(self, game_path, body):
        script = os.path.join(self.base, "run.ps1")
        with open(script, "w", encoding="utf-8") as handle:
            handle.write("param([string]$GamePath)\n$script:Root = '%s'\n%s\n%s\n" % (os.path.join(self.base, "root"), function_source(), body))
        done = subprocess.run([POWERSHELL, "-NoProfile", "-NonInteractive", "-File", script, game_path],
                              capture_output=True, text=True, encoding="utf-8", timeout=120)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        return done.stdout

    def show(self, path):
        return self.run_ps(path, "Show-Original (Resolve-Original)")

    def warnings(self, path):
        return [line for line in self.show(path).splitlines() if "[warn]" in line]

    def test_each_edition_is_identified_and_valid(self):
        for edition in EDITIONS:
            out = self.run_ps(self.folder(edition), "Show-Original (Resolve-Original); (Test-OriginalInstall (Resolve-Original)).Edition")
            self.assertNotIn("[warn]", out, edition)
            self.assertEqual(out.split()[-1], edition)

    def test_english_original_does_not_need_the_patch_files(self):
        self.assertEqual(self.warnings(self.folder("gog-en")), [])

    def test_variant_requires_exact_media_marker(self):
        marker = "CD/MOVIES/FQUEEN6.MVE"
        base = catalog().split("[gog-en]")[1].split("[gog-fr]")[0]
        with open(os.path.join(self.base, "root", "config", "game_versions.ini"), "a", encoding="utf-8") as handle:
            handle.write("\n[test-repack]" + base + "variant_of = gog-en\nvariant_marker = %s|3|%s\n" % (marker, sha(b"new")))
        for data, expected in ((b"old", "gog-en"), (b"new", "test-repack")):
            path = self.folder("gog-en", extra={marker: data})
            self.assertEqual(self.run_ps(path, "(Test-OriginalInstall (Resolve-Original)).Edition").strip(), expected)

    def test_prepared_install_is_valid_and_reports_its_kind(self):
        for edition in EDITIONS:
            out = self.run_ps(self.folder(edition, prepared=True),
                              "$r = Test-OriginalInstall (Resolve-Original); '{0} {1} {2}' -f $r.Kind, $r.Edition, $r.Problems.Count")
            self.assertEqual(out.split(), ["prepared", edition, "0"])

    def test_original_folder_is_not_prepared(self):
        out = self.run_ps(self.folder("gog-fr"), "(Test-OriginalInstall (Resolve-Original)).Kind")
        self.assertEqual(out.strip(), "original")

    def test_localized_edition_is_found_through_the_patch_executable(self):
        out = self.show(self.folder("gog-ptbr"))
        self.assertIn("SK_V12.EXE", out)

    def test_the_1_2_executable_at_the_root_of_a_localized_install_is_enough(self):
        path = self.folder("gog-fr", skip=PATCH, extra={"SK.EXE": EXE})
        out = self.run_ps(path, "Show-Original (Resolve-Original); (Test-OriginalInstall (Resolve-Original)).Edition")
        self.assertNotIn("[warn]", out)
        self.assertEqual(out.split()[-1], "gog-fr")

    def test_the_corrected_scripts_are_not_required(self):
        self.assertEqual(self.warnings(self.folder("gog-de", skip=("PATCH/WAHOOKA.S02", "PATCH/DOMBUR.S10"))), [])

    def test_a_localized_install_without_the_1_2_executable_names_its_edition(self):
        out = self.fails(self.folder("gog-fr", skip=PATCH))
        self.assertIn("No supported SK.EXE found", out)
        self.assertIn("Edition gog-fr identified", out)
        self.assertIn("official 1.2 executable", out)

    def test_incomplete_original_is_reported_once_for_the_identified_edition_only(self):
        lines = self.warnings(self.folder("gog-en", skip=("DATA/GROUP24", "CD/DATA/VOICES")))
        self.assertEqual(len(lines), 1)
        self.assertIn("Edition gog-en", lines[0])
        self.assertIn("DATA/GROUP24, CD/DATA/VOICES", lines[0])

    def test_no_edition_other_than_the_identified_one_is_mentioned(self):
        out = self.show(self.folder("gog-en", skip=("CONFIG",)))
        for other in ("gog-fr", "gog-de", "gog-ptbr", "WAHOOKA", "DOMBUR"):
            self.assertNotIn(other, out)

    def test_prepared_install_missing_a_file_is_rejected(self):
        lines = self.warnings(self.folder("gog-ptbr", skip=("DATA/GROUP01",), prepared=True))
        self.assertEqual(len(lines), 1)
        self.assertIn("DATA/GROUP01", lines[0])

    def test_data_that_differs_from_the_identified_edition_is_rejected(self):
        lines = self.warnings(self.folder("gog-en", extra={"CD/DATA/MASTER": b"corrupt"}))
        self.assertEqual(len(lines), 1)
        self.assertIn("differ", lines[0])
        self.assertIn("CD/DATA/MASTER", lines[0])

    def test_changed_key_file_of_an_identified_edition_is_reported(self):
        self.assertEqual(self.warnings(self.folder("gog-de", extra={"PATCH/WAHOOKA.S02": b"x"})), [])
        lines = self.warnings(self.folder("gog-de", extra={"CD/DATA/MASTER": b"damaged"}))
        self.assertEqual(len(lines), 1)
        self.assertIn("differ", lines[0])

    def test_wrong_executable_hash_is_rejected(self):
        path = self.folder("gog-en", extra={"SK.EXE": b"another build"})
        done = subprocess.run([POWERSHELL, "-NoProfile", "-NonInteractive", "-File", self.write_runner(path)],
                              capture_output=True, text=True, encoding="utf-8", timeout=120)
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("No supported SK.EXE found", done.stdout + done.stderr)

    def write_runner(self, path):
        script = os.path.join(self.base, "wrong.ps1")
        with open(script, "w", encoding="utf-8") as handle:
            handle.write("$ErrorActionPreference = 'Stop'\n$script:Root = '%s'\n$GamePath = '%s'\n%s\nShow-Original (Resolve-Original)\n" % (
                os.path.join(self.base, "root"), path, function_source()))
        return script

    def test_prepared_install_is_found_by_auto_discovery_of_its_folder(self):
        path = self.folder("gog-ptbr", prepared=True)
        self.assertEqual(self.run_ps(os.path.join(path, "install.ini"), "(Resolve-Original).Dir").strip().replace("\\", "/"), path.replace("\\", "/"))



    # --- recursive discovery -------------------------------------------------------------------------------------
    def selection(self, name="sel"):
        path = os.path.join(self.base, name)
        os.makedirs(path, exist_ok=True)
        return path

    def nested(self, selection, levels, edition="gog-en", skip=()):
        path = os.path.join(selection, *["level%d" % i for i in range(levels)])
        populate(path, edition, skip)
        return path

    def resolved_dir(self, selection):
        return self.run_ps(selection, "(Resolve-Original).Dir").strip()

    def fails(self, selection):
        done = subprocess.run([POWERSHELL, "-NoProfile", "-NonInteractive", "-File", self.write_runner(selection)],
                              capture_output=True, text=True, encoding="utf-8", timeout=120)
        self.assertNotEqual(done.returncode, 0)
        return done.stdout + done.stderr

    def test_the_install_is_found_from_the_selected_folder_down_to_five_levels(self):
        for levels in range(0, 6):
            selection = self.selection("depth%d" % levels)
            root = self.nested(selection, levels)
            self.assertEqual(os.path.normcase(self.resolved_dir(selection)), os.path.normcase(root), levels)

    def test_the_sixth_level_is_outside_the_search(self):
        selection = self.selection("deep")
        self.nested(selection, 6)
        self.assertIn("No SK.EXE", self.fails(selection))

    def test_the_patch_executable_of_a_nested_install_gives_the_install_root(self):
        selection = self.selection("patched")
        root = self.nested(selection, 2, "gog-de")
        self.assertEqual(os.path.normcase(self.resolved_dir(selection)), os.path.normcase(root))

    def test_a_cd_folder_beside_the_install_folder_is_used(self):
        selection = self.selection("sibling")
        install = os.path.join(selection, "C")
        populate(install, "gog-en", skip=("CD/DATA/MASTER", "CD/DATA/VOICES"))
        for rel in ("DATA/MASTER", "DATA/VOICES"):
            target = os.path.join(selection, "CD", *rel.split("/"))
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as handle:
                handle.write(master(None) if rel == "DATA/MASTER" else ("CD/" + rel).encode())
        out = self.run_ps(selection, "Show-Original (Resolve-Original)")
        self.assertNotIn("[warn]", out)
        self.assertIn(win(os.path.join(selection, "C")), out)

    def test_the_valid_install_is_chosen_over_an_incomplete_one_found_first(self):
        selection = self.selection("several")
        self.nested(selection, 0, skip=("DATA/GROUP24",))
        good = os.path.join(selection, "z_good")
        populate(good, "gog-fr")
        self.assertEqual(os.path.normcase(self.resolved_dir(selection)), os.path.normcase(good))

    def test_an_incomplete_install_is_still_reported_when_it_is_the_only_one(self):
        selection = self.selection("only")
        self.nested(selection, 1, skip=("DATA/GROUP24",))
        lines = [line for line in self.run_ps(selection, "Show-Original (Resolve-Original)").splitlines() if "[warn]" in line]
        self.assertEqual(len(lines), 1)
        self.assertIn("DATA/GROUP24", lines[0])

    def test_paths_with_spaces_and_accents_are_searched(self):
        selection = os.path.join(self.base, "Instalação do Stonekeep")
        os.makedirs(selection)
        root = self.nested(selection, 1, "gog-ptbr")
        self.assertEqual(os.path.normcase(self.resolved_dir(selection)), os.path.normcase(root))

    @unittest.skipUnless(os.name == "nt", "junctions are a Windows feature")
    def test_a_junction_to_a_folder_outside_the_selection_is_not_followed(self):
        outside = self.selection("outside")
        self.nested(outside, 0)
        selection = self.selection("inside")
        done = subprocess.run(["cmd", "/c", "mklink", "/J", win(os.path.join(selection, "link")), win(outside)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("No SK.EXE", self.fails(selection))

    @unittest.skipUnless(os.name == "nt", "junctions are a Windows feature")
    def test_a_junction_cycle_ends_the_search(self):
        selection = self.selection("cycle")
        root = self.nested(selection, 1)
        done = subprocess.run(["cmd", "/c", "mklink", "/J", win(os.path.join(root, "again")), win(selection)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertEqual(os.path.normcase(self.resolved_dir(selection)), os.path.normcase(root))

    def test_a_cd_executable_is_never_lifted(self):
        for name, data, named in (("unknown", b"some executable", None), ("known", native(b"pt"), "Edition gog-ptbr identified")):
            selection = self.selection("native-" + name)
            target = os.path.join(selection, "CD", "DATA", "SK.EXE")
            os.makedirs(os.path.dirname(target))
            with open(target, "wb") as handle:
                handle.write(data)
            out = self.fails(selection)
            self.assertIn("No supported SK.EXE found", out)
            self.assertIn("SHA-256", out)
            if named:
                self.assertIn(named, out)


class RealCatalogTests(unittest.TestCase):
    def sections(self):
        with open(os.path.join(ROOT, "config", "game_versions.ini"), encoding="utf-8") as handle:
            text = handle.read()
        return [(name, dict(re.findall(r"^(\w+)\s*=\s*(.*)$", body, re.M)))
                for name, body in re.findall(r"^\[([^\]]+)\]\n(.*?)(?=^\[|\Z)", text, re.M | re.S)]

    def test_every_edition_playing_one_code_is_told_apart_by_its_own_executable_and_key_files(self):
        shared = {}
        for name, fields in self.sections():
            if "variant_of" in fields:
                self.assertIn("variant_marker", fields, name)  # the same files as its base, told apart by one more
                continue
            if fields.get("supported") != "0" and "exe_sha256" in fields:
                shared.setdefault(fields.get("code_sha256", fields["exe_sha256"]), []).append((name, fields))
        self.assertTrue(any(len(group) == 5 for group in shared.values()))  # the four GOG.com editions and the retail CD
        for group in shared.values():
            masters = [f["key_files"].split(";")[-1] for _, f in group]
            self.assertEqual(len(set(masters)), len(group))
            self.assertEqual(len({f["exe_sha256"] for _, f in group}), len(group))
            for name, fields in group:
                self.assertFalse(any(rel.upper().startswith("PATCH/") for rel in fields["required"].split("|")), name)
                if "also_exe" in fields:
                    self.assertEqual(fields["also_exe"].split("|")[2], fields.get("code_sha256", fields["exe_sha256"]), name)

    def test_every_supported_edition_is_complete_from_its_cd_alone(self):
        from_cd = re.compile(r"CD(/.*)?|CONFIG|DATA(/GROUP\d\d)?")  # what a CD holds, or its installer makes
        editions = [(n, f) for n, f in self.sections() if f.get("supported") != "0" and "exe_sha256" in f]
        self.assertGreaterEqual(len(editions), 5)
        for name, fields in editions:
            paths = fields["required"].split("|") + [key.split("|")[0] for key in fields["key_files"].split(";")]
            self.assertEqual([path for path in paths if not from_cd.fullmatch(path)], [], name)

    def test_script_fixes_are_a_few_byte_edits_inside_the_script(self):
        fixes = {fields["script"]: fields for _, fields in self.sections() if "script" in fields}
        self.assertEqual(sorted(fixes), ["DOMBUR.S10", "WAHOOKA.S02"])
        for name, fields in fixes.items():
            to_size = int(fields["to"].split("|")[0])
            end = changed = 0
            for edit in fields["edits"].split(";"):
                offset, data = edit.split(":")
                self.assertGreaterEqual(int(offset), end, name)
                end = int(offset) + len(data) // 2
                changed += len(data) // 2
            self.assertLessEqual(end, to_size, name)
            self.assertLess(changed, 32, name)


if __name__ == "__main__":
    unittest.main()
