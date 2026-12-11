"""No Clip's assumptions about SK.EXE (src/runtime/noclip.c), checked on the installed game's bytes; the original slide
animation and view refresh run under Unicorn (never the game):
 - the party's x and y are written only by the two step routines, the floor arrival, the same-floor warp, the falls and the
   new game start, and only the two step routines add or subtract a step;
 - the forward and backward steps are called by one key handler each and test only the wall bit of the cell they leave;
 - the hooked call sites, the tables they read and the first routines after each position update are what the hooks name;
 - the forward step's slide animation (0x40343A) indexes its tables by the distance to the wall ahead, which the original step
   never has below one: with zero it reads before its tables (the crash of session 028 on level13e), and the view state the
   hooks write is the one the original 0x40338B leaves when no wall is near, which the animation skips.
Skipped without the installed game; the generated-source checks are skipped before the first lift."""
import os
import re
import struct
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(ROOT, "tools"), os.path.join(ROOT, "tools", "unicorn"),
                os.path.join(ROOT, "third_party", "pcrecomp", "tools", "le")]

try:
    import run_lift
    import sk_maps
    from capstone import Cs, CS_ARCH_X86, CS_MODE_32
    from le_parse import LEImage
except ImportError as error:
    raise unittest.SkipTest("use the research environment (tools/setup.ps1 -Research): %s" % error)

try:
    import emu_core
    import sk_emu
except ImportError:
    sk_emu = None

GAME = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
EXE = os.path.join(GAME, "SK.EXE")
GEN = os.path.join(ROOT, "src", "recomp", "gen")
FORWARD, BACKWARD = 0x4726E3, 0x472A0F
PARTY_X, PARTY_Y = 0x69C69A, 0x69C698


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as handle:
        return handle.read()


