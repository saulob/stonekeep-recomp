"""The German text of issue 1 in the original executables, without starting the game.

The routines that load the fonts, read the book and place each glyph run under Unicorn on the release's own resources: the
official 1.2 code every edition plays, before and after the correction, and the German 1.1 code as the reference. Drawing is
replaced by a record of what would be drawn, which some checks compose into a picture in memory."""
import hashlib
import os
import re
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tools", "unicorn"), os.path.join(ROOT, "tools"),
                os.path.join(ROOT, "third_party", "pcrecomp", "tools", "le")]

try:
    import emu_core
    import german_text as german
    import sk_maps
    from le_parse import OBJ_EXEC, OBJ_WRITE, LEImage
    from run_lift import KNOWN_SHA256, LOAD_BASE
except ImportError as error:
    raise unittest.SkipTest("ESSENTIAL: Unicorn and Capstone are missing (%s); tools/setup.ps1 -Research creates the environment" % error)

OFFICIAL = {
    "sha256": KNOWN_SHA256, "load_font": 0x428394, "open": 0x41BBF0, "size": 0x41BED0, "read": 0x41C080, "close": 0x41C150,
    "glyphs": 0x623F2C, "show": 0x498E6E, "resource": 0x40EEC0, "lock": 0x40E9B0, "unlock": 0x40EA30, "member": 0x4975D4, "picture": 0x497679,
    "loaded": 0x5CA65C, "loaded_size": 0x5CA650, "blit": 0x40C630, "truncated": 0x65200C, "font": 0x6274EC, "cursor": (0x652014, 0x652012),
    "selector": 0x4A8AC5,
}
GERMAN = {
    "sha256": german.EXE_SHA256, "load_font": 0x427D4F, "open": 0x41B6F0, "size": 0x41B9D0, "read": 0x41BB80, "close": 0x41BC50,
    "glyphs": 0x624150, "show": 0x497991, "resource": 0x40EB10, "lock": 0x40E650, "unlock": 0x40E6D0, "member": 0x4960C8, "picture": 0x496163,
    "loaded": 0x5CA880, "loaded_size": 0x5CA874, "blit": 0x40C460, "truncated": 0x652230, "font": 0x627710, "cursor": (0x652238, 0x652236),
    "selector": None,
}
LIMITS = emu_core.Limits(instructions=1_000_000, timeout_ms=5_000)
SCRATCH, SCRATCH_SIZE = 0x0E000000, 0x40000
FLAT_SELECTOR = 0x10
DRAW_PAGE, BOOK_FONT_ID, MENU_FONT_ID = 1, 0, 2
BOX = (60, 20)
TRANSPARENT = 1
MEMBER_BYTES = 0x240
MEMBER_INDEX, STRENGTH, AGILITY, HEALTH, CONSCIOUS, MAGIC, FIGHTING = 0x12, 0x14, 0x20, 0x2C, 0x38, 0x168, 0x16A
MEMBER_STATES = 0x6771F8 + 0xF7

FOLDER = german.release_folder()
OFFICIAL_EXE = sk_maps.game_exe(sk_maps.default_game_dir())


def setUpModule():
    if not FOLDER:
        raise unittest.SkipTest("BLOCKED: STONEKEEP_EDITIONS names no folder with the German release (CD/DATA/GROUP24 and its SK.EXE)")
    if not os.path.isfile(OFFICIAL_EXE):
        raise unittest.SkipTest("BLOCKED: no original SK.EXE in game/prepared")


