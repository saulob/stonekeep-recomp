"""The localization against the original routines, run under Unicorn on the installed SK.EXE (research environment,
tools/setup.ps1 -Research; skipped without it or without the game): the PATCH files the game loads, the farewell text
and the message boxes. Nothing is started and nothing is written."""
import hashlib
import json
import os
import re
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tools", "unicorn"), os.path.join(ROOT, "tools")]

try:
    import emu_core
    import sk_maps
    import sk_text
    import run_lift
except ImportError as error:
    raise unittest.SkipTest("use the research environment (tools/setup.ps1 -Research): %s" % error)

GAME = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
EXE = sk_maps.game_exe(GAME)
HAS_GAME = os.path.isfile(EXE)
TRANSLATIONS = os.path.join(ROOT, "assets", "translations")
LANGUAGES = ("fr", "de", "pt-BR")

RESOURCE_NAMES = {0x4E3103: "bookint.enc", 0x4E13A5: "ccfont.scx", 0x4E0E18: "bookfont.mmp", 0x4E0E32: "menufont.mmp",
                  0x4E3254: "compass.msp", 0x4E0251: "book.msp"}

FAREWELL = [
    b"\nThera will try and keep the Shadows at bay until you return.\n",
    b"\nThe Shadowking awaits your next attempt...\n",
    b"\nEven the bravest of heroes must rest sometime.\n",
    b"\nYour soul is chilled at the thought of facing more creatures of Shadow.\n",
    b"\nIf you don't return to Stonekeep, Thera will never be freed!\n",
]
ENDING = [
    b"\nAnd thus ends this part of the Stonekeep legend.\n",
    b"The Shadowking has been banished, and the restoration of Stonekeep",
    b"begins.  It will not be an easy road, and there are still other",
    b"stories to be told.  The Stonekeep tale is not yet done... \n\n",
    b"Thank you for playing!\n\n\n\n\n\n",
]

MESSAGES = [
    "ERROR:  Cannot find CONFIG file.  Please run SETUP.", "Error in writing %s", "Error in reading %s",
    "Cannot locate %s on the CD.  Retry? (Y/N)", "Error writing %s.  Retry? (Y/N)", "Error reading %s.  Retry? (Y/N)",
    "Too many open files.", "Can't determine CDROM location.", "ERROR:  Could not read font file",
    "ERROR:  Cannot open file %s.  Retry? (Y/N)", "ERROR:  Cannot read from file.  Retry? (Y/N)", "Unable to save game.",
    "ERROR:  Cannot write to file.  Retry? (Y/N)", "Error during digital audio initialization.",
    "Stonekeep DPMI memory error %d.", "Stonekeep requires a VGA or Super VGA card.", "Stonekeep internal error.",
    "Stonekeep requires an additional %ld bytes of hard disk space.", "OUT OF MEMORY allocating: %s (%d bytes)",
    "Error in movie allocation", "Movie %s unavailable", "Error in soundcard initialization.  Aborting...",
    "Stonekeep requires a mouse.", "Sound heap initialization failure", "HMI midi system failure",
    "Unable to load instrument data for FM music.", "Unable to load drum data for FM music.",
    "Internal error allocating low memory",
]


def unescape(text):
    out, i = [], 0
    while i < len(text):
        if text[i] == "\\" and i + 1 < len(text):
            i += 1
            out.append({"n": "\n", "t": "\t", "s": " "}.get(text[i], text[i]))
        else:
            out.append(text[i])
        i += 1
    return "".join(out)


def message_rows(language):
    rows = {}
    with open(os.path.join(TRANSLATIONS, language + ".messages.txt"), encoding="utf-8", newline="") as stream:
        for line in stream.read().splitlines()[1:]:
            key, _, text = line.partition("\t")
            if key:
                rows[unescape(key)] = unescape(text)
    return rows


def caption_cells(language):
    with open(os.path.join(ROOT, "src", "common", "sk_l10n.c"), encoding="utf-8") as stream:
        source = stream.read()
    name = {"fr": "k_french", "de": "k_german", "pt-BR": "k_portuguese"}[language]
    body = source[source.index("static const cell_t " + name):]
    body = body[:body.index("};")]
    return {int(c, 16): int(b, 16) for b, c in re.findall(r"\{ (0x[0-9A-Fa-f]{2}), (0x[0-9A-Fa-f]{4}) \}", body)}


