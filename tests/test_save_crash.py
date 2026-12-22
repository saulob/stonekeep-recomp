"""The save crash of issue 4 in the original SK.EXE, without starting the game.

One pass of the Save screen (0x40A080) runs under Unicorn with input, sound and drawing replaced by stubs. The save itself is
the game's own code (0x408CEE), with its file calls served by real files in a temporary folder."""
import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tools", "unicorn"), os.path.join(ROOT, "tools")]

try:
    import emu_core
    import sk_emu
    import sk_maps
except ImportError as error:
    raise unittest.SkipTest("ESSENTIAL: Unicorn and Capstone are missing (%s); tools/setup.ps1 -Research creates the environment" % error)

EXE = sk_maps.game_exe(sk_maps.default_game_dir())

PASS, CLICK, FOLLOW_FIELD, SAVE, SLOT_LIST = 0x40A080, 0x408219, 0x4080C0, 0x408CEE, 0x408EFF
PAGE, STATE, EDIT_OFF, ACTIVE = 0x69C64C, 0x6388C6, 0x5CA4B8, 0x5CA418
LAST_BUTTONS, FIRST_SLOT, HOVERED, CONTROLS, WORK_BUFFER = 0x69C412, 0x6388BE, 0x6388C0, 0x5CA2A8, 0x4ECD05
ITEM_TYPES, ITEM_TYPES_BYTES = 0x69A170, 0x4000
SLOT_IN_PROGRESS = 0x4E4344
PROMPT, SAVE_FAILED = 0x41B000, 0x4E11E6
COPY_BUFFER, COPY_BUFFER_BYTES = 0x62316C, 0x10000
SAVING, LOADING, SAVED, LOADED = 10, 11, 0x10, 0x11
ENTER, ON_ROW, OUTSIDE = 13, (0x100, 0x40), (5, 5)
ENVIRONMENT = b"PATH=C:\\\0DOS4G=QUIET\0COMSPEC=C:\\COMMAND.COM\0\0"
REPORTED = {"eax": 0, "ebx": 0, "ecx": 0xFFFFFFFF, "edx": 0, "edi": 0x54454955, "ebp": 0}
REPORTED_ESI_MINUS_ESP = 0x006A5710 - 0x006A4EC0
NAME_BYTES, THUMBNAIL_BYTES = 0x100, 0x7E4
ROW_BYTES = 2 * THUMBNAIL_BYTES + 4
PARTY_BYTES = 15 + 4 * 0x4CF
ROWS_DRAWN = 0x5CA4B6


