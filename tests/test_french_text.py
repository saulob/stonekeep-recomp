"""The French text in the original executables, without starting the game.

The routines that load the fonts, read the book and place each glyph run under Unicorn on the release's own resources: the
official 1.2 code every edition plays, before and after the correction, and the French 1.05 code as the reference."""
import hashlib
import os
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tests"), os.path.join(ROOT, "tools")]

import french_text as french
import german_text as book
import test_german_text as machine

FRENCH = {
    "sha256": french.EXE_SHA256, "load_font": 0x428418, "open": 0x41BC70, "size": 0x41BF50, "read": 0x41C100, "close": 0x41C1D0,
    "glyphs": 0x624180, "show": 0x49A9F2, "resource": 0x40EEC0, "lock": 0x40E9B0, "unlock": 0x40EA30, "member": 0x498D3C, "picture": 0x498DE1,
    "loaded": 0x5CA8B0, "loaded_size": 0x5CA8A4, "blit": 0x40C630, "truncated": 0x652390, "font": 0x627740, "cursor": (0x652398, 0x652396),
    "selector": None,
}
EXE = french.release_exe()


def setUpModule():
    if not EXE:
        raise unittest.SkipTest("BLOCKED: neither STONEKEEP_EDITIONS nor game/prepared holds the French release (DATA/GROUP24 and its SK.EXE)")
    if not os.path.isfile(machine.OFFICIAL_EXE):
        raise unittest.SkipTest("BLOCKED: no original SK.EXE in game/prepared")


def glyphs(draws):
    return [draw for draw in draws if draw[3]]


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.release = french.read_release(EXE)
        cls.corrected = french.correct(cls.release)
        cls.before = book.parse_book(book.cipher(cls.release[french.BOOK]))
        cls.after = book.parse_book(book.cipher(cls.corrected[french.BOOK]))

    def game(self, files, font, addresses=machine.OFFICIAL):
        game = machine.Game(addresses, machine.OFFICIAL_EXE if addresses is machine.OFFICIAL else EXE)
        game.load_font(files[font], machine.MENU_FONT_ID if font == french.MENU_FONT else machine.BOOK_FONT_ID)
        return game

    def letters(self, draws):
        """What the player reads, from the pictures: each glyph as the character the release's fonts draw with it."""
        names = {}
        for font in (french.BOOK_FONT, french.MENU_FONT):
            cells = book.read_font(self.release[font])
            for letter, slot in french.RELEASE_SLOTS.items():
                if letter not in "Çï":
                    names.setdefault(cells[french.ORDER.index(slot)], letter)
        moved = set(french.RELEASE_SLOTS.values()) - {"i"}
        return "".join(names.get(cell, "?" if slot in moved else slot) for slot, _, _, cell in glyphs(draws))

    def text(self, label):
        """The text of a label as its first record has it (a few are there twice), without commands, spaces and blank lines."""
        pieces = [french.decode(piece) for piece in next(found for name, found in self.before if name == label)]
        out, inside = "", False
        for char in "".join(pieces):
            inside = char == "[" or inside and char != "]"
            if not inside and char not in "] ~_":
                out += char
        return out.replace("ï", "i")


class MenuTests(Base):
    def test_the_uncorrected_menu_swaps_and_loses_letters(self):
        text = self.letters(self.game(self.release, french.MENU_FONT).show(self.before, "mm_options"))
        self.assertNotIn("Musique", text)
        self.assertNotIn("Luminosité", text)

    def test_the_corrected_menus_are_complete(self):
        game = self.game(self.corrected, french.MENU_FONT)
        for page, words in (("mm_root", ("Sauverpartie", "Chargerpartie", "Options", "Retourpartie", "Nouvellepartie", "Quitter")),
                            ("mm_options", ("Musique", "EffetsSonores", "Sensibilitésouris", "Luminosité")),
                            ("mm_game_saved", ("Partiesauvée", "Annuler")), ("mm_quit", ("Quitter?", "Oui", "Non"))):
            with self.subTest(page=page):
                text = self.letters(game.show(self.after, page))
                for word in words:
                    self.assertIn(word, text)

    def test_every_menu_has_the_glyphs_of_the_french_game(self):
        pages = sorted({label for label, _ in self.before if label.startswith("mm_")})
        self.assertGreaterEqual(len(pages), 8)
        reference = self.game(self.release, french.MENU_FONT, FRENCH)
        corrected = self.game(self.corrected, french.MENU_FONT)
        for page in pages:
            with self.subTest(page=page):
                expected, actual = glyphs(reference.show(self.before, page)), glyphs(corrected.show(self.after, page))
                self.assertTrue(expected)
                self.assertEqual([draw[3] for draw in actual], [draw[3] for draw in expected])
                self.assertEqual([draw for draw, other in zip(actual, expected) if abs(draw[2] - other[2]) > 1], [], "a glyph is too high or low")