def caption_bytes(language, text):
    cells = caption_cells(language)
    out = bytearray()
    for char in text:
        if ord(char) < 0x80:
            out.append(ord(char))
        else:
            out.append(cells[ord(char)])
    return bytes(out)


def console_bytes(text):
    return text.encode("cp850")


def core_split(line):
    head = len(line) - len(line.lstrip(b"\n "))
    tail = len(line.rstrip(b"\n "))
    return line[:head], line[head:tail], line[tail:]


def conversions(text):
    return re.findall(r"%[-+ #0-9.]*[hlLzjt]*[a-zA-Z]", text)


def pattern_arguments(text):
    values = []
    for conversion in conversions(text):
        values.append(b"data.bin" if conversion.endswith("s") else 1234)
    return values


def printf(text_bytes, arguments):
    text = text_bytes.decode("latin-1")
    text = re.sub(r"%l([dux])", r"%\1", text)
    return (text % tuple(a.decode("latin-1") if isinstance(a, bytes) else a for a in arguments)).encode("latin-1")


@unittest.skipUnless(HAS_GAME, "needs the installed game (STONEKEEP_GAME or game/prepared)")
class DialogueCaption(unittest.TestCase):
    def test_page_draws_colored_cells_on_the_recorded_surface(self):
        with open(EXE, "rb") as stream:
            data = stream.read()
        self.assertEqual(hashlib.sha256(data).hexdigest(), run_lift.KNOWN_SHA256)
        image, base, _, _ = run_lift.LEImage(data).build(run_lift.LOAD_BASE)
        decoder = run_lift.Cs(run_lift.CS_ARCH_X86, run_lift.CS_MODE_32)

        def instruction(address):
            offset = address - base
            op = next(decoder.disasm(bytes(image[offset:offset + 16]), address, count=1))
            return op.mnemonic + " " + op.op_str

        for site, hook in [(0x430E17, "gfx_caption_page"), (0x4109EB, "gfx_caption_glyph")]:
            call = instruction(site)
            self.assertTrue(call.startswith("call 0x"))
            self.assertEqual(run_lift.OVERRIDES[int(call.split()[1], 16)], hook)
        self.assertEqual(instruction(0x4108CC), "mov edx, 8")
        self.assertEqual(instruction(0x4108D1), "mov ebx, 0xb0")
        self.assertEqual(instruction(0x41093E), "mov byte ptr [0x5caaf0], 0x50")
        self.assertEqual(instruction(0x41094A), "mov byte ptr [0x5caaf0], 0x40")
        self.assertEqual(instruction(0x4109F0), "add dword ptr [0x5caaec], 6")
        self.assertEqual(instruction(0x4109D7), "add edx, 9")
        self.assertEqual(instruction(0x4106FB), "mov esi, dword ptr [0x650bc4]")
        self.assertEqual(instruction(0x410703), "add esi, 0x1500")
        self.assertEqual(instruction(0x41077E), "mov bl, byte ptr [ebp + 0x5ca663]")
        self.assertEqual(int.from_bytes(image[0x4ECD05 - base:0x4ECD09 - base], "little"), 0x663070)