class Disk:
    """The game's fopen, fwrite and fclose on real files under one folder, with a space limit."""

    def __init__(self, root, room=None, read_only=False):
        self.root, self.room, self.read_only = root, room, read_only
        self.open, self.next = {}, 0x5AFE0000

    def path(self, name):
        parts = name.lower().split("\\")
        if parts[0] != "savegame" or any(part in ("", ".", "..") for part in parts):
            raise emu_core.EmulationError("unexpected path %r" % name)
        return os.path.join(self.root, *parts)

    def fopen(self, machine):
        name = machine.read(machine.reg("eax"), 64).split(b"\0")[0].decode("ascii")
        mode = machine.read(machine.reg("edx"), 4).split(b"\0")[0]
        if mode != b"wb":
            raise emu_core.EmulationError("unexpected mode %r" % mode)
        if self.read_only:
            return 0
        path = self.path(name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        self.next += 1
        self.open[self.next] = open(path, "wb", buffering=0)
        return self.next

    def fwrite(self, machine):
        size, count = machine.reg("edx"), machine.reg("ebx")
        stream = self.open[machine.reg("ecx")]
        total = size * count
        if self.room is not None:
            total = min(total, self.room)
            self.room -= total
        if total:
            stream.write(machine.read(machine.reg("eax"), total))
        return total // size

    def fclose(self, machine):
        self.open.pop(machine.reg("eax")).close()
        return 0

    def copy_session_file(self, machine):
        target, source = (self.path(machine.read(machine.reg(name), 64).split(b"\0")[0].decode("ascii")) for name in ("eax", "edx"))
        if not os.path.isfile(source):
            return 1
        if self.read_only:
            return 0
        with open(source, "rb") as stream:
            data = stream.read()
        kept = data if self.room is None else data[:self.room]
        if self.room is not None:
            self.room -= len(kept)
        with open(target, "wb") as stream:
            stream.write(kept)
        return int(len(kept) == len(data))

    def empty_slot(self, machine):
        folder = os.path.join(self.root, "savegame", "game%02d" % machine.u32(SLOT_IN_PROGRESS))
        if os.path.isdir(folder) and not self.read_only:
            for leaf in os.listdir(folder):
                os.remove(os.path.join(folder, leaf))
        machine.write32(SLOT_IN_PROGRESS, 0xFFFFFFFF)
        return 0

    def close(self):
        for stream in self.open.values():
            stream.close()


class Dos(Disk):
    """int 21h on real files, as dos32.c answers it: the game's own C library opens, buffers, writes and closes. `errors` counts what
    dos32_file_errors counts; `count_probes` adds what 0.1.2 also counted, an open for writing of a file that is not there yet."""

    def __init__(self, root, fail_open=None, fail_close=None, fail_write=None, room=None, count_probes=False):
        super().__init__(root, room)
        self.count_probes, self.probes, self.created = count_probes, [], []
        self.fail_open, self.fail_close, self.fail_write = fail_open, fail_close, fail_write
        self.handles, self.transfer, self.listing, self.writes, self.errors = {}, 0, [], [], 0

    def text(self, machine, name="edx"):
        return machine.read(machine.reg(name), 64).split(b"\0")[0].decode("ascii")

    def interrupt(self, machine):
        service = getattr(self, "service_%02X" % (machine.reg("eax") >> 8 & 0xFF), None)
        if service is None:
            raise emu_core.EmulationError("int 21h AX=%04X" % (machine.reg("eax") & 0xFFFF))
        error = service(machine)
        flags = machine.reg("eflags") & ~1
        if error:
            machine.set_reg("eax", machine.reg("eax") & 0xFFFF0000 | error)
            flags |= 1
        machine.set_reg("eflags", flags)

    def service_1A(self, machine):
        self.transfer = machine.reg("edx")

    def service_19(self, machine):
        machine.set_reg("eax", machine.reg("eax") & 0xFFFFFF00 | 2)

    def service_3C(self, machine):
        path = self.path(self.text(machine))
        if os.path.basename(path) == self.fail_open:
            self.errors += 1
            return 5
        self.created.append(os.path.basename(path))
        return self.opened(machine, path, "w+b")

    def service_3D(self, machine):
        path, writing = self.path(self.text(machine)), machine.reg("eax") & 3
        if os.path.isfile(path):
            return self.opened(machine, path, "r+b" if writing else "rb")
        if writing:
            self.probes.append(os.path.basename(path))
            self.errors += self.count_probes
        return 2

    def opened(self, machine, path, mode):
        handle = next(number for number in range(5, 64) if number not in self.handles)
        self.handles[handle] = open(path, mode, buffering=0)
        machine.set_reg("eax", machine.reg("eax") & 0xFFFF0000 | handle)

    def service_3E(self, machine):
        stream = self.handles.pop(machine.reg("ebx") & 0xFFFF)
        stream.close()
        leaf = os.path.basename(stream.name)
        if leaf == self.fail_close and self.writes_of(leaf):  # not the close inside the C library's open, which it checks
            self.fail_close = None
            self.errors += 1
            return 5

    def service_3F(self, machine):
        data = self.handles[machine.reg("ebx") & 0xFFFF].read(machine.reg("ecx"))
        if data:
            machine.write(machine.reg("edx"), data)
        machine.set_reg("eax", len(data))

    def service_40(self, machine):
        stream, wanted = self.handles[machine.reg("ebx") & 0xFFFF], machine.reg("ecx")
        leaf, taken, error = os.path.basename(stream.name), wanted, 0
        if self.fail_write and self.fail_write[:2] == (leaf, len(self.writes_of(leaf))):
            taken, error = self.fail_write[2:]
        if self.room is not None:
            taken = min(taken, self.room)
            self.room -= taken
        self.writes.append((leaf, wanted))
        if taken:
            stream.write(machine.read(machine.reg("edx"), taken))
        self.errors += taken != wanted
        machine.set_reg("eax", taken)
        return error

    def writes_of(self, leaf):
        return [size for name, size in self.writes if name == leaf]

    def service_41(self, machine):
        path = self.path(self.text(machine))
        if not os.path.isfile(path):
            return 2
        os.remove(path)

    def service_42(self, machine):
        offset = (machine.reg("ecx") & 0xFFFF) << 16 | machine.reg("edx") & 0xFFFF
        offset -= (offset & 0x80000000) << 1
        position = self.handles[machine.reg("ebx") & 0xFFFF].seek(offset, machine.reg("eax") & 3)
        machine.set_reg("edx", machine.reg("edx") & 0xFFFF0000 | position >> 16)
        machine.set_reg("eax", machine.reg("eax") & 0xFFFF0000 | position & 0xFFFF)

    def service_44(self, machine):
        machine.set_reg("edx", 2)

    def service_4E(self, machine):
        folder, pattern = os.path.split(self.path(self.text(machine)))
        names = sorted(os.listdir(folder)) if os.path.isdir(folder) else []
        self.listing = [os.path.join(folder, name) for name in names if pattern in ("*.*", name.lower())]
        return self.service_4F(machine)

    def service_4F(self, machine):
        if not self.listing:
            return 18
        path = self.listing.pop(0)
        machine.write(self.transfer + 0x15, b"\x20" + bytes(4) + os.path.getsize(path).to_bytes(4, "little")
                      + os.path.basename(path).upper().encode("ascii") + b"\0")

    def service_57(self, machine):
        if not machine.reg("eax") & 0xFF:
            machine.set_reg("ecx", machine.reg("ecx") & 0xFFFF0000)
            machine.set_reg("edx", machine.reg("edx") & 0xFFFF0000 | 14 << 9 | 1 << 5 | 1)

    def close(self):
        super().close()
        for stream in self.handles.values():
            stream.close()


class Screen:
    """The Save and Load screen in the original executable, its three rows on display."""

    def __init__(self, disk=None, fixed=False):
        self.target = sk_emu.Stonekeep(EXE, limits=emu_core.Limits(instructions=1_000_000, timeout_ms=5_000))
        self.machine = self.target.machine
        self.machine.map("environment", 0, 0x1000, "rw", ENVIRONMENT)
        self.keys, self.pressed, self.position, self.prompts = [], False, ON_ROW, []
        stub = self.machine.stub
        stub(0x469B13, "buttons", lambda m: int(self.pressed), "any mouse button held")
        stub(0x43C458, "key ready", lambda m: int(bool(self.keys)), "a key waits")
        stub(0x43C478, "read key", lambda m: self.keys.pop(0), "the next key")
        stub(0x469458, "pointer", self._pointer, "x and y words at eax")
        for address in (0x48C984, 0x4094EF, 0x409180):
            stub(address, "stub_%X" % address, lambda m: 0, "sound and drawing: the screen's state is elsewhere")
        if disk is None:
            stub(SAVE, "save", lambda m: 1, "the answer of a save that worked")
        else:
            stub(0x44D378, "floor file", lambda m: 1, "writes the current floor before gameinfo.sav is opened")
            if isinstance(disk, Dos):
                self.machine.interrupts[0x21] = disk.interrupt
                stub(PROMPT, "prompt", self._prompt, "shows the format at [esp+8] and waits for a key")
                stub(0x4AC110, "malloc", lambda m: self.target.allocate(m.reg("eax")), "the C library's malloc of eax bytes")
                stub(0x4AC0B2, "free", lambda m: 0, "the C library's free of eax")
                self.machine.write32(COPY_BUFFER, self.target.allocate(COPY_BUFFER_BYTES))
            else:
                stub(0x430B5E, "fopen", disk.fopen, "0x430B5E opens eax with mode edx")
                stub(0x430B84, "fwrite", disk.fwrite, "0x430B84 writes ebx items of edx bytes from eax to ecx")
                stub(0x418354, "fclose", disk.fclose, "0x418354 closes eax")
                stub(0x408C57, "empty slot", disk.empty_slot, "deletes every file of the slot at 0x4E4344")
                stub(0x44B723, "copy", disk.copy_session_file, "0x44B723 copies the session file edx to eax; 1 when there is none")
            self.picture = self.target.allocate(3 * ROW_BYTES)
            stub(0x40F150, "picture", lambda m: self.picture, "the thumbnail resource")
            self.machine.write32(WORK_BUFFER, self.target.allocate(0x1000))
            self.machine.write32(ITEM_TYPES, self.target.allocate(ITEM_TYPES_BYTES))
        if fixed:
            stub(CLICK, "no field hit", lambda m: 0, "sk_menu_slot_click answers 0 (tests/save_click_tests.cpp)")
        self.names = []
        self.machine.write16(PAGE, 7)
        for index in range(9):
            control, top = CONTROLS + index * 0x16, 0x38 + index // 3 * 0x29
            text = self.target.allocate(NAME_BYTES)
            self.machine.write(text, b"Slot\0")
            self.names.append(text)
            for offset, value in ((0, 1), (2, 0xF8), (4, top), (6, 0x12F), (8, top + 0x26), (0x14, NAME_BYTES)):
                self.machine.write16(control + offset, value)
            self.machine.write32(control + 0x10, text)

    def _prompt(self, machine):
        esp = machine.reg("esp")
        self.prompts.append((machine.u32(esp + 4), machine.u32(esp + 8)))
        return 0

    def _pointer(self, machine):
        at = machine.reg("eax")
        machine.write16(at, self.position[0])
        machine.write16(at + 2, self.position[1])

    def tick(self, state=SAVING, key=None, click=False, position=ON_ROW, editing=True, first=0):
        machine = self.machine
        self.keys, self.pressed, self.position = [key] if key else [], click, position
        machine.write16(STATE, state)
        machine.write16(FIRST_SLOT, first)
        machine.write16(HOVERED, 0)
        machine.write16(LAST_BUTTONS, 0)
        machine.write16(EDIT_OFF, 0 if editing else 1)
        machine.write32(ACTIVE, CONTROLS if editing else 0)
        return self.target.call(PASS, registers={"ebx": 0xB1, "esi": 0xE1, "edi": 0xD1, "ebp": 0xB9})

    def list_slots(self, first=0):
        """The original's own reader of the three rows on display (0x408EFF): the names and thumbnails the files hold. It rebuilds the
        controls, three to a row, the name field first."""
        machine = self.machine
        machine.write16(STATE, LOADING)
        machine.write16(FIRST_SLOT, first)
        machine.write16(ROWS_DRAWN, 0)
        result = self.target.call(SLOT_LIST)
        rows = [machine.read(machine.u32(CONTROLS + index * 3 * 0x16 + 0x10), NAME_BYTES).split(b"\0")[0] for index in range(3)]
        return result, rows, [bytes(machine.read(self.picture + index * ROW_BYTES, ROW_BYTES)) for index in range(3)]

    def name(self, data):
        self.machine.write(self.names[0], data.ljust(NAME_BYTES, b"\0")[:NAME_BYTES])

    def state(self):
        return self.machine.u16(STATE), self.machine.u32(ACTIVE), self.machine.u16(EDIT_OFF)


def world(result, target):
    low, high = target.stack_top - 0x2000, target.stack_top + 0x200
    return {address: value[1] for address, value in result.changes.items() if not low <= address < high}


class SaveCrashTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not os.path.isfile(EXE):
            raise unittest.SkipTest("ESSENTIAL: the original SK.EXE is not in game/prepared/<edition>")

    def assert_reported_crash(self, result):
        self.assertEqual(result.status, "invalid_access", result.detail)
        self.assertIn("read of unmapped 0x54454955 (1 bytes) at pc 0x0040CD61", result.detail)
        self.assertEqual({name: result.registers[name] for name in REPORTED}, REPORTED)
        self.assertEqual(result.registers["esi"] - result.registers["esp"], REPORTED_ESI_MINUS_ESP)

    def test_enter_and_a_click_in_one_tick_give_the_reported_registers(self):
        screen = Screen()
        self.assertEqual(screen.machine.u32(0x10), 0x54454955)
        self.assert_reported_crash(screen.tick(key=ENTER, click=True))
        self.assertEqual(screen.state()[:2], (SAVED, 0))

    def test_every_row_crashes_and_nothing_else_does(self):
        for row in range(3):
            self.assert_reported_crash(Screen().tick(key=ENTER, click=True, position=(0x100, 0x40 + row * 0x29)))
        for options in (dict(key=ENTER), dict(key=ENTER, click=True, position=OUTSIDE), dict(click=True), dict(key=ord("a"))):
            screen = Screen()
            screen.machine.stub(0x4087B9, "type", lambda m: 0, "types one character: needs the font")
            self.assertEqual(screen.tick(**options).status, "returned", options)

    def test_a_click_after_a_save_or_a_load_is_the_same_fault(self):
        for state in (SAVED, LOADED):
            self.assert_reported_crash(Screen().tick(state=state, click=True, editing=False))

    def test_with_the_override_the_tick_ends_like_a_click_outside_the_rows(self):
        for options in (dict(key=ENTER), dict(state=SAVED, editing=False), dict(state=LOADED, editing=False)):
            fixed, outside = Screen(fixed=True), Screen()
            after = fixed.tick(click=True, **options)
            reference = outside.tick(click=True, position=OUTSIDE, **options)
            self.assertEqual((after.status, reference.status), ("returned", "returned"))
            self.assertEqual(after.registers["esp"], fixed.target.stack_top)
            for register in ("ebx", "esi", "edi", "ebp"):
                self.assertEqual(after.registers[register], reference.registers[register], register)
            self.assertEqual(fixed.state(), outside.state())
            self.assertEqual(fixed.state()[1:], (0, 1))
            pointer = set(range(0x5CA410, 0x5CA414)) | {HOVERED, HOVERED + 1}
            changed, expected = world(after, fixed.target), world(reference, outside.target)
            self.assertEqual({a: v for a, v in changed.items() if a not in pointer},
                             {a: v for a, v in expected.items() if a not in pointer})


class SavedFilesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not os.path.isfile(EXE):
            raise unittest.SkipTest("ESSENTIAL: the original SK.EXE is not in game/prepared/<edition>")

    def save(self, folder, name=b"Slot", slot=0, click=False, fixed=False, room=None, read_only=False):
        disk = Disk(folder, room, read_only)
        try:
            screen = Screen(disk, fixed)
            screen.name(name)
            result = screen.tick(key=ENTER, click=click, first=slot)
            self.assertEqual(disk.open, {}, "every file is closed")
            return screen, result
        finally:
            disk.close()

    def files(self, folder, slot=0):
        found = {}
        for leaf in ("gameinfo.dat", "gameinfo.sav"):
            path = os.path.join(folder, "savegame", "game%02d" % slot, leaf)
            if os.path.isfile(path):
                with open(path, "rb") as stream:
                    found[leaf] = stream.read()
        return found

    def test_the_crash_comes_after_both_files_are_complete_and_closed(self):
        with tempfile.TemporaryDirectory(prefix="Größe ") as plain, tempfile.TemporaryDirectory(prefix="Größe ") as crashed:
            _, result = self.save(plain)
            self.assertEqual(result.status, "returned", result.detail)
            _, result = self.save(crashed, click=True)
            self.assertIn("0x54454955", result.detail)
            files = self.files(plain)
            self.assertEqual(set(files), {"gameinfo.dat", "gameinfo.sav"})
            self.assertEqual(len(files["gameinfo.dat"]), NAME_BYTES + 2 * THUMBNAIL_BYTES + 4)
            self.assertEqual(self.files(crashed), files)

    def test_names_slots_and_repeated_saves_with_the_override(self):
        names = (b"", "Höhle süß ÄÖÜß".encode("cp437"), "Grüße".encode("cp1252"), b"x" * 0xFF, b"y" * NAME_BYTES)
        with tempfile.TemporaryDirectory() as folder:
            for slot in (0, 1, 17):
                for name in names:
                    screen, result = self.save(folder, name, slot, click=True, fixed=True)
                    self.assertEqual(result.status, "returned", result.detail)
                    self.assertEqual(screen.state(), (SAVED, 0, 1))
                    self.assertEqual(self.files(folder, slot)["gameinfo.dat"][:NAME_BYTES], name.ljust(NAME_BYTES, b"\0"))
            self.assertEqual(sorted(os.listdir(os.path.join(folder, "savegame"))), ["game00", "game01", "game17"])

    def test_a_save_that_fails_never_reaches_the_closing_state(self):
        with tempfile.TemporaryDirectory() as folder:
            self.save(folder)
            complete = self.files(folder)
            screen, result = self.save(folder, read_only=True)
            self.assertEqual(result.status, "returned", result.detail)
            self.assertEqual(screen.state()[0], SAVING)
            self.assertEqual(self.files(folder), complete, "a slot that cannot be opened is untouched")
            for room in (0, NAME_BYTES, len(complete["gameinfo.dat"]), len(complete["gameinfo.dat"]) + 4096):
                screen, result = self.save(folder, slot=1, room=room)
                self.assertEqual(result.status, "returned", result.detail)
                self.assertEqual(screen.state()[0], SAVING, room)
                self.assertEqual(self.files(folder), complete, "the other slot is untouched")

    def test_the_original_loses_the_earlier_save_when_the_disk_is_full(self):
        with tempfile.TemporaryDirectory() as folder:
            self.save(folder, b"Earlier")
            self.assertEqual(len(self.files(folder)), 2)
            screen, result = self.save(folder, b"Later", room=NAME_BYTES)
            self.assertEqual(result.status, "returned", result.detail)
            self.assertEqual(screen.state()[0], SAVING)
            self.assertEqual(self.files(folder), {}, "what save_guard.cpp prevents")


class WriteFaultTests(unittest.TestCase):
    """The game's own C library on int 21h: which failures the game notices, and that every one of them is counted."""

    FLOOR = b"floor" * 2000

    @classmethod
    def setUpClass(cls):
        if not os.path.isfile(EXE):
            raise unittest.SkipTest("ESSENTIAL: the original SK.EXE is not in game/prepared/<edition>")
        cls.screen, cls.disk, cls.complete = cls.save(cls)

    def save(self, **faults):
        with tempfile.TemporaryDirectory(prefix="Größe ") as folder:
            slot = os.path.join(folder, "savegame", "game00")
            os.makedirs(slot)
            with open(os.path.join(folder, "savegame", "runes.dat"), "wb") as stream:
                stream.write(WriteFaultTests.FLOOR)
            disk = Dos(folder, **faults)
            try:
                screen = Screen(disk)
                screen.name(b"Slot")
                result = screen.tick(key=ENTER)
                if result.status != "returned" or disk.handles:
                    raise AssertionError((result.status, result.detail, disk.handles))
            finally:
                disk.close()
            files = {}
            for leaf in os.listdir(slot):
                with open(os.path.join(slot, leaf), "rb") as stream:
                    files[leaf] = stream.read()
            return screen, disk, files

    def test_a_save_without_faults_is_whole_and_counts_nothing(self):
        self.assertEqual(self.screen.state(), (SAVED, 0, 1))
        self.assertEqual((self.disk.errors, self.screen.prompts), (0, []))
        self.assertEqual({name: len(data) for name, data in self.complete.items()},
                         {"gameinfo.dat": NAME_BYTES + ROW_BYTES, "gameinfo.sav": 115459, "runes.dat": len(self.FLOOR)})
        self.assertEqual(self.complete["gameinfo.sav"][:2], b"\1\0")
        self.assertEqual(self.complete["runes.dat"], self.FLOOR)

    def test_the_game_takes_a_failed_close_or_flush_for_a_save(self):
        for leaf in ("gameinfo.dat", "gameinfo.sav", "runes.dat"):
            screen, disk, _ = self.save(fail_close=leaf)
            self.assertEqual((screen.state()[0], disk.errors, screen.prompts), (SAVED, 1, []), leaf)
        for leaf in ("gameinfo.dat", "gameinfo.sav"):
            last = len(self.disk.writes_of(leaf)) - 1
            for kept, error in ((100, 0), (0, 5)):
                screen, disk, files = self.save(fail_write=(leaf, last, kept, error))
                self.assertEqual((screen.state()[0], disk.errors, screen.prompts), (SAVED, 1, []), leaf)
                self.assertEqual(len(files[leaf]), len(self.complete[leaf]) - self.disk.writes_of(leaf)[last] + kept, "truncated")

    def test_the_game_reports_a_failed_open_or_write(self):
        faults = [dict(fail_open="gameinfo.dat"), dict(fail_open="gameinfo.sav"), dict(fail_open="runes.dat"), dict(room=0),
                  dict(room=len(self.complete["gameinfo.dat"]) + 5000), dict(fail_write=("gameinfo.sav", 1, 10, 0)),
                  dict(fail_write=("gameinfo.dat", 0, 0, 5))]
        for fault in faults:
            screen, disk, _ = self.save(**fault)
            self.assertEqual(screen.state()[0], SAVING, fault)
            self.assertEqual(screen.prompts, [(0, SAVE_FAILED)], fault)
            self.assertGreater(disk.errors, 0, fault)
        self.assertEqual(screen.machine.read(SAVE_FAILED, 21), b"Unable to save game.\0")

    def test_a_full_disk_never_leaves_a_damaged_slot_uncounted(self):
        total = sum(map(len, self.complete.values()))
        for room in (4096, 4299, total // 2, total - 1, total):
            _, disk, files = self.save(room=room)
            self.assertEqual(disk.errors == 0, files == self.complete, room)


class ConfirmedSaveTests(unittest.TestCase):
    """What the port's save hook sees of a save that worked: the game's answer and the host's count, which together let it take the slot
    (FinishSlotSave in save_guard.cpp). The slot is empty before every save, as saves/pending is, for a new save and an overwrite."""

    FILES = ["bmap.dat", "gameinfo.dat", "gameinfo.sav", "imptext.txt", "inven.txt", "level01.sav", "notes.dat", "runes.dat"]

    @classmethod
    def setUpClass(cls):
        if not os.path.isfile(EXE):
            raise unittest.SkipTest("ESSENTIAL: the original SK.EXE is not in game/prepared/<edition>")

    def save(self, **options):
        with tempfile.TemporaryDirectory(prefix="Größe ") as folder:
            slot = os.path.join(folder, "savegame", "game00")
            os.makedirs(slot)
            for number, leaf in enumerate(set(self.FILES) - {"gameinfo.dat", "gameinfo.sav"}):
                with open(os.path.join(folder, "savegame", leaf), "wb") as stream:
                    stream.write(bytes([number]) * (1000 + 14321 * number))
            disk = Dos(folder, **options)
            answers = []
            try:
                screen = Screen(disk)
                screen.name(b"Slot")
                screen.machine.stub(CLICK, "no field hit", lambda m: 0, "sk_menu_slot_click answers 0 (tests/save_click_tests.cpp)")
                result = screen.tick(key=ENTER)
                self.assertEqual((result.status, disk.handles), ("returned", {}), result.detail)
                answers.append(screen.state()[0] == SAVED)
            finally:
                disk.close()
            return disk, answers[0], sorted(os.listdir(slot))

    def accepted(self, disk, answer):
        return answer and not disk.errors

    def test_the_c_library_looks_for_every_file_before_it_creates_it(self):
        disk, answer, files = self.save()
        self.assertTrue(answer)
        self.assertEqual(files, self.FILES)
        self.assertEqual(sorted(disk.probes), self.FILES)
        self.assertEqual(disk.probes, disk.created, "each probe is answered by the create that follows")

    def test_a_save_that_worked_is_accepted_and_the_count_of_0_1_2_refused_it(self):
        disk, answer, _ = self.save()
        self.assertEqual((disk.errors, self.accepted(disk, answer)), (0, True))
        disk, answer, files = self.save(count_probes=True)
        self.assertEqual((answer, files), (True, self.FILES), "the game wrote every file")
        self.assertEqual((disk.errors, self.accepted(disk, answer)), (8, False), "the 8 failed operations of the report")

    def test_a_file_that_cannot_be_created_is_still_refused(self):
        for leaf in self.FILES:
            disk, answer, _ = self.save(fail_open=leaf)
            self.assertGreater(disk.errors, 0, leaf)
            self.assertFalse(self.accepted(disk, answer), leaf)

    def test_the_model_counts_as_the_dos_layer_does(self):
        with open(os.path.join(ROOT, "third_party", "pcrecomp", "runtime", "dos32", "dos32.c"), encoding="utf-8") as stream:
            source = stream.read()
        self.assertIn("const int probe = AH(r) == 0x3D && why == ENOENT && use[0];", source)
        self.assertIn("if (fl != _O_RDONLY && !probe) file_error(", source)
        with open(os.path.join(ROOT, "src", "core", "save_guard.cpp"), encoding="utf-8") as stream:
            self.assertIn("written && !save->failures", stream.read())


class LoadBackTests(unittest.TestCase):
    """What the original's save wrote, read by the original's own code, both over int 21h on real files."""

    @classmethod
    def setUpClass(cls):
        if not os.path.isfile(EXE):
            raise unittest.SkipTest("ESSENTIAL: the original SK.EXE is not in game/prepared/<edition>")

    def save(self, folder, slot, name):
        os.makedirs(os.path.join(folder, "savegame", "game%02d" % slot), exist_ok=True)
        with open(os.path.join(folder, "savegame", "runes.dat"), "wb") as stream:
            stream.write(WriteFaultTests.FLOOR)
        disk = Dos(folder)
        try:
            screen = Screen(disk)
            screen.name(name)
            result = screen.tick(key=ENTER, first=slot)
            self.assertEqual((result.status, screen.state()[0], screen.prompts, disk.errors, disk.handles), ("returned", SAVED, [], 0, {}))
        finally:
            disk.close()

    def listing(self, folder, first):
        disk = Dos(folder)
        try:
            screen = Screen(disk)
            result, rows, pictures = screen.list_slots(first)
            self.assertEqual((result.status, screen.prompts, disk.errors, disk.handles), ("returned", [], 0, {}), result.detail)
            return rows, pictures
        finally:
            disk.close()

    def slot_files(self, folder, slot):
        found = {}
        for leaf in ("gameinfo.dat", "gameinfo.sav"):
            path = os.path.join(folder, "savegame", "game%02d" % slot, leaf)
            if os.path.isfile(path):
                with open(path, "rb") as stream:
                    found[leaf] = stream.read()
        return found

    def test_the_slot_list_reads_back_names_and_thumbnails(self):
        with tempfile.TemporaryDirectory(prefix="Größe ") as folder:
            names = ["Höhle süß ÄÖÜß".encode("cp437"), "Grüße".encode("cp1252"), b"Slot"]
            for slot, name in enumerate(names):
                self.save(folder, slot, name)
            rows, pictures = self.listing(folder, 0)
            self.assertEqual(rows, names)
            for slot, picture in enumerate(pictures):
                self.assertEqual(picture, self.slot_files(folder, slot)["gameinfo.dat"][NAME_BYTES:], "slot %d" % slot)

    def test_consecutive_saves_and_overwrites_read_back_the_latest_and_touch_no_other_slot(self):
        with tempfile.TemporaryDirectory() as folder:
            expected = {}
            steps = [(0, b"A"), (1, b"B"), (0, b"A2"), (2, b"C"), (1, b"B2"), (0, b"A3"), (2, b"C" * 0xFF)]
            for slot, name in steps:
                others = {other: self.slot_files(folder, other) for other in expected if other != slot}
                self.save(folder, slot, name)
                expected[slot] = name
                self.assertEqual({other: self.slot_files(folder, other) for other in others}, others, "the other slots")
                rows, _ = self.listing(folder, 0)
                self.assertEqual(rows, [expected.get(index, b"") for index in range(3)], (slot, name))
            self.assertEqual(sorted(os.listdir(os.path.join(folder, "savegame"))), ["game00", "game01", "game02", "runes.dat"])

    def test_the_last_page_of_slots_and_a_slot_that_was_never_saved(self):
        with tempfile.TemporaryDirectory() as folder:
            self.save(folder, 17, b"first of the last page")
            self.save(folder, 19, b"last slot")
            rows, _ = self.listing(folder, 17)
            self.assertEqual(rows, [b"first of the last page", b"", b"last slot"])
            self.assertEqual(self.listing(folder, 0)[0], [b"", b"", b""])

    def test_the_files_have_the_sizes_and_the_header_save_guard_checks(self):
        with open(os.path.join(ROOT, "src", "core", "save_guard.cpp"), encoding="utf-8") as stream:
            guard = stream.read()
        self.assertIn("kNameFileBytes = 0x100 + 2 * 0x7E4 + 4", guard)
        self.assertIn("kPartyBytes = 15 + 4 * 0x4CF", guard)
        with tempfile.TemporaryDirectory() as folder:
            self.save(folder, 5, b"Slot")
            files = self.slot_files(folder, 5)
            self.assertEqual(len(files["gameinfo.dat"]), NAME_BYTES + ROW_BYTES)
            self.assertGreaterEqual(len(files["gameinfo.sav"]), PARTY_BYTES)
            self.assertEqual(files["gameinfo.sav"][:2], b"\1\0")


if __name__ == "__main__":
    unittest.main()
