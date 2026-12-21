"""The swap of an installed edition: every rename goes through the retrying step, every message it can show is translated,
and the synthetic regressions that exercise it are part of the retail tests the importer focus runs."""
import re
import unittest
from pathlib import Path

from source_text import SourceText

ROOT = Path(__file__).resolve().parent.parent
TRANSLATIONS = ROOT / "assets" / "translations"


def read(*parts):
    return SourceText(ROOT.joinpath(*parts).read_text(encoding="utf-8"), "/".join(map(str, parts)))


def phrases(language):
    rows = {}
    for line in read("assets", "translations", language + ".interface.txt").splitlines():
        if line.startswith("Phrase::"):
            english, text = line[len("Phrase::"):].split("\t", 1)
            rows[english] = text
    return rows


class SwapTests(unittest.TestCase):
    def test_every_rename_of_the_import_goes_through_the_retrying_step(self):
        source = read("src", "core", "install.cpp")
        self.assertEqual(len(re.findall(r"std::filesystem::rename\(", source)), 1)
        self.assertIn("options.rename(from, to)", source)
        self.assertIn("IsBusy(ec)", source)
        self.assertEqual(len(re.findall(r"= Move\(options, ", source)), 4)

    def test_the_messages_of_the_swap_are_translated_without_trailing_blanks(self):
        source = read("src", "core", "install.cpp")
        texts = re.findall(r'"((?:cannot (?:replace the existing installation|commit the installation|restore the installation of an '
                           r'interrupted import|remove the backup of an earlier import))[^"]*)"', source)
        texts += re.findall(r'constexpr const char\* k\w+ =\s*"([^"]+)"', source)
        self.assertEqual(len(texts), 11)
        english, brazilian = phrases("en"), phrases("pt-BR")
        for text in texts:
            key = text.rstrip(" :")
            matches = [phrase for phrase in english if text.startswith(phrase) or key == phrase.rstrip(" :")]
            self.assertTrue(matches, text)
            for phrase in matches:
                self.assertIn(phrase, brazilian, phrase)
        for language in ("en", "pt-BR"):
            for line in read("assets", "translations", language + ".interface.txt").splitlines()[-400:]:
                if "interrupted import" in line or "earlier import" in line or "Close any program" in line:
                    self.assertEqual(line, line.rstrip(), line)

    def test_a_failed_swap_reports_the_step_the_error_and_the_rollback_in_the_log_only(self):
        source = read("src", "core", "install.cpp")
        for field in ("step=", "operation=", "native_error=", "attempts=", "from=", "to=", "rollback=", "previous="):
            self.assertIn(field, source)
        self.assertIn('Log().Error("import transaction failed: "', source)
        message = re.search(r'result\.error = "cannot commit the installation: "', source)
        self.assertIsNone(message, "the player's message holds no path; the paths are in result.transaction")

    def test_the_import_lock_is_held_before_anything_is_recovered_or_changed_and_to_the_end(self):
        source = read("src", "core", "install.cpp")
        lock = source.index("const FileLock lock(")
        for later in ("SettleBackup(options, destination, previous, &result)", "create_directory(staging", "EnsureDirectory(staging_root"):
            self.assertLess(lock, source.index(later), later)
        self.assertLess(lock, source.index("PreserveUserData(destination, staging"))
        self.assertEqual(source.count("FileLock"), 1)
        header = read("src", "core", "file_lock.h")
        self.assertIn("FILE_FLAG_DELETE_ON_CLOSE", read("src", "core", "file_lock.cpp"))
        self.assertIn("flock(fd, LOCK_EX | LOCK_NB)", read("src", "core", "file_lock.cpp"))
        self.assertNotIn("PID", header)
        self.assertIn("src/core/file_lock.cpp", read("CMakeLists.txt"))

    def test_the_regressions_are_part_of_the_retail_tests(self):
        source = read("tests", "retail_tests.cpp")
        main = source[source.index("int main("):]
        for name in ("TestConsecutiveImports", "TestSwapFailures", "TestFileLock", "TestImportLock", "TestPreinstalledArchive",
                     "TestReimportKeepsSaves"):
            self.assertIn(name + "(temp);", main)
        self.assertIn("rename_attempts", source)
        self.assertIn("#ifdef _WIN32", source[source.index("void TestSwapFailures"):])


if __name__ == "__main__":
    unittest.main()