class Game:
    """One executable with a book and a font in memory; show() runs one page or text of the book."""

    def __init__(self, addresses, path):
        self.at = addresses
        with open(path, "rb") as stream:
            data = stream.read()
        if hashlib.sha256(data).hexdigest() != addresses["sha256"]:
            raise emu_core.EmulationError("unsupported executable %s" % os.path.basename(path))
        loader = LEImage(data)
        image, base, objects, _ = loader.build(LOAD_BASE)
        self.machine = machine = emu_core.Machine(LIMITS)
        for number, obj in enumerate(objects):
            perms = "r" + ("w" if obj["flags"] & OBJ_WRITE else "") + ("x" if obj["flags"] & OBJ_EXEC else "")
            start = obj["addr"]
            machine.map("object%d" % number, start, obj["vsize"], perms, bytes(image[start - base:start - base + obj["vsize"]]))
        machine.map("scratch", SCRATCH, SCRATCH_SIZE, "rw")
        self.stack_top = loader.stack(objects) - 0x100
        if addresses["selector"]:
            machine.write16(addresses["selector"], FLAT_SELECTOR)
        machine.flat_segments([FLAT_SELECTOR])
        self.next = SCRATCH
        self.draws, self.file, self.book = [], b"", 0
        self.label = self.place(bytes(64))
        sprites = b"".join((256 + 64 * index).to_bytes(4, "little") for index in range(64))
        box = BOX[0].to_bytes(2, "little") + BOX[1].to_bytes(2, "little")
        self.sprites = self.place(sprites + b"".join(box + bytes(60) for _ in range(64)))
        self.member = self.place(bytes(MEMBER_BYTES))
        why = "the caller only uses the named resource's bytes, size or pointer; a picture is drawn beside the text"
        for name, handler in (("open", lambda m: 1), ("size", lambda m: len(self.file)), ("read", self.read_file),
                              ("close", lambda m: 0), ("resource", lambda m: self.book if m.reg("eax") == 2 else self.sprites),
                              ("lock", lambda m: None), ("unlock", lambda m: None), ("member", lambda m: self.member), ("picture", self.picture)):
            machine.stub(addresses[name], name, handler, why)
        machine.stub(addresses["blit"], "blit", self.blit, "eax=screen, ecx={w, h, pixels}, edx=x, ebx=y and 5 words it pops", pop=20)

    def place(self, data):
        address = self.next
        self.next += (len(data) + 15) & ~15
        if self.next > SCRATCH + SCRATCH_SIZE:
            raise emu_core.EmulationError("scratch memory exhausted")
        self.machine.write(address, data)
        return address

    def read_file(self, machine):
        machine.write(machine.reg("eax"), self.file)
        return 1

    def picture(self, machine):
        name = machine.read(machine.reg("eax"), 16).split(b"\0")[0].decode("ascii")
        self.draws.append((name, machine.reg("edx") & 0xFFFF, machine.reg("ebx") & 0xFFFF, None))

    def blit(self, machine):
        cell, x, y = machine.reg("ecx"), machine.reg("edx") & 0xFFFF, machine.reg("ebx") & 0xFFFF
        width, height = machine.u16(cell), machine.u16(cell + 2)
        if cell >= SCRATCH:
            self.draws.append(("box", x, y, None))
            return
        offset, index = cell - self.at["glyphs"], 0
        while machine.u32(self.at["glyphs"] + 4 * index) != offset:
            index += 1
        self.draws.append((german.ORDER[index], x, y, (width, height, machine.read(cell + 4, width * height))))

    def run(self, name, **registers):
        result = self.machine.call(self.at[name], registers, stack_top=self.stack_top)
        if not result.complete:
            raise emu_core.EmulationError("%s: %s %s" % (name, result.status, result.detail))
        return result

    def load_font(self, font, font_id):
        self.file = font
        self.machine.write16(self.at["font"], 0xFFFF)
        self.run("load_font", eax=font_id)

    def show(self, records, label):
        """The boxes and glyphs of one text, from a book that holds only the records of that label."""
        book = german.cipher(german.format_book([record for record in records if record[0] == label]))
        self.book = self.place(book)
        self.machine.write16(self.at["loaded"], 0)
        self.machine.write32(self.at["loaded_size"], len(book))
        self.machine.write(self.label, label.encode("ascii") + b"\0")
        for address, value in zip(self.at["cursor"], (20, 40)):
            self.machine.write16(address, value)
        self.draws = []
        self.run("show", eax=self.label, edx=DRAW_PAGE)
        if self.machine.u16(self.at["truncated"]):
            raise emu_core.EmulationError("%s: the game found the text malformed" % label)
        return self.draws

    def set_member(self, offset, value):
        self.machine.write16(self.member + offset, value)


def letters(draws):
    """What the player reads, from the pictures and not from the bytes: each glyph as the character its slot shows in the
    German fonts, a wider gap or another line as a space."""
    shown = {slot: char for char, slot in german.SLOTS.items()}
    shown.update({"[": "ü", '"': "Ä"})
    return "".join(shown.get(slot, slot) for slot, _, _, cell in draws if cell)


def ink(draws):
    """Each glyph as the pixels it leaves on the screen, whatever its slot and the empty rows its cell holds."""
    made = []
    for slot, x, y, cell in draws:
        if not cell:
            made.append((slot, x, y))
            continue
        width, height, pixels = cell
        rows = [pixels[row * width:(row + 1) * width] for row in range(height)]
        points = {(x + column, y + row, value) for row, line in enumerate(rows) for column, value in enumerate(line) if value != TRANSPARENT}
        made.append(frozenset(points))
    return made


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.release = german.read_release(FOLDER)
        cls.corrected = german.correct(cls.release)
        cls.before = german.parse_book(german.cipher(cls.release[german.BOOK]))
        cls.after = german.parse_book(german.cipher(cls.corrected[german.BOOK]))

    def game(self, files, font, addresses=OFFICIAL):
        path = OFFICIAL_EXE if addresses is OFFICIAL else sk_maps._find(FOLDER, "CD", "DATA", "SK.EXE")
        game = Game(addresses, path)
        game.load_font(files[font], MENU_FONT_ID if font == german.MENU_FONT else BOOK_FONT_ID)
        return game


