"""The game text comes from the original releases; the program's interface is English or Brazilian Portuguese."""
import pathlib
import unittest

from source_text import SourceText

ROOT = pathlib.Path(__file__).resolve().parents[1]
PACKS = ROOT / "assets" / "translations"
LANGUAGES = {"en", "pt-BR", "fr", "de"}


def with_packs(*kinds):
    return set.intersection(*({p.name.split(".")[0] for p in PACKS.glob("*.%s.txt" % kind)} for kind in kinds))


def source(*parts):
    return SourceText(ROOT.joinpath("src", *parts).read_text(encoding="utf-8"), "/".join(map(str, ("src",) + parts)))


class SupportedLanguagesTest(unittest.TestCase):
    def test_language_selector(self):
        self.assertEqual(LANGUAGES, with_packs("subtitles", "ccfont"))

    def test_the_interface_has_english_and_brazilian_portuguese_only(self):
        self.assertEqual({"en", "pt-BR"}, with_packs("interface"))
        self.assertEqual({"fr", "de", "pt-BR"}, with_packs("messages"))

    def test_interface_language_follows_game_text(self):
        self.assertNotIn("Interface language", source("launcher", "launcher_pages.cpp"))
        self.assertNotIn("interface_language", source("core", "settings.h"))
        for program in ("launcher", "runtime"):
            self.assertIn("sk::SetUiLanguage(sk::InterfaceLanguageFor(", source(program, "main.cpp"), program)

    def test_no_pack_of_another_language(self):
        self.assertEqual(LANGUAGES, {p.name.split(".")[0] for p in PACKS.glob("*.txt")})


if __name__ == "__main__":
    unittest.main()
