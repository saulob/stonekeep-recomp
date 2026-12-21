"""The journal (Tab) against the original SK.EXE, without starting the game (bug report SK-22U4S5).

The key handler 0x422554 runs under Unicorn on the clean image with its callees replaced by recording stubs: Tab and the keys
1 to 6 answer 3 and set the journal's page in [0x623F26]. The dispatcher entry that answer selects (0x421A61) and the journal's
routine (0x40601E) are read with Capstone. The journal is not one of the 0x45D0DE menus, which is why the host marks it
itself (src/runtime/journal_hook.c).

tests/journal_cases.txt holds what the original gives for each journal key; tests/journal_flow_tests.cpp runs the generated
copy of the same routine against it.

Run it with the Python of the research environment (unicorn, capstone). Nothing is written but that table, on request
(--write-cases)."""
import os
import re
import struct
import sys
import unittest

sys.dont_write_bytecode = True
from source_text import SourceText

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tools", "unicorn"), os.path.join(ROOT, "tools")]


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as stream:
        return SourceText(stream.read(), "/".join(map(str, parts)))


class HostWiringTests(unittest.TestCase):
    """Needs no game: the pieces that put the journal's state where the presenter reads it."""

    def test_the_lifter_overrides_the_journal_screen(self):
        lift = read("tools", "run_lift.py")
        overrides = lift[lift.index("OVERRIDES = {"):lift.index("\nCALL_HOOKS = {")]
        self.assertIn('0x40601E: "sk_journal_screen"', overrides)
        self.assertIn("void sk_journal_screen(void (*lifted)(void))", read("src", "runtime", "journal_hook.c"))

    def test_the_hook_brackets_the_original_routine(self):
        hook = read("src", "runtime", "journal_hook.c")
        body = hook[hook.index("void sk_journal_screen(void (*lifted)(void)) {"):]
        self.assertLess(body.index("sk_journal_enter("), body.index("lifted();"))
        self.assertLess(body.index("lifted();"), body.index("sk_journal_leave();"))

    def test_the_presenter_shows_the_framebuffer_and_hides_the_hud(self):
        host = read("src", "runtime", "main.cpp")
        frame = host[host.index("int GameFrame("):host.index("bool InMovie()")]
        self.assertIn("sk_journal_screen_active(nullptr, nullptr)", frame)
        self.assertRegex(frame, r"journal \? nullptr : SceneFor\(")
        hud = host[host.index("bool BuildHud("):host.index("bool MapLayout(")]
        self.assertIn("scene.modal_screen = sk_journal_screen_active(", hud)
        policy = read("src", "runtime", "compass_policy.c")
        self.assertIn("!s->modal_screen", policy)

    def test_the_transitions_are_logged_once_each(self):
        host = read("src", "runtime", "main.cpp")
        watch = host[host.index("struct JournalWatch {"):host.index("} g_journal_watch;")]
        for text in ("journal on screen", "journal picture visible", "journal framebuffer still black", "journal closed after"):
            self.assertEqual(1, watch.count(text), text)
        self.assertIn("if (journal && !open)", watch)
        self.assertIn("else if (!journal && open)", watch)
        self.assertNotIn("DEBUG_SAULO", host)

    def test_the_games_messages_keep_their_one_hook_and_reach_the_log_and_the_title(self):
        lift = read("tools", "run_lift.py")
        overrides = lift[lift.index("OVERRIDES = {"):lift.index("\nCALL_HOOKS = {")]
        addresses = re.findall(r"^    (0x[0-9A-F]{6}):", overrides, re.M)
        self.assertEqual([], sorted({a for a in addresses if addresses.count(a) > 1}), "a repeated key silently drops a hook")
        self.assertIn('0x41AF20: "sk_message_error"', overrides)
        self.assertIn('0x41B000: "sk_message_prompt"', overrides)
        source = read("src", "runtime", "exit_text.c")
        body = source[source.index("static void run_with_translated_format("):]
        self.assertLess(body.index("note_message("), body.index("lifted();"))
        host = read("src", "runtime", "main.cpp")
        self.assertIn("sk_message_set_log(LogInventory);", host)
        note = host[host.index("const char* GameNote() {"):]
        self.assertIn("sk_message_text()", note[:note.index("size_t used")])
        frame = host[host.index("int GameFrame("):host.index("bool InMovie()")]
        self.assertLess(frame.index("g_journal_watch.no_picture("), frame.index("return 0;\n    }\n    const sk_frame_view_t view"))

    def test_the_tests_are_in_the_build_and_the_manifest(self):
        cmake = read("CMakeLists.txt")
        self.assertIn("src/runtime/journal_state.c", cmake)
        self.assertIn("src/runtime/journal_hook.c", cmake)
        self.assertIn("add_test(NAME journal COMMAND stonekeep_journal_tests)", cmake)