@unittest.skipUnless(HAS_GAME, "needs the installed game (STONEKEEP_GAME or game/prepared)")
class PatchFiles(unittest.TestCase):
    NAMES = ["BOOKINT.ENC", "BOOKFONT.MMP", "MENUFONT.MMP", "COMPASS.MSP", "BOOK.MSP", "CCFONT.SCX"]

    @classmethod
    def setUpClass(cls):
        cls.entries = [(name, 1000 + 111 * i) for i, name in enumerate(cls.NAMES)]
        cls.scan = sk_text.PatchOpen(cls.entries, EXE)

    def test_the_scan_lists_every_file_the_host_offers(self):
        self.assertEqual("returned", self.scan.scan.status)
        self.assertEqual(sorted(self.entries), sorted(self.scan.listed()))
        self.assertEqual("PATCH\\", self.scan.prefix)

    def test_the_game_opens_the_loose_file_before_its_group(self):
        for address, name in RESOURCE_NAMES.items():
            self.assertEqual(name, self.scan.target.string(address), "the executable's own name for the resource")
            self.assertEqual(("patch", "PATCH\\" + name.upper()), self.scan.open(name), name)
            self.assertEqual(("patch", "PATCH\\" + name.upper()), self.scan.open(name.upper()), name + " (again, upper case)")

    def test_a_file_the_directory_lacks_goes_to_the_groups(self):
        without = sk_text.PatchOpen(self.entries[:2], EXE)
        self.assertEqual(("patch", "PATCH\\BOOKINT.ENC"), without.open("bookint.enc"))
        self.assertEqual(("group", None), without.open("compass.msp"))
        self.assertEqual(("group", None), without.open("ccfont.scx"))
        empty = sk_text.PatchOpen([], EXE)
        self.assertEqual([], empty.listed())
        self.assertEqual(("group", None), empty.open("bookint.enc"))

    def test_the_listed_sizes_are_the_ones_the_open_routine_keeps(self):
        self.assertEqual({name: size for name, size in self.entries}, dict(self.scan.listed()))

    def test_the_font_loader_accepts_the_composed_fonts(self):
        self.assertEqual(13000, sk_text.font_size_limit(self.scan.target))
        self.assertEqual(sk_text.FONT_SIZE_LIMIT, 13000)

    def test_every_resource_loader_reaches_the_open_routine(self):
        catalog = os.path.join(ROOT, "build", "analysis", "sk_funcs.json")
        if not os.path.isfile(catalog):
            self.skipTest("no function catalog (tools/run_lift.py builds it)")
        with open(catalog, encoding="utf-8") as stream:
            functions = {f["address"]: f for f in json.load(stream)["functions"]}
        starts = sorted(functions)

        def owner(address):
            low, high = 0, len(starts) - 1
            while low < high:
                mid = (low + high + 1) // 2
                if starts[mid] <= address:
                    low = mid
                else:
                    high = mid - 1
            return starts[low]

        def reaches(start, depth=5):
            seen, level = {start}, [start]
            for _ in range(depth):
                following = []
                for address in level:
                    for target in functions.get(address, {}).get("calls_to") or []:
                        if target == sk_text.GROUP_OPEN:
                            return True
                        if target not in seen:
                            seen.add(target)
                            following.append(target)
                level = following
            return False

        loaders = {"bookint.enc": 0x498F11, "ccfont.scx": 0x432418, "bookfont/menufont": sk_text.FONT_LOADER,
                   "book.msp": 0x40641B, "compass.msp": 0x49A3CB}
        for name, address in loaders.items():
            self.assertTrue(reaches(owner(address)), name)