class BookTests(Base):
    def plain_labels(self):
        return [label for label in sorted({label for label, _ in self.before})
                if not (label.startswith("mm_") or label.endswith(("_stats", "_stats1", "_stats2")))]

    def test_the_uncorrected_scrolls_swap_and_lose_letters(self):
        game = self.game(self.release, french.BOOK_FONT)
        self.assertNotEqual(self.letters(game.show(self.before, "game_scroll002")), self.text("game_scroll002"))

    def test_every_text_is_what_its_record_says(self):
        """Read from the pictures drawn, letter by letter: a lost or swapped one shows."""
        game = self.game(self.corrected, french.BOOK_FONT)
        compared = 0
        for label in self.plain_labels():
            source = b"".join(piece for name, pieces in self.before if name == label for piece in pieces)
            if b"[FUNCTION" in source:
                continue
            with self.subTest(label=label):
                self.assertEqual(self.letters(game.show(self.after, label)).replace("_", ""), self.text(label))
            compared += 1
            game.next = game.member + machine.MEMBER_BYTES
        self.assertGreater(compared, 250)

    def test_every_text_is_drawn_as_the_french_game_drew_it(self):
        """The same glyphs at the same places. The game widens the space after a character in the slot of the full stop, where
        the French fonts have the colon: lines with either move by that space. The digits of level05a_y01_x26 came out as accents
        in the French game, and its magic pages have two states in each other's place."""
        reference, corrected = self.game(self.release, french.BOOK_FONT, FRENCH), self.game(self.corrected, french.BOOK_FONT)
        exact = 0
        for label in self.plain_labels():
            if label == "level05a_y01_x26" or label.endswith("_magic"):
                continue
            with self.subTest(label=label):
                expected, actual = glyphs(reference.show(self.before, label)), glyphs(corrected.show(self.after, label))
                self.assertEqual([draw[3] for draw in actual], [draw[3] for draw in expected])
                exact += [draw[1:] for draw in actual] == [draw[1:] for draw in expected]
                for game in (reference, corrected):
                    game.next = game.member + machine.MEMBER_BYTES
        self.assertGreater(exact, 100)

    def test_digits_in_a_text_are_digits(self):
        self.assertIn("D3G2G4D2D", self.letters(self.game(self.corrected, french.BOOK_FONT).show(self.after, "level05a_y01_x26")))

    def test_the_skills_and_states_of_every_member(self):
        game = self.game(self.corrected, french.BOOK_FONT)
        skill = ("nonformé",) + ("nondoué",) * 2 + ("rangdemaître",) * 7
        for member in ("farleigh", "karzak", "dombur", "skuz", "enigma", "wahooka"):
            for value in range(1, 11):
                with self.subTest(member=member, value=value):
                    for offset in (machine.STRENGTH, machine.AGILITY, machine.HEALTH):
                        game.set_member(offset, value)
                    game.set_member(machine.MAGIC, min(value, 6) - 1)
                    game.set_member(machine.FIGHTING, value)
                    text = self.letters(game.show(self.after, member + "_stats"))
                    game.next = game.member + machine.MEMBER_BYTES
                    self.assertIn(skill[value - 1], text)
        game.machine.write(game.member, b"\1\0" * (machine.MEMBER_BYTES // 2))
        game.set_member(machine.MEMBER_INDEX, 0)
        game.set_member(machine.CONSCIOUS, 0)
        self.assertIn("Inconscient", self.letters(game.show(self.after, "farleigh_magic")))

    def test_numbers_are_digits(self):
        """The French program wrote its numbers in the slots of its fonts; the 1.2 code writes plain digits."""
        for name in (french.BOOK_FONT, french.MENU_FONT):
            old, new = book.read_font(self.release[name]), book.read_font(self.corrected[name])
            for digit in "0123456789":
                self.assertEqual(new[french.ORDER.index(digit)], old[french.ORDER.index(french.RELEASE_SLOTS[digit])])


class ResourceTests(Base):
    def test_the_correction_is_the_one_proven_here(self):
        """The SHA-256 that tests/french_text_tests.cpp asks of the C++ code."""
        for name in french.RESOURCES:
            self.assertEqual(hashlib.sha256(self.corrected[name]).hexdigest(), french.CORRECTED_SHA256[name], name)

    def test_the_corrected_book_fits_the_game(self):
        self.assertEqual([label for label, _ in self.before], [label for label, _ in self.after])
        for label, pieces in self.after:
            for piece in pieces:
                self.assertLessEqual(len(piece) + 7, book.LINE_LIMIT, label)
                self.assertLess(max(piece, default=0), 0x80, label)

    def test_a_corrected_book_is_refused(self):
        with self.assertRaises(book.Unusable):
            french.correct(self.corrected)


if __name__ == "__main__":
    unittest.main()