try:
    import capstone
    import emu_core
    import sk_emu
    import sk_maps
    HAVE_TOOLS = True
except ImportError as error:
    HAVE_TOOLS = False
    TOOLS_ERROR = str(error)

KEY_HANDLER, KEY_READER, MENU_SCREEN, JOURNAL, FLIP = 0x422554, 0x4224B3, 0x45D0DE, 0x40601E, 0x4007C0
GAME_ERROR, GAME_ERROR_FORMATTER_CALL = 0x41AF20, 0x41AF55
KEY_WORD, KEY_FLAGS, PAGE_WORD = 0x69C418, 0x4E4FD8, 0x623F26
DISPATCH_TABLE, JOURNAL_CODE, JOURNAL_END = 0x420FA2, 0x421A61, 0x421AB8
JOURNAL_ANSWER = 3
NOTES, PREPARE, NEW_GAME_FILES, WAIT_KEY = 0x405956, 0x405B5E, 0x405719, 0x43C478
PROMPT, SET_BREAK, HEAP_TOP, INT386, RESTORE_MODE, PROGRAM_EXIT = 0x41B000, 0x4C3D07, 0x4FBBE0, 0x4A7108, 0x499AD0, 0x4262F2
NOTES_FILE, NOTE_BYTES = "savegame\\notes.dat", 0x400
NOTES_STACK = 0x6A5AC8
CASES = os.path.join(ROOT, "tests", "journal_cases.txt")
KEY_PAGES = {ord("1"): 0, ord("2"): 1, ord("3"): 2, ord("4"): 3, ord("5"): 4, ord("6"): 5, 9: 5}
ROUTINE_SPAN = 0x400


def blocked(reason):
    raise unittest.SkipTest("BLOCKED: " + reason)


class OriginalJournalTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not HAVE_TOOLS:
            blocked("Unicorn and Capstone are missing (%s); tools/setup.ps1 -Research creates the environment" % TOOLS_ERROR)
        exe = sk_maps.game_exe(sk_maps.default_game_dir())
        if not os.path.isfile(exe):
            blocked("no original SK.EXE: the prepared English edition is not installed")
        cls.target = sk_emu.Stonekeep(exe)
        cls.machine = cls.target.machine
        cls.calls = []
        for callee in (KEY_READER, MENU_SCREEN):
            cls.machine.stub(callee, "stub_%X" % callee, cls._recorder(callee),
                             "recorded and answered 0: only the key handler's own answer is under test")
        cls.disassembler = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

    @classmethod
    def _recorder(cls, callee):
        def handler(machine):
            cls.calls.append(callee)
            return 0
        return handler

    def code(self, start, end):
        return list(self.disassembler.disasm(bytes(self.target.image[start - self.target.base:end - self.target.base]), start))

    def table_text(self):
        rows = ["# What the original key handler 0x422554 gives for each journal key: key, answer, page, leaves it called, stack left.",
                "# Written by tests/test_journal.py --write-cases; read by tests/journal_flow_tests.cpp."]
        for key in sorted(KEY_PAGES):
            answer, page, calls, esp = self.press(key, detail=True)
            rows.append("case %02X %04X %04X %s %X" % (key, answer, page, ",".join("%X" % c for c in calls) or "-", esp))
        return "\n".join(rows) + "\n"

    def press(self, key, detail=False):
        machine = self.machine
        saved = {address: machine.u16(address) for address in (KEY_WORD, KEY_FLAGS, PAGE_WORD, 0x69C412)}
        machine.write16(KEY_WORD, key)
        machine.write16(KEY_FLAGS, 0)
        machine.write16(0x69C412, 0)
        machine.write16(PAGE_WORD, 0x7777)
        type(self).calls = []
        result = self.target.call(KEY_HANDLER, trace=emu_core.Trace())
        answer = result.registers["eax"] & 0xFFFF
        page = machine.u16(PAGE_WORD)
        machine.undo(result)
        for address, value in saved.items():
            machine.write16(address, value)
        self.assertEqual("returned", result.status, result.detail)
        if detail:
            return answer, page, list(self.calls), result.registers["esp"] - self.target.stack_top
        return answer, page

    def test_tab_and_the_number_keys_open_the_journal_on_their_page(self):
        for key, page in KEY_PAGES.items():
            answer, selected = self.press(key)
            self.assertEqual((JOURNAL_ANSWER, page), (answer, selected), "key 0x%02X" % key)
            self.assertNotIn(MENU_SCREEN, self.calls, "key 0x%02X" % key)

    def test_other_keys_do_not_select_a_journal_page(self):
        for key in (ord("7"), ord("a"), 0x0D):
            answer, selected = self.press(key)
            self.assertNotEqual(JOURNAL_ANSWER, answer, "key 0x%02X" % key)
            self.assertEqual(0x7777, selected, "key 0x%02X leaves the page alone" % key)

    def test_the_dispatcher_runs_the_journal_with_the_selected_page_and_not_a_menu(self):
        image, base = self.target.image, self.target.base
        entry = struct.unpack_from("<I", image, DISPATCH_TABLE - base + 4 * JOURNAL_ANSWER)[0]
        self.assertEqual(JOURNAL_CODE, entry)
        calls = [(i.address, int(i.op_str, 16)) for i in self.code(JOURNAL_CODE, JOURNAL_END) if i.mnemonic == "call"]
        targets = [target for _, target in calls]
        self.assertEqual(1, targets.count(JOURNAL))
        self.assertNotIn(MENU_SCREEN, targets)
        at = [address for address, target in calls if target == JOURNAL][0]
        before = [i for i in self.code(JOURNAL_CODE, at) if i.mnemonic == "movsx" and "0x623f26" in i.op_str]
        self.assertTrue(before, "eax is loaded from the page word right before the call")
        self.assertEqual("eax, word ptr [0x623f26]", before[-1].op_str)

    def test_the_journal_runs_its_own_loop_and_presents_through_the_flip(self):
        instructions = self.code(JOURNAL, JOURNAL + ROUTINE_SPAN)
        targets = [int(i.op_str, 16) for i in instructions if i.mnemonic == "call" and re.fullmatch(r"0x[0-9a-f]+", i.op_str)]
        self.assertIn(FLIP, targets)
        self.assertNotIn(MENU_SCREEN, targets)

    def test_the_committed_table_is_what_the_original_executable_gives_today(self):
        with open(CASES, encoding="utf-8", newline="") as handle:
            committed = handle.read().replace("\r\n", "\n")
        self.assertEqual(committed, self.table_text(), "regenerate with: python -B tests/test_journal.py --write-cases")

    def test_the_fatal_error_routine_takes_the_format_then_its_arguments_on_the_stack(self):
        machine, target = self.machine, self.target
        text = target.allocate(32)
        machine.write(text, b"File %s not found (%d)\0")
        result = target.call(GAME_ERROR, text, 0x1234, trace=emu_core.Trace(), registers={}, stack=(text, 0x1234),
                             stops=(GAME_ERROR_FORMATTER_CALL,))
        try:
            self.assertEqual("stopped", result.status, result.detail)
            registers = result.registers
            self.assertEqual(text, registers["edx"], "the formatter gets the format string")
            arguments = machine.u32(registers["ebx"])
            self.assertEqual(target.stack_top - 4, arguments, "the argument list starts after the format")
            self.assertEqual(0x1234, machine.u32(arguments))
        finally:
            machine.undo(result)