class MenuTests(Base):
    def test_the_classic_menu_reads_zur_and_draws_a_stray_letter(self):
        draws = self.game(self.release, german.MENU_FONT).show(self.before, "mm_root")
        glyphs = [draw for draw in draws if draw[3]]
        self.assertIn("OptionenZurn", letters(glyphs))
        stray = glyphs[letters(glyphs).index("OptionenZurn") + len("OptionenZurn") - 1]
        optionen = [draw for draw in glyphs if draw[0] == "O"][0]
        self.assertEqual((stray[0], stray[1]), ("n", ord("c")), "the two letters after the code are read as a position")
        self.assertLess(abs(stray[2] - ord("k")), 16)
        self.assertLess(stray[1], optionen[1])
        self.assertLess(abs(stray[2] - optionen[2]), 16, "the stray n stands beside Optionen")

    def test_the_corrected_classic_menu_is_complete(self):
        draws = self.game(self.corrected, german.MENU_FONT).show(self.after, "mm_root")
        self.assertEqual(letters(draws), "SpielSpeichernSpielLadenOptionenZurückNeuesSpielBeenden")

    def test_the_options_page_is_complete(self):
        draws = self.game(self.corrected, german.MENU_FONT).show(self.after, "mm_options")
        self.assertEqual(letters(draws), "OptionenZurückMusik0Soundeffekte0Maus-Sensit.0Helligkeit0")

    def test_every_menu_is_drawn_as_the_german_game_drew_it(self):
        pages = sorted({label for label, _ in self.before if label.startswith("mm_")})
        self.assertGreaterEqual(len(pages), 8)
        reference = self.game(self.release, german.MENU_FONT, GERMAN)
        corrected = self.game(self.corrected, german.MENU_FONT)
        for page in pages:
            with self.subTest(page=page):
                expected = reference.show(self.before, page)
                actual = corrected.show(self.after, page)
                self.assertTrue(expected)
                self.assertEqual(ink(actual), ink(expected))