@unittest.skipUnless(HAS_GAME, "needs the installed game (STONEKEEP_GAME or game/prepared)")
class FarewellText(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.farewell = sk_text.Farewell(EXE)

    def test_the_hooked_instructions_are_the_ones_run_lift_names(self):
        target = self.farewell.target
        ins = sk_text.instruction(target, 0x434821)
        self.assertEqual(("rep movsd", 0x434823), (ins.mnemonic, ins.address + ins.size))
        for line, address in zip(sk_text.ENDING_LINES, sk_text.ENDING_MOVES):
            mov = sk_text.instruction(target, address)
            call = sk_text.instruction(target, address + mov.size)
            self.assertEqual("mov eax, 0x%x" % line, "%s %s" % (mov.mnemonic, mov.op_str))
            self.assertIn(call.mnemonic, ("call", "jmp"))
        self.assertEqual(sorted(run_lift.INSTRUCTION_HOOKS), sorted([0x434821] + list(sk_text.ENDING_MOVES)))
        self.assertEqual({"sk_exit_text_death", "sk_exit_text_ending"}, set(run_lift.INSTRUCTION_HOOKS.values()))
        self.assertEqual("sk_message_error", run_lift.OVERRIDES[sk_text.MESSAGE_ERROR])
        self.assertEqual("sk_message_prompt", run_lift.OVERRIDES[sk_text.MESSAGE_PROMPT])

    def test_the_death_lines_are_five_nul_terminated_80_byte_lines_picked_by_rand(self):
        for k in range(5):
            writes, frame, _ = self.farewell.run(False, rand=k)
            self.assertEqual([(frame + sk_text.LINE_BYTES * k, FAREWELL[k])], writes)
        writes, frame, _ = self.farewell.run(False, rand=7)
        self.assertEqual((frame + sk_text.LINE_BYTES * 2, FAREWELL[2]), writes[0])
        for k in range(5):
            self.assertLess(len(FAREWELL[k]), sk_text.LINE_BYTES)

    def test_the_ending_lines_are_the_data_objects_own_strings(self):
        writes, _, _ = self.farewell.run(True)
        self.assertEqual(list(zip(sk_text.ENDING_LINES, ENDING)), writes)

    def test_translated_lines_through_the_same_places(self):
        for language in LANGUAGES:
            rows = message_rows(language)
            for k in range(5):
                expected = b"\n" + console_bytes(rows[FAREWELL[k].strip().decode()]) + b"\n"
                self.assertLess(len(expected), sk_text.LINE_BYTES)
                # A console without the code page gets UTF-8 (Linux), which must fit the slot as well.
                self.assertLess(len(rows[FAREWELL[k].strip().decode()].encode("utf-8")) + 2, sk_text.LINE_BYTES)
                self.assertEqual(expected, self.run_death(rows, k))
            writes = self.run_ending(rows)
            for k, (line, original) in enumerate(zip(writes, ENDING)):
                head, core, tail = core_split(original)
                self.assertEqual(head + console_bytes(rows[core.decode()]) + tail, line[1])
                self.assertLess(len(head + rows[core.decode()].encode("utf-8") + tail), 256)

    def run_death(self, rows, k):
        def hook(machine, frame):
            for i in range(5):
                slot = frame + i * sk_text.LINE_BYTES
                line = bytes(machine.read(slot, sk_text.LINE_BYTES)).split(b"\0")[0]
                head, core, tail = core_split(line)
                text = head + console_bytes(rows[core.decode()]) + tail
                machine.write(slot, text + b"\0" * (sk_text.LINE_BYTES - len(text)))

        writes, _, _ = self.farewell.run(False, rand=k, after_copy=hook)
        return writes[0][1]

    def run_ending(self, rows):
        def move(machine, frame, index):
            line = bytes(machine.read(machine.reg("eax"), 256)).split(b"\0")[0]
            head, core, tail = core_split(line)
            text = head + console_bytes(rows[core.decode()]) + tail
            # A translated ending line can pass the 80-byte slot, so the runtime keeps it in memory of its own.
            separate = self.farewell.target.allocate(len(text) + 1)
            machine.write(separate, text + b"\0")
            machine.set_reg("eax", separate)

        return self.farewell.run(True, after_move=move)[0]


@unittest.skipUnless(HAS_GAME, "needs the installed game (STONEKEEP_GAME or game/prepared)")
class MessageBoxes(unittest.TestCase):
    PREFIX = b"\x01@"

    @classmethod
    def setUpClass(cls):
        cls.boxes = sk_text.MessageBox(EXE)

    def test_the_boxes_print_the_format_after_two_control_bytes(self):
        for prompt in (False, True):
            self.assertEqual(self.PREFIX + b"Error reading data.bin.  Retry? (Y/N)",
                             self.boxes.show(prompt, b"Error reading %s.  Retry? (Y/N)", b"data.bin"))
            self.assertEqual(self.PREFIX + b"Stonekeep DPMI memory error 1234.",
                             self.boxes.show(prompt, b"Stonekeep DPMI memory error %d.", 1234))

    def test_every_translated_format_takes_the_same_arguments(self):
        for language in LANGUAGES:
            rows = message_rows(language)
            for key in MESSAGES:
                self.assertEqual(conversions(key), conversions(rows[key]), key)
                translated = caption_bytes(language, rows[key])
                arguments = pattern_arguments(key)
                drawn = printf(translated, arguments)
                expected = bytes([drawn.count(b"\n") + 1]) + self.PREFIX[1:] + drawn
                for prompt in (False, True):
                    self.assertEqual(expected, self.boxes.show(prompt, translated, *arguments), "%s: %s" % (language, key))
                self.assertEqual(self.PREFIX + printf(key.encode("ascii"), arguments),
                                 self.boxes.show(False, key.encode("ascii"), *arguments))


class MovieClock(unittest.TestCase):
    """The movie player the lifted code runs: where the frame counter the subtitle clock reads is kept and stepped."""

    COUNTER = 0x69D848
    RUN, PREPARE, STEP = 0x4AEFC0, 0x4AE680, 0x4AE820
    STEP_CALL = 0x4AEFEA
    PLAYER, OPEN, RUN_CALL = 0x46A580, 0x46A4A0, 0x46A8B9
    OPEN_ROUTINE = 0x4B5873

    @classmethod
    def setUpClass(cls):
        catalog = os.path.join(ROOT, "build", "analysis", "sk_funcs.json")
        if not os.path.isfile(catalog):
            raise unittest.SkipTest("no function catalog (tools/run_lift.py builds it)")
        with open(catalog, encoding="utf-8") as stream:
            cls.functions = {f["address"]: f for f in json.load(stream)["functions"] if f["entry_kind"] != "alias"}
        cls.instructions = {}
        for address, function in cls.functions.items():
            for block in function["blocks"]:
                for instruction in block["instructions"]:
                    cls.instructions.setdefault(instruction["address"], (address, instruction))

    def touching(self):
        needle = "0x%x]" % self.COUNTER
        return sorted((owner, ins["address"], ins["mnemonic"]) for owner, ins in self.instructions.values() if needle in ins["op_str"])

    def test_the_counter_is_zeroed_when_a_movie_is_prepared_and_counts_each_presented_frame(self):
        touched = self.touching()
        self.assertEqual([self.PREPARE, self.STEP], sorted({owner for owner, _, _ in touched}))
        self.assertEqual([(self.PREPARE, 0x4AE774, "mov"), (self.STEP, 0x4AEAA8, "inc")], [t for t in touched])

    def test_the_run_steps_the_player_at_the_hooked_call(self):
        owner, instruction = self.instructions[self.STEP_CALL]
        self.assertEqual((self.RUN, "call", "0x%x" % self.STEP), (owner, instruction["mnemonic"], instruction["op_str"]))
        self.assertIn(self.STEP, self.functions[self.RUN]["calls_to"])
        self.assertIn(self.PREPARE, self.functions[self.RUN]["calls_to"])

    def test_the_movie_file_is_opened_before_the_player_run_starts(self):
        player = self.functions[self.PLAYER]
        self.assertIn(self.OPEN, player["calls_to"])
        self.assertIn(self.RUN, player["calls_to"])
        opens = [i["address"] for b in player["blocks"] for i in b["instructions"]
                 if i["mnemonic"] == "call" and i["op_str"] == "0x%x" % self.OPEN]
        self.assertTrue(opens)
        self.assertLess(max(opens), self.RUN_CALL)
        self.assertIn(self.OPEN_ROUTINE, self.functions[self.OPEN]["calls_to"])
        self.assertIn(("int", "0x21"), [(i["mnemonic"], i["op_str"]) for b in self.functions[self.OPEN_ROUTINE]["blocks"]
                                        for i in b["instructions"]])

    def test_hooks_are_the_lift_names(self):
        self.assertEqual("sk_movie_run", run_lift.OVERRIDES[self.RUN])
        self.assertEqual("sk_movie_frame", run_lift.CALL_HOOKS[self.STEP_CALL])

    @unittest.skipUnless(HAS_GAME, "needs the installed game (STONEKEEP_GAME or game/prepared)")
    def test_the_executable_reads_no_subtitle_file(self):
        with open(EXE, "rb") as stream:
            data = stream.read()
        names = {m.group().lower().replace(bytes([92]), b"/") for m in re.finditer(rb"[ -~]{0,24}[.]txt", data, re.I)}
        self.assertEqual({b"inven.txt", b"imptext.txt", b"savegame/imptext.txt", b"savegame/inven.txt"}, names)
        for movie in (b"FQUEEN", b"SKINTH", b"END1H"):
            self.assertNotIn(movie + b".TXT", data.upper())


if __name__ == "__main__":
    unittest.main()