class Disk:
    """The int 21h file services over files in memory. `offset_bits` is the width of the host type the lseek offset goes
    through: 32 sign-extends it (DOS, Windows, and dos32.c now), 64 is what `long` did to it on Linux."""

    def __init__(self, target, offset_bits=32):
        self.target, self.machine, self.offset_bits = target, target.machine, offset_bits
        self.files, self.handles, self.calls, self.short_reads = {}, {}, [], 0
        self.machine.interrupts[0x21] = self.serve

    def serve(self, machine):
        eax, carry = machine.reg("eax"), 0
        service, handle = eax >> 8 & 0xFF, machine.reg("ebx") & 0xFFFF
        low = None
        if service in (0x3C, 0x3D):
            name = self.target.string(machine.reg("edx")).lower()
            if service == 0x3C:
                self.files[name] = bytearray()
            if name in self.files:
                low = next(h for h in range(5, 40) if h not in self.handles)
                self.handles[low] = [name, 0]
            else:
                low, carry = 2, 1
            self.calls.append(("create" if service == 0x3C else "open", name, not carry))
        elif service == 0x3E:
            self.calls.append(("close", self.handles.pop(handle)[0]))
        elif service == 0x3F:
            entry = self.handles[handle]
            data = bytes(self.files[entry[0]][entry[1]:entry[1] + machine.reg("ecx")])
            if self.short_reads:
                self.short_reads -= 1
                data = b""
            if data:
                machine.write(machine.reg("edx"), data)
            entry[1] += len(data)
            machine.set_reg("eax", len(data))
            self.calls.append(("read", entry[0], len(data)))
        elif service == 0x40:
            entry, count = self.handles[handle], machine.reg("ecx")
            contents = self.files[entry[0]]
            if entry[1] + count > 1 << 20:
                raise ValueError("a write %d bytes into %s" % (entry[1], entry[0]))
            if count:
                contents.extend(bytes(max(0, entry[1] - len(contents))))
                contents[entry[1]:entry[1] + count] = machine.read(machine.reg("edx"), count)
                entry[1] += count
            else:
                del contents[entry[1]:]
            machine.set_reg("eax", count)
            self.calls.append(("write", entry[0], count))
        elif service == 0x41:
            carry = int(self.files.pop(self.target.string(machine.reg("edx")).lower(), None) is None)
        elif service == 0x42:
            entry = self.handles[handle]
            offset = (machine.reg("ecx") & 0xFFFF) << 16 | machine.reg("edx") & 0xFFFF
            if self.offset_bits == 32 and offset >> 31:
                offset -= 1 << 32
            at = (0, entry[1], len(self.files[entry[0]]))[eax & 0xFF] + offset
            if at < 0:
                low, carry = 25, 1
            else:
                entry[1], low = at, at & 0xFFFF
                machine.set_reg("edx", machine.reg("edx") & ~0xFFFF | at >> 16 & 0xFFFF)
            self.calls.append(("seek", offset, eax & 0xFF, at))
        elif service == 0x43:
            carry = int(self.target.string(machine.reg("edx")).lower() not in self.files)
        elif service == 0x44:
            machine.set_reg("edx", 2)
        elif service in (0x06, 0x39):
            pass  # console output and mkdir: nothing the files depend on
        else:
            raise ValueError("int 21h AH=%02X is not served" % service)
        if low is not None:
            machine.set_reg("eax", machine.reg("eax") & ~0xFFFF | low)
        machine.set_reg("eflags", machine.reg("eflags") & ~1 | carry)