class BookTests(Base):
    def both(self):
        return self.game(self.release, german.BOOK_FONT, GERMAN), self.game(self.corrected, german.BOOK_FONT)

    def test_the_uncorrected_scrolls_swap_and_lose_letters(self):
        game = self.game(self.release, german.BOOK_FONT)
        text = "".join(letters(game.show(self.before, label)) for label in self.labels_with("Bezahlung", "nutze"))
        self.assertIn("Beyahlung", text)
        self.assertIn("nutye", text)
        self.assertNotIn("ü", text)

    @staticmethod
    def without_functions(records, label):
        return [(label, [re.sub(rb"\[FUNCTION \d+\]", b"", piece) for piece in pieces]) for name, pieces in records if name == label]

    def labels_with(self, *words):
        found = [label for label, pieces in self.before
                 if any(word in b"".join(pieces).decode("cp437") for word in words)]
        self.assertTrue(found, words)
        return found

    def test_the_words_of_the_issue(self):
        game = self.game(self.corrected, german.BOOK_FONT)
        for word in ("Bezahlung", "nutze", "gefährlich", "für"):
            with self.subTest(word=word):
                label = self.labels_with(word)[0]
                self.assertIn(word, letters(game.show(self.after, label)))

    def test_plain_texts_are_drawn_as_the_german_game_drew_them(self):
        """Every text but the six party pages. The German program drew an apostrophe as ä and stopped at the string that lost
        its quote: those are compared apart."""
        reference, corrected = self.both()
        known = {label for label, pieces in self.before if b"'" in b"".join(pieces)}
        compared = 0
        for label in sorted({label for label, _ in self.before}):
            if label.startswith("mm_") or label.endswith("_stats") or label.endswith("_stats2") or label == "level06b_y16_x21":
                continue
            with self.subTest(label=label):
                before, after = self.before, self.after
                if label == "drake_stats1":  # its commands draw skill bars from the running game, not text
                    before, after = (self.without_functions(records, label) for records in (before, after))
                expected = reference.show(before, label)
                actual = corrected.show(after, label)
                if label in known:
                    self.assertEqual(len(letters(actual)), len(letters(expected)))
                    self.assertIn("'", letters(actual))
                else:
                    self.assertEqual(ink(actual), ink(expected))
                compared += 1
                for game in (reference, corrected):
                    game.next = game.member + MEMBER_BYTES
        self.assertGreater(compared, 300)

    def test_the_text_that_lost_its_quote_is_whole(self):
        label = "level06b_y16_x21"
        text = letters(self.game(self.corrected, german.BOOK_FONT).show(self.after, label))
        self.assertIn("magischenSchloß.DerSchlüsselistinzweiTeilezerbrochen.", text)

    def test_the_attributes_of_every_member_and_value(self):
        game = self.game(self.corrected, german.BOOK_FONT)
        strength = ("sehrgebrechlich gebrechlich etwasgebrechlich einbißchenstark stark sehrstark bemerkenswertstark etwasmächtig "
                    "mächtig sehrmächtig").split()
        agility = ("sehrungeschickt ungeschickt etwasungeschickt etwasagil agil sehragil bemerkenswertagil etwasflink flink "
                   "sehrflink").split()
        health = ("sehrzerbrechlich zerbrechlich etwaszerbrechlich einbißchengesund gesund sehrgesund bemerkenswertgesund "
                  "einbißchenrobust robust sehrrobust").split()
        for member in ("farleigh", "karzak", "dombur", "skuz", "enigma", "wahooka"):
            for value in range(1, 11):
                with self.subTest(member=member, value=value):
                    for offset in (STRENGTH, AGILITY, HEALTH):
                        game.set_member(offset, value)
                    game.set_member(MAGIC, min(value, 6) - 1)
                    game.set_member(FIGHTING, value)
                    text = letters(game.show(self.after, member + "_stats"))
                    game.next = game.member + MEMBER_BYTES
                    for word in (strength[value - 1], agility[value - 1], health[value - 1]):
                        self.assertIn(word, text)
                    if value >= 6:
                        self.assertIn("exzellent", text)
                        self.assertIn("einMeister", text)


    def test_every_state_and_spell(self):
        game = self.game(self.corrected, german.BOOK_FONT)
        game.machine.write(game.member, b"\1\0" * (MEMBER_BYTES // 2))
        game.set_member(MEMBER_INDEX, 0)
        game.machine.write(MEMBER_STATES, b"\1\0" * 9)
        for label in ("drake_magic", "farleigh_magic", "karzak_magic", "dombur_magic", "skuz_magic", "enigma_magic", "wahooka_magic"):
            with self.subTest(label=label):
                text = letters(game.show(self.after, label))
                for word in ("Gefroren", "Vergiftet", "Gelähmt", "Blind", "Spruchauflösung", "Rüstung", "Unsichtbarkeit", "Erwärmung",
                             "Sprachen"):
                    self.assertIn(word, text)
                game.set_member(CONSCIOUS, 0)
                self.assertIn("Bewußtlos", letters(game.show(self.after, label)))
                game.set_member(CONSCIOUS, 1)


class ResourceTests(Base):
    def test_the_correction_is_the_one_proven_here(self):
        """The SHA-256 that tests/german_text_tests.cpp asks of the C++ code."""
        for name in german.RESOURCES:
            self.assertEqual(hashlib.sha256(self.corrected[name]).hexdigest(), german.CORRECTED_SHA256[name], name)

    def test_commands_names_and_pictures_stay(self):
        def skeleton(pieces, decode):
            made = []
            for command in "".join(piece.decode(decode) for piece in pieces).split("[")[1:]:
                words = command.split("]")[0].split()
                if words[:1] == ["FUNCTION"] and words[1] in german.MEMBER_FUNCTIONS:
                    words = words[:3]
                elif words[:1] == ["FUNCTION"] and words[1] in german.LABEL_FUNCTIONS:
                    words = words[:3] + words[4:]
                made.append(words)
            return made

        self.assertEqual([label for label, _ in self.before], [label for label, _ in self.after])
        for (label, old), (_, new) in zip(self.before, self.after):
            self.assertEqual(skeleton(old, "cp437"), skeleton(new, "ascii"), label)

    def test_the_corrected_book_fits_the_game(self):
        for label, pieces in self.after:
            for piece in pieces:
                self.assertLessEqual(len(piece) + 7, german.LINE_LIMIT, label)
                self.assertLess(max(piece, default=0), 0x80, label)
            for command in b"".join(pieces).split(b"[")[1:]:
                self.assertLess(len(command.split(b"]")[0]), 0x100, label)

    def test_a_corrected_book_is_refused(self):
        with self.assertRaises(german.Unusable):
            german.correct(self.corrected)


if __name__ == "__main__":
    unittest.main()