class LiftTable(unittest.TestCase):
    def test_the_hooks_and_overrides_name_the_functions_of_noclip_c(self):
        source = read("src", "runtime", "noclip.c")
        expected = {0x472714: "sk_noclip_wall_ahead", 0x472A3A: "sk_noclip_wall_behind",
                    0x472C9A: "sk_noclip_objects_ahead", 0x472E27: "sk_noclip_objects_behind",
                    0x421770: "sk_noclip_door_gate"}
        for address, name in expected.items():
            self.assertEqual(name, run_lift.CALL_HOOKS[address])
            self.assertIn("void %s(void) {" % name, source)
        for address, name in ((0x4039CB, "sk_noclip_viewed"), (0x403646, "sk_noclip_arrived")):
            self.assertEqual(name, run_lift.OVERRIDES[address])
            self.assertIn("void %s(void (*lifted)(void)) {" % name, source)
        self.assertEqual({0x434821, 0x43482C, 0x434836, 0x434840, 0x43484A, 0x434854}, set(run_lift.INSTRUCTION_HOOKS),
                         "No Clip adds no instruction hook")

    @unittest.skipUnless(os.path.isdir(GEN) and os.listdir(GEN), "no lifted source yet")
    def test_the_lifted_source_has_the_call_lines_the_hooks_follow(self):
        text = "".join(read("src", "recomp", "gen", name) for name in sorted(os.listdir(GEN)) if name.endswith(".c"))
        for address, target in ((0x472714, "0x42c14d"), (0x472A3A, "0x42c14d"), (0x472C9A, "0x4028e0"), (0x472E27, "0x4028e0"),
                                (0x421770, "0x474904")):
            line = "/* 0x%08X: call %s */" % (address, target)
            self.assertGreaterEqual(text.count(line), 1, line)
            at = text.index(line)
            self.assertIn("RECOMP_FLAGS_IN();", text[at:at + 200])
            self.assertNotIn("\nL_", text[at:text.index("RECOMP_FLAGS_IN();", at)])


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
class OriginalRoutines(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(EXE, "rb") as handle:
            image, cls.low, cls.objects, _ = LEImage(handle.read()).build(0x400000)
        cls.image = bytes(image)
        cls.code = [o for o in cls.objects if o["index"] == 1][0]
        cls.md = Cs(CS_ARCH_X86, CS_MODE_32)
        cls.md.detail = False

    def bytes_at(self, address, size):
        return self.image[address - self.low:address - self.low + size]

    def listing(self, address, count):
        out = []
        for insn in self.md.disasm(self.bytes_at(address, count * 8), address):
            out.append((insn.address, insn.mnemonic, insn.op_str))
            if len(out) == count:
                break
        return out

    def calls_to(self, target):
        """Every direct `call rel32` to `target` in the code object (a byte scan that checks the opcode only)."""
        start, size = self.code["addr"] - self.low, self.code["vsize"]
        found = []
        for at in range(start, start + size - 5):
            if self.image[at] == 0xE8:
                rel = struct.unpack_from("<i", self.image, at + 1)[0]
                if self.code["addr"] + (at - start) + 5 + rel == target:
                    found.append(self.code["addr"] + (at - start))
        return found

    def test_the_step_routines_have_one_caller_each(self):
        self.assertEqual([0x421815], self.calls_to(FORWARD))
        self.assertEqual([0x4218C6], self.calls_to(BACKWARD))

    def test_the_wall_test_is_the_cell_read_the_hooks_follow(self):
        for address, mask_table in ((0x472714, 0x4EE97E), (0x472A3A, 0x4EE982)):
            before = self.listing(address - 0x1A, 14)
            self.assertTrue(any(op == "mov" and "[eax + 0x%x]" % mask_table in args for _, op, args in before), hex(address))
            after = self.listing(address, 6)
            self.assertEqual(("call", "0x42c14d"), after[0][1:])
            self.assertEqual(["cwde", "test"], [m for _, m, _ in after[1:3]])
            self.assertEqual("test", after[2][1])
            self.assertEqual("eax, ecx", after[2][2])
            self.assertEqual("sete", after[3][1])

    def test_the_object_checks_run_the_same_routine_before_anything_else_of_the_side(self):
        for address in (0x472C9A, 0x472E27):
            after = self.listing(address, 4)
            self.assertEqual(("call", "0x4028e0"), after[0][1:])
            self.assertEqual(("test", "ax, ax"), after[1][1:])
            self.assertEqual("jne", after[2][1])
            self.assertEqual(("mov", "eax, 1"), after[3][1:])

    def test_the_tables_are_the_unit_steps_and_the_wall_bits(self):
        self.assertEqual([8, 2, 4, 1, 4, 1, 8, 2], list(self.bytes_at(0x4EE97E, 8)))
        self.assertEqual((0, -1, 0, 1), struct.unpack("<4h", self.bytes_at(0x4EFA2E, 8)))
        self.assertEqual((-1, 0, 1, 0), struct.unpack("<4h", self.bytes_at(0x4EFA36, 8)))

    def test_the_position_is_written_only_by_the_known_routines(self):
        text = []
        data = self.bytes_at(self.code["addr"], self.code["vsize"])
        pos = 0
        while pos < len(data):
            got = False
            for insn in self.md.disasm(data[pos:], self.code["addr"] + pos):
                got = True
                pos = insn.address - self.code["addr"] + insn.size
                if insn.mnemonic in ("mov", "add", "sub", "inc", "dec") and re.search(r"word ptr \[0x69c69[a8]\]", insn.op_str) \
                        and insn.op_str.startswith("word ptr"):
                    text.append((insn.address, insn.mnemonic))
            pos += 1
        writers = {address for address, _ in text}
        steps = {0x4727DB, 0x4727EA, 0x472A95, 0x472AA4}
        known = {0x42C67F, 0x42C686, 0x44DC6A, 0x44DC76, 0x468E10, 0x468E17, 0x468FBF, 0x468FC6, 0x49A336, 0x49A33F,
                 0x49A90F, 0x49A918}
        self.assertEqual(steps | known, writers)
        self.assertEqual(steps, {a for a, m in text if m in ("add", "sub")})

    def test_the_forward_key_opens_the_door_ahead_before_it_steps(self):
        listing = self.listing(0x421770, 14)
        self.assertEqual(("call", "0x474904"), listing[0][1:])
        self.assertEqual(("cmp", "word ptr [0x69c4e4], 0"), listing[1][1:])
        self.assertEqual("je", listing[2][1])
        self.assertEqual(("cmp", "word ptr [0x69c5c2], 0"), listing[3][1:])
        self.assertEqual("jne", listing[4][1])
        self.assertIn(("call", "0x41ce8b"), [(m, a) for _, m, a in listing])
        self.assertEqual("call", self.listing(0x4217A1, 1)[0][1])
        self.assertEqual("0x472c8b", self.listing(0x4217A1, 1)[0][2], "without the door, the step's own checks follow")

    def test_the_first_routine_after_each_position_update_is_the_one_overridden(self):
        forward = self.listing(0x4727EA, 5)
        self.assertEqual(("call", "0x4039cb"), forward[1][1:], "forward: the view builder right after the y update")
        backward = self.listing(0x472AA4, 7)
        calls = [(a, args) for a, m, args in backward if m == "call"]
        self.assertEqual("0x403646", calls[0][1], "backward: the first call after the y update")
        self.assertEqual(0x4039CB, int(self.listing(0x4039CB, 1)[0][0]))
        self.assertEqual("push", self.listing(0x4039CB, 1)[0][1])
        self.assertEqual("push", self.listing(0x403646, 1)[0][1:2][0])


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
class Level13eFixture(unittest.TestCase):
    CPP = os.path.join(ROOT, "tests", "noclip_tests.cpp")

    def table(self, name):
        with open(self.CPP, encoding="utf-8") as handle:
            text = handle.read()
        body = re.search(r"%s\[[^\]]*\]\s*=\s*\{(.*?)\};" % name, text, re.S).group(1)
        return [int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", body)]

    def test_the_harness_tables_are_level_13e_as_the_original_loader_builds_it(self):
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(os.path.dirname(EXE), 21))
        cells = sk_maps.maze_cells(maze)
        self.assertEqual((maze["width"], maze["height"]), (12, 13))
        self.assertEqual(self.table("kLevel13eWalls"), [c["walls"] for row in cells for c in row])
        self.assertEqual(self.table("kLevel13eSolid"), [c["flags"] & 0x10 for row in cells for c in row])


if __name__ == "__main__":
    unittest.main()


def _numbers(resource):
    text = resource.decode("latin1")
    return [int(value) for value in re.findall(r"-?\d+", text[text.index("begin_data") + 10:text.index("end_data")])]


@unittest.skipUnless(sk_emu is not None and os.path.isfile(EXE), "needs the installed game and the research environment")
class OriginalViewState(unittest.TestCase):
    SLIDE, SLIDE_ENTRIES = 0x40343A, 33
    TABLE, BACKDROP = 0x6527E8, 0x6758D8
    DEPTH, LIMIT, INDEX, KIND = 0x69C5C2, 0x69C3FA, 0x69C5C8, 0x69C4E4
    BLIT_POPS = {0x416930: 0, 0x416950: 0, 0x4169A0: 0, 0x416790: 0x10, 0x416690: 0x18}

    @classmethod
    def setUpClass(cls):
        cls.target = sk_emu.Stonekeep(EXE, limits=emu_core.Limits(instructions=300000, timeout_ms=5000))
        cls.machine = cls.target.machine
        cls.blits = []
        for address, pops in cls.BLIT_POPS.items():
            cls.machine.stub(address, "blit_%X" % address, lambda machine, a=address: cls.blits.append(a),
                             "records that the blit ran; the slide animation's table reads are what is checked", pop=pops)
        cls.machine.stub(0x4039CB, "view_build", lambda machine: None, "builds the view from the cells; writes no view state", pop=0)
        cls.machine.stub(0x420DC0, "redraw", lambda machine: None, "sets redraw flags", pop=0)

    def load_wall_set(self, number):
        game = os.path.dirname(EXE)
        group = 26 + number
        words = _numbers(sk_maps.read_resource(game, group, "BWALL%02d.TBJ" % number))
        self.assertEqual(self.SLIDE_ENTRIES * 4, len(words))
        self.machine.write(self.TABLE, b"".join(struct.pack("<h", word) for word in words))
        self.machine.write(self.BACKDROP, sk_maps.read_resource(game, group, "BWALL%02d.BGF" % number)[:0x4D])

    def slide(self, depth):
        """The seven frames of a forward step with the view state 0x40338B stores for `depth`: the table reads and blits
        of each frame, and how each frame ended."""
        frames = []
        for frame in range(7):
            self.machine.write16(self.DEPTH, depth & 0xFFFF)
            if frame == 0:
                self.machine.write16(self.INDEX, (depth << 3) & 0xFFFF)
            del self.blits[:]
            result = self.target.call(self.SLIDE, 1, frame, trace=emu_core.Trace(calls=False, reads=((0x652000, 0x654000), (0x675000, 0x676000))))
            reads = [address for _, kind, address, _, _ in result.accesses if kind == "read"]
            frames.append((result.status, reads, len(self.blits)))
        return frames

    def test_every_distance_the_game_steps_with_stays_inside_the_slide_tables(self):
        for number in range(1, 6):
            self.load_wall_set(number)
            for depth in range(1, 5):
                for status, reads, blits in self.slide(depth):
                    self.assertEqual("returned", status)
                    self.assertTrue(reads and blits, (number, depth))
                    for address in reads:
                        in_table = self.TABLE <= address < self.TABLE + 8 * self.SLIDE_ENTRIES
                        in_backdrop = self.BACKDROP <= address < self.BACKDROP + 0x50
                        self.assertTrue(in_table or in_backdrop, (number, depth, hex(address)))

    def test_a_wall_in_the_party_s_own_cell_makes_the_animation_read_before_its_tables(self):
        self.load_wall_set(1)
        for status, reads, blits in self.slide(0):
            self.assertEqual("returned", status)
            self.assertTrue(any(address < self.TABLE for address in reads), "reads below the table")
            self.assertTrue(any(address < self.BACKDROP for address in reads if address >= 0x675000), "and below the backdrop table")

    def test_with_no_wall_near_the_animation_does_not_run(self):
        self.load_wall_set(1)
        self.machine.write16(self.LIMIT, 0x3E8)
        for frame in range(7):
            self.machine.write16(self.DEPTH, 0xFFFF)
            self.machine.write16(self.INDEX, 0xFFF8)
            del self.blits[:]
            result = self.target.call(self.SLIDE, 1, frame, trace=emu_core.Trace(calls=False, reads=((0x652000, 0x654000), (0x675000, 0x676000))))
            self.assertEqual("returned", result.status)
            self.assertEqual([], [a for _, kind, a, _, _ in result.accesses if kind == "read"])
            self.assertEqual([], self.blits)
            self.assertEqual(0xFFF8, self.machine.u16(self.INDEX), "and the slide index is left alone")

    def refresh(self, x, y, facing, walls):
        width, height = 12, 6
        grid = self.target.allocate(54 * 54 * 21)
        self.machine.write32(0x4ECD0D, grid)
        for row in range(height):
            self.machine.write16(0x699DF8 + 2 * row, row * width)
        self.machine.write16(0x69C4F4, width)
        self.machine.write16(0x69C4F2, height)
        for cy in range(height):
            for cx in range(width):
                cell = grid + (cy * width + cx) * 21
                self.machine.write(cell, bytes(21))
                self.machine.write(cell + 2, bytes([walls.get((cx, cy), 0)]))
        for address, value in ((0x69C69A, x), (0x69C698, y), (0x69C6AE, facing)):
            self.machine.write16(address, value)
        result = self.target.call(0x40338B)
        self.assertEqual("returned", result.status)
        return tuple(self.machine.u16(a) for a in (self.DEPTH, self.LIMIT, self.INDEX, self.KIND))

    def test_the_view_the_hooks_write_is_what_the_original_refresh_stores_when_no_wall_is_near(self):
        self.assertEqual((0xFFFF, 0x3E8, 0xFFF8, 0), self.refresh(10, 3, 1, {}))
        source = read("src", "runtime", "noclip.c")
        header = read("src", "runtime", "noclip.h")
        for line in ("put_word(SK_NC_VIEW_DEPTH_VA, -1);", "put_word(SK_NC_VIEW_LIMIT_VA, 0x3E8);",
                     "put_word(SK_NC_VIEW_SLIDE_VA, -8);", "put_word(SK_NC_WALL_KIND_VA, 0);"):
            self.assertIn(line, source)
        for name, address in (("SK_NC_VIEW_DEPTH_VA", self.DEPTH), ("SK_NC_VIEW_LIMIT_VA", self.LIMIT),
                              ("SK_NC_VIEW_SLIDE_VA", self.INDEX), ("SK_NC_WALL_KIND_VA", self.KIND)):
            self.assertIn("%s = 0x%X" % (name, address), header)

    def test_a_wall_in_the_party_s_cell_is_what_the_original_refresh_stores_for_distance_zero(self):
        depth, limit, index, kind = self.refresh(10, 3, 1, {(10, 3): 0x02 | 0x20})
        self.assertEqual((0, 0, 0), (depth, limit, index))
        self.assertEqual(0x20, kind, "the door mark the forward key opens a door for")
        self.assertEqual((2, 0x3E8, 0x10, 0), self.refresh(10, 3, 1, {(8, 3): 0x02}), "a wall two cells away: distance two")