class JournalFilesTests(unittest.TestCase):
    """The files the journal reads before it draws, through the original routines and the game's own C library. These are the
    runs that end in the black screen of SK-22U4S5, SK-3AHW7H and SK-JHNBLF, and the ones that do not."""

    def setUp(self):
        if not HAVE_TOOLS:
            blocked("Unicorn and Capstone are missing (%s); tools/setup.ps1 -Research creates the environment" % TOOLS_ERROR)
        exe = sk_maps.game_exe(sk_maps.default_game_dir())
        if not os.path.isfile(exe):
            blocked("no original SK.EXE: the prepared English edition is not installed")
        self.target = sk_emu.Stonekeep(exe, limits=emu_core.Limits(instructions=1_000_000, timeout_ms=5_000))
        self.machine = self.target.machine
        heap = self.target.allocate(0x30000)
        self.machine.write32(HEAP_TOP, heap)

        def set_break(machine):
            old, new = machine.u32(HEAP_TOP), machine.reg("eax")
            if not heap <= new <= heap + 0x30000:
                raise ValueError("heap exhausted")
            machine.write32(HEAP_TOP, new)
            return old
        self.machine.stub(SET_BREAK, "set_break", set_break, "the C library's heap: eax=new top, answers the old one")
        self.modes = []
        self.machine.stub(INT386, "int386", lambda machine: self.modes.append(1) or 0, "BIOS video calls have no effect on files")
        self.machine.stub(RESTORE_MODE, "restore_mode", lambda machine: 0, "the video mode after the prompt")

    def open_notes(self, stops=(WAIT_KEY,)):
        return self.target.call(NOTES, registers={"ebx": 0xB, "ebp": 0xBEEF}, stops=stops, stack_top=NOTES_STACK)

    def assert_returned(self, result, what):
        self.assertEqual("returned", result.status, "%s: %s" % (what, result.detail))

    def test_the_first_and_every_later_opening_read_the_notes(self):
        disk = Disk(self.target)
        for opening in range(1, 11):
            disk.calls.clear()
            self.assert_returned(self.open_notes(), "opening %d" % opening)
            self.assertEqual({}, disk.handles, "opening %d leaves no file open" % opening)
            self.assertEqual(b"\x01" * NOTE_BYTES, bytes(disk.files[NOTES_FILE]), "opening %d" % opening)
            self.assertEqual(opening == 1, ("create", NOTES_FILE, True) in disk.calls)
            if opening > 1:
                self.assertIn(("seek", -NOTE_BYTES, 2, 0), disk.calls)
                self.assertIn(("read", NOTES_FILE, NOTE_BYTES), disk.calls)

    def test_written_notes_are_kept_and_get_a_blank_page_after_them(self):
        disk = Disk(self.target)
        written = b"\x01" * NOTE_BYTES + b"A note" + b" " * (NOTE_BYTES - 6)
        disk.files[NOTES_FILE] = bytearray(written)
        self.assert_returned(self.open_notes(), "first")
        self.assertEqual(written, bytes(disk.files[NOTES_FILE][:len(written)]))
        size = len(disk.files[NOTES_FILE])
        self.assertEqual(len(written) + NOTE_BYTES, size)
        self.assert_returned(self.open_notes(), "second")
        self.assertEqual(size, len(disk.files[NOTES_FILE]), "the blank last page is reused")

    def test_a_64_bit_offset_is_the_black_screen_of_the_reports(self):
        disk = Disk(self.target, offset_bits=64)
        self.assert_returned(self.open_notes(), "the first opening creates the file, and works")
        disk.calls.clear()
        result = self.open_notes()
        self.assertEqual(("stopped", WAIT_KEY), (result.status, result.stop), result.detail)
        self.assertIn(("seek", 0xFFFFFC00, 2, 0xFFFFFC00 + NOTE_BYTES), disk.calls)
        self.assertEqual(("read", NOTES_FILE, 0), disk.calls[-1])
        registers = result.registers
        self.assertTrue(self.modes, "the prompt set a video mode first")
        reported = {"eax": 0, "ebx": 0x6A5694, "ecx": 0x6A466C, "esi": 0x4E079F, "edi": 0x6A466F, "ebp": 0x400,
                    "esp": 0x6A4660 + 8}
        self.assertEqual(reported, {name: registers[name] for name in reported},
                         "the registers in SK-JHNBLF's crash report (its esp is two pushes into 0x43C478)")
        self.assertIn(b"ERROR:  Cannot read from file.  Retry? (Y/N)", self.machine.read(registers["ecx"], 64))

    def test_a_read_that_really_fails_asks_and_a_retry_recovers(self):
        disk = Disk(self.target)
        self.assert_returned(self.open_notes(), "creation")
        asked = []
        self.machine.stub(WAIT_KEY, "wait_key", lambda machine: asked.append(1) or ord("Y"), "answers with the key pressed")
        disk.short_reads = 1
        self.assert_returned(self.open_notes(stops=()), "after the retry")
        self.assertEqual(1, len(asked), "the question is the game's own and is still asked")
        self.assertEqual({}, disk.handles)

    def test_answering_no_still_ends_the_program(self):
        disk = Disk(self.target)
        self.assert_returned(self.open_notes(), "creation")
        self.machine.stub(WAIT_KEY, "wait_key", lambda machine: ord("N"), "answers with the key pressed")
        disk.short_reads = 1
        result = self.open_notes(stops=(PROGRAM_EXIT,))
        self.assertEqual(("stopped", PROGRAM_EXIT), (result.status, result.stop), result.detail)

    def test_everything_the_journal_reads_before_drawing_after_a_new_game(self):
        for bits, works in ((32, True), (64, False)):
            with self.subTest(offset_bits=bits):
                self.setUp()
                disk = Disk(self.target, offset_bits=bits)
                result = self.target.call(NEW_GAME_FILES, stops=(WAIT_KEY,))
                self.assert_returned(result, "new game files")
                self.assertNotIn(NOTES_FILE, disk.files)
                self.assert_returned(self.target.call(PREPARE, stops=(WAIT_KEY,)), "first opening")
                for opening in range(2, 6):
                    result = self.target.call(PREPARE, stops=(WAIT_KEY,))
                    if not works:
                        self.assertEqual(("stopped", WAIT_KEY), (result.status, result.stop), result.detail)
                        break
                    self.assert_returned(result, "opening %d" % opening)
                    self.assertEqual({}, disk.handles)


if __name__ == "__main__":
    if "--write-cases" in sys.argv:
        sys.argv.remove("--write-cases")
        OriginalJournalTests.setUpClass()
        with open(CASES, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(OriginalJournalTests("test_the_committed_table_is_what_the_original_executable_gives_today").table_text())
        print("wrote", CASES)
    else:
        unittest.main()
