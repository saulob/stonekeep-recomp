"""Localized game text is the releases' own: the executable's messages (tools/original_messages.py), the book records
and the intro's title card. STONEKEEP_EDITIONS, a folder holding the English, French, German and Brazilian Portuguese
releases (read only), adds the comparison with their SK.EXE."""
import importlib.util
import os
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TRANSLATIONS = ROOT / "assets" / "translations"
EDITIONS = os.environ.get("STONEKEEP_EDITIONS")

spec = importlib.util.spec_from_file_location("original_messages", ROOT / "tools" / "original_messages.py")
original = importlib.util.module_from_spec(spec)
spec.loader.exec_module(original)

KEPT_ENGLISH = {
    "fr": {"Unable to save game.", "Error during digital audio initialization.", "Internal error allocating low memory"},
    "de": {"Stonekeep requires a VGA or Super VGA card."},
    "pt-BR": {"Unable to load drum data for FM music."},
}
CODEC_TABLES = {"fr": "k_french", "de": "k_german", "pt-BR": "k_portuguese"}


def conversions(text):
    return re.findall(r"%[-+ 0#]*\d*(?:\.\d+)?(?:hh|h|ll|l|z)?[diuxXcsfp]", text)


def caption_characters(language):
    source = (ROOT / "src" / "common" / "sk_l10n.c").read_text(encoding="utf-8")
    body = source[source.index("static const cell_t " + CODEC_TABLES[language]):]
    body = body[:body.index("};")]
    return {chr(int(code, 16)) for _, code in re.findall(r"\{ (0x[0-9A-Fa-f]{2}), (0x[0-9A-Fa-f]{4}) \}", body)}


def book_labels(language):
    text = (TRANSLATIONS / (language + ".book.txt")).read_text(encoding="utf-8")
    return [line.split("\t", 1)[1] for line in text.splitlines() if line.startswith("L\t")]


class Packs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.messages = original.load_manifest()["messages"]

    def test_the_manifest_names_the_messages_the_runtime_replaces(self):
        keys = [message["key"] for message in self.messages]
        self.assertEqual((38, 38), (len(keys), len(set(keys))))
        source = (ROOT / "tests" / "exit_text_tests.cpp").read_text(encoding="utf-8")
        listed = []
        for name in ("kFarewell", "kEnding", "kMessages"):
            body = source[source.index("const char* const %s[] = {" % name):]
            listed += re.findall(r'^    "(.*)",$', body[:body.index("};")], re.MULTILINE)
        self.assertEqual(listed, keys)
        for language in ("en", "pt-BR"):
            catalog = (original.PACKS / (language + ".interface.txt")).read_text(encoding="utf-8")
            listed = {original.unescape(line.partition("\t")[0]) for line in catalog.splitlines()[1:]}
            self.assertEqual(set(), listed & set(keys), language)

    def test_every_row_is_the_recorded_release_text(self):
        for language in original.TRANSLATED:
            rows = original.pack_rows(language)
            for message in self.messages:
                self.assertEqual(message[language]["sha256"], original.text_sha256(rows[message["key"]]),
                                 "%s: %s" % (language, message["key"]))

    def test_only_the_messages_a_release_lacks_stay_english(self):
        for language in original.TRANSLATED:
            rows = original.pack_rows(language)
            keys = [message["key"] for message in self.messages]
            self.assertEqual(KEPT_ENGLISH[language], {key for key in keys if rows[key] == key}, language)
            self.assertEqual(KEPT_ENGLISH[language],
                             {m["key"] for m in self.messages if "english" in m[language]}, language)

    def test_the_rows_keep_the_arguments_and_fit_the_font_and_buffers(self):
        for language in original.TRANSLATED:
            rows = original.pack_rows(language)
            drawn = caption_characters(language)
            for message in self.messages:
                key, text = message["key"], rows[message["key"]]
                self.assertEqual(conversions(key), conversions(text), key)
                self.assertEqual([], [c for c in text if ord(c) >= 0x80 and c not in drawn], "%s: %s" % (language, key))
                if "line" in message:
                    self.assertLess(len(text.encode("utf-8")) + 2, original.DEATH_SLOT, text)
                else:
                    self.assertLess(len(text), 120, text)

    def test_no_book_record_is_written_for_a_release_that_has_none(self):
        english = book_labels("en")
        self.assertEqual(389, len(english))
        self.assertEqual(english, book_labels("pt-BR"))
        without_orb = [label for label in english if label != "item_shad_orb"]
        for language in ("fr", "de"):
            self.assertEqual(without_orb, book_labels(language), language)

    def test_the_intro_title_card_is_subtitled_only_where_a_release_does(self):
        for language, card in (("en", None), ("de", None), ("fr", "Dix ans plus tard"), ("pt-BR", "Dez anos depois")):
            text = (TRANSLATIONS / (language + ".video.txt")).read_text(encoding="utf-8")
            if card:
                self.assertIn(card, text, language)
            else:
                for invented in ("Ten years later", "Zehn Jahre sp"):
                    self.assertNotIn(invented, text, language)


@unittest.skipUnless(EDITIONS, "set STONEKEEP_EDITIONS to the folder that holds the releases")
class Releases(unittest.TestCase):
    def test_the_packs_match_each_releases_executable(self):
        self.assertEqual([], original.verify(EDITIONS))

    def test_the_recorded_sites_are_the_ones_the_code_matching_finds(self):
        try:
            import capstone  # noqa: F401
        except ImportError:
            self.skipTest("needs capstone (tools/setup.ps1 -Research)")
        self.assertEqual([], original.locate(EDITIONS))


if __name__ == "__main__":
    unittest.main()
