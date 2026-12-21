"""Which way a creature looks while it walks (issue 5), in the original SK.EXE, without starting the game.

The routines that step a creature (0x465AE0), choose its pose (0x465770) and frame (0x4200C0), place it and draw it (0x4201E0 down to
the blitter 0x419DB0 and the code it generates) run under Unicorn on the clean image. Only the sprite loader and the allocator are
replaced. The pictures and arguments of a made-up creature go to tests/npc_animation_cases.txt; tests/npc_animation_tests.cpp checks
the port's renderers against them. The frame tables of the real creatures are read here and never written anywhere.

    python -B tests/test_npc_animation.py --write-cases     rewrites the table from the original executable"""
import math
import os
import struct
import sys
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

CASES = os.path.join(ROOT, "tests", "npc_animation_cases.txt")
GAME = sk_maps.default_game_dir()
HAS_EXE = os.path.isfile(sk_maps.game_exe(GAME))

ACTOR, ACTOR_BYTES = 0x6771F8, 0x111
POSE, CELL_Y, CELL_X, SUB_Y, SUB_X, FACING, VISIBLE, SCALE = 4, 0x10, 0x12, 0x14, 0x16, 0x22, 0x2C, 0x32
TYPE_TABLES, TYPE_BYTES = 0x4F0E45, 0x52
PARTY_FACING, PARTY_X, PARTY_Y, VIEW = 0x69C6AE, 0x69C69A, 0x69C698, 0x623BA0
VIEW_CELL, VIEW_STEP, CELLS_SEEN, CLIP_LEFT, CLIP_RIGHT = 0x623B98, 0x623B9C, 0x69C016, 0x623B94, 0x623BAC
SCREEN_L, SCREEN_R, SCREEN_T, SCREEN_B, CLIPPING = 0x69C438, 0x69C422, 0x69C436, 0x69C420, 0x69C450
ROW_OFFSETS, SURFACE, SHADING, SINE, SINE_LOADED = 0x673470, 0x4ECD05, 0x650BC4, 0x650E1C, 0x4ECA6C
STRIDE, SKIP_X, SKIP_Y = 0x60A108, 0x60A10C, 0x60A110
BACKBUFFER, WIDTH, HEIGHT = 0x663070, 320, 200
DRAW_CREATURE, SELECT_FRAME, WALK_POSE, STEP, BLIT, FIXED_ROUTINES = 0x4201E0, 0x4200C0, 0x465770, 0x465AE0, 0x419DB0, 0x4190D0
TYPE_FILE, LOCK_FRAME, LOAD_FRAME, ALLOC, FREE, CELL_SCRIPT = 0x466410, 0x40F490, 0x499B80, 0x45EC22, 0x45EB68, 0x42DFCC
TURN_LEFT, TURN_RIGHT = 0x4E45AC, 0x4E45B4
SPRITE_CODE, SPRITE_CODE_BYTES, FIXED_OFFSET, BLITTER_BYTES = 0x0D000000, 0xA000, 0x8000, 0x7BCC
MIRRORED = 0xFFFF8000

NORTH, WEST, SOUTH, EAST = range(4)
AHEAD = ((0, 1), (-1, 0), (0, -1), (1, 0))
AWAY, LEFT, TOWARD, RIGHT = range(4)  # (facing - view) & 3
CREATURE = 8
STILL, NEAR_CELL = 7, 1

# The made-up creature: a light head over the left half of a dark foot, so that which way it looks can be read from its pixels.
SPRITE_W, SPRITE_H, ANCHOR_X, ANCHOR_Y = 12, 8, 5, 7
HEAD_ROWS = 5
FRONT, BACK, SIDE, TURN_A, TURN_B, ATTACK, HURT, DEAD, BLANK = 1, 2, 3, 4, 5, 6, 7, 8, 0xFFFF
FLIP = 0x8000
POSES = {
    "walk_s": (0x08, (FRONT, SIDE, BACK, SIDE | FLIP)), "walk_n": (0x17, (BACK, SIDE | FLIP, FRONT, SIDE)),
    "walk_w": (0x28, (SIDE, BACK, SIDE | FLIP, FRONT)), "turn": (0x30, (TURN_A, TURN_B | FLIP, TURN_A | FLIP, TURN_B)),
    "attack": (0x40, (ATTACK, BACK, ATTACK | FLIP, FRONT)), "hurt": (0x41, (HURT, HURT, HURT | FLIP, HURT | FLIP)),
    "dead": (0x42, (DEAD, DEAD, DEAD, DEAD)), "idle": (0x43, (FRONT, SIDE, BACK, SIDE | FLIP)), "none": (0x44, (BLANK,) * 4),
}


def sprite_pixels():
    return [[10 * (y + 1) + x if y >= HEAD_ROWS or x < SPRITE_W // 3 else 0 for x in range(SPRITE_W)] for y in range(SPRITE_H)]


def run_stream(pixels):
    flat = [value for row in pixels for value in row]
    out, at = bytearray(), 0
    while at < len(flat):
        skip, run = flat[at] == 0, 0
        while at + run < len(flat) and run < 127 and (flat[at + run] == 0) == skip:
            run += 1
        out.append(run | (0x80 if skip else 0))
        if not skip:
            out += bytes(flat[at:at + run])
        at += run
    return bytes(out)


def sine_table():
    return [round(2048 * math.sin(2 * math.pi * i / 512)) for i in range(512)]


class Shot:
    """One creature drawn: the frame asked for, the blitter's arguments and the picture."""

    def __init__(self, frame, descriptor, clip, picture, sine):
        self.frame, self.word = frame, descriptor[11]
        self.x, self.y = (descriptor[1] - BACKBUFFER) % WIDTH, (descriptor[1] - BACKBUFFER) // WIDTH
        self.sw, self.sh, self.dw, self.dh = descriptor[6:10]
        self.mask = descriptor[12]
        self.stride, self.skip_x, self.skip_y = clip
        self.screen, self.sine = picture, sine
        self.rows = [picture[(self.y + row) * WIDTH + self.x:(self.y + row) * WIDTH + self.x + self.dw] for row in range(self.dh)]


class Original:
    def __init__(self):
        self.target = sk_emu.Stonekeep(sk_maps.game_exe(GAME), limits=emu_core.Limits(instructions=1_000_000, timeout_ms=5_000))
        self.machine = machine = self.target.machine
        machine.map("sprite-code", SPRITE_CODE, SPRITE_CODE_BYTES, "rwx")
        self.frames = []
        pixels = run_stream(sprite_pixels())
        self.sprite = self.target.allocate(0x14 + len(pixels))
        machine.write(self.sprite, struct.pack("<6H2I", 1, SPRITE_W, SPRITE_H, ANCHOR_X, ANCHOR_Y, 0x140, len(pixels) | 0x80000000, len(pixels)) + pixels)
        shading = (self.target.allocate(0x3100) + 255) & ~255
        machine.write(shading, bytes(range(256)) * 0x30)
        machine.write32(SHADING, shading)
        machine.write32(SURFACE, BACKBUFFER)
        for row in range(HEIGHT):
            machine.write16(ROW_OFFSETS + 2 * row, row * WIDTH)
        machine.write(SINE, struct.pack("<512h", *sine_table()))
        machine.write16(SINE_LOADED, 1)
        self.table = self.target.allocate(0x2000)
        self.word = self.target.allocate(4)
        machine.stub(TYPE_FILE, "type_file", lambda m: 0, "writes the name of the creature's sprite file; the loader below ignores it")
        machine.stub(LOCK_FRAME, "lock_frame", lambda m: 0, "asks the resource cache for the frame; its result is not used")
        machine.stub(LOAD_FRAME, "load_frame", self._load, "returns the address of frame bx of the sprite file")
        machine.stub(ALLOC, "engine_alloc", lambda m: SPRITE_CODE if m.reg("eax") == BLITTER_BYTES else SPRITE_CODE + FIXED_OFFSET,
                     "0x45EC22 returns a block of eax bytes from the CRT allocator")
        machine.stub(FREE, "engine_free", lambda m: 0, "hands the blitter's code buffer back")
        machine.stub(CELL_SCRIPT, "cell_script", lambda m: (m.write32(m.reg("ebx"), LOCK_FRAME), 0)[1],
                     "writes the cell's callback at ebx; a plain floor's does nothing")
        self._run(FIXED_ROUTINES)
        self.use_table(self.synthetic_table())

    def _load(self, machine):
        self.frames.append(machine.reg("ebx") & 0xFFFF)
        return self.sprite

    def _run(self, function, *arguments, **options):
        options.setdefault("trace", emu_core.Trace(calls=False))
        result = self.target.call(function, *arguments, **options)
        if not result.complete:
            raise AssertionError("0x%X: %s %s" % (function, result.status, result.detail))
        return result

    @staticmethod
    def synthetic_table():
        table = bytearray(struct.pack("<5H", 100, *(BLANK,) * 4) * 0x45)
        rows = dict(POSES.values())
        for first, last, pose in ((0x00, 0x0F, 0x08), (0x10, 0x1F, 0x17), (0x20, 0x2F, 0x28)):
            rows.update({at: rows.get(at, POSES["walk_s" if pose == 8 else "walk_n" if pose == 0x17 else "walk_w"][1]) for at in range(first, last + 1)})
        for pose, frames in rows.items():
            struct.pack_into("<5H", table, pose * 10, 100, *frames)
        return bytes(table)

    def use_table(self, data, creature=CREATURE):
        self.machine.write(self.table, data)
        self.machine.write32(TYPE_TABLES + TYPE_BYTES * creature, self.table)

    def stand(self, view, facing, pose=0, cell=NEAR_CELL, percent=100, clip=(0, WIDTH - 1), creature=CREATURE, sub=(0, 0)):
        m = self.machine
        m.write(ACTOR, bytes(ACTOR_BYTES))
        for offset, value in ((0, creature), (POSE, pose), (FACING, facing), (VISIBLE, 1), (SUB_X, sub[0]), (SUB_Y, sub[1])):
            m.write16(ACTOR + offset, value & 0xFFFF)
        m.write32(ACTOR + SCALE, percent)
        for address, value in ((PARTY_X, 10), (PARTY_Y, 10), (SCREEN_L, 0), (SCREEN_R, WIDTH - 1), (SCREEN_T, 0),
                               (SCREEN_B, HEIGHT - 1), (CLIPPING, 1)):
            m.write16(address, value)
        for address, value in ((VIEW_CELL, cell), (VIEW_STEP, STILL), (CLIP_LEFT, clip[0]), (CLIP_RIGHT, clip[1])):
            m.write32(address, value)
        m.write(CELLS_SEEN, bytes(110))
        m.write(CELLS_SEEN + 10 * cell, b"\1")
        self.look_from(view)

    def look_from(self, view, cells=2):
        """The party looks at the creature from `cells` away."""
        for offset, axis in ((CELL_X, 0), (CELL_Y, 1)):
            self.machine.write16(ACTOR + offset, 10 + cells * AHEAD[view][axis])
        self.machine.write16(PARTY_FACING, view)
        self.machine.write32(VIEW, view)

    def walk(self, side=0, forward=1):
        self._run(STEP, 0, side & 0xFFFFFFFF, forward & 0xFFFFFFFF, 0)

    def pose(self):
        self._run(WALK_POSE, 0)
        return self.machine.u16(ACTOR + POSE)

    def sub(self):
        return tuple(struct.unpack("<h", self.machine.read(ACTOR + offset, 2))[0] for offset in (SUB_X, SUB_Y))

    def select(self, creature, pose, view):
        """(frame, mirror word); no frame is 0xFFFF."""
        self.machine.write16(ACTOR, creature)
        self.machine.write16(ACTOR + POSE, pose)
        result = self._run(SELECT_FRAME, ACTOR, 0, view, self.word)
        return result.registers["eax"] & 0xFFFF, self.machine.u16(self.word)

    def draw(self):
        machine = self.machine
        self.frames = []
        machine.write(BACKBUFFER, bytes(WIDTH * HEIGHT))
        reads = emu_core.Trace(calls=False, reads=((SINE, SINE + 0x400),))
        stopped = self._run(DRAW_CREATURE, 0, 0, 0, stops=(BLIT,), trace=reads)
        if stopped.status != "stopped":
            return None
        frame = self.frames[-1]
        descriptor = struct.unpack("<14I", machine.read(stopped.registers["eax"], 56))
        sine = {address: value & 0xFFFF for _pc, _kind, address, _size, value in stopped.accesses}
        machine.undo(stopped)
        self._run(DRAW_CREATURE, 0, 0, 0)
        return Shot(frame, descriptor, tuple(machine.u32(at) for at in (STRIDE, SKIP_X, SKIP_Y)), bytes(machine.read(BACKBUFFER, WIDTH * HEIGHT)), sine)


_ORIGINAL = []


def original():
    if not _ORIGINAL:
        _ORIGINAL.append(Original())
    return _ORIGINAL[0]


def compose(shot, mirrored):
    """The picture as the Enhanced renderer's reference composition makes it from the same arguments."""
    def index(at, source, shown):
        return min((at * ((source << 16) // shown + 1)) >> 16, source - 1)

    pixels, screen = sprite_pixels(), bytearray(WIDTH * HEIGHT)
    for y in range(shot.dh):
        row = pixels[shot.skip_y + index(y, shot.sh, shot.dh)]
        for x in range(shot.dw):
            if not mirrored:
                column = index(x, shot.sw, shot.dw)
            elif shot.dw < shot.sw:
                column = index(shot.dw - 1 - x, shot.sw, shot.dw)
            else:
                column = shot.sw - 1 - index(x, shot.sw, shot.dw)
            value = row[shot.skip_x + column]
            if value:
                screen[(shot.y + y) * WIDTH + shot.x + x] = value
    return bytes(screen)


def look(shot):
    """Where the head is over the foot: L, R, or - when the picture is cut too short to tell."""
    if shot.sw != SPRITE_W:
        return "-"
    head = [x for row in shot.rows[:max(1, shot.dh // 2)] for x, value in enumerate(row) if value]
    return "L" if sum(head) / len(head) < (shot.dw - 1) / 2 else "R"


class Row:
    def __init__(self, name, inputs, shot):
        self.name, self.inputs, self.shot = name, inputs, shot

    def line(self):
        s = self.shot
        numbers = [s.frame, s.word, s.x, s.y, s.sw, s.sh, s.dw, s.dh, s.stride, s.skip_x, s.skip_y, s.mask]
        return "case %s %s %s %s %s" % (self.name, " ".join("%d" % value for value in self.inputs), " ".join("%x" % value for value in numbers),
                                        look(s), "".join(row.hex() for row in s.rows))


def scenarios():
    """Every row of the table, drawn by the original."""
    game, rows = original(), []
    game.use_table(game.synthetic_table())

    def shoot(name, view, facing, pose, cell=NEAR_CELL, percent=100, clip=(0, WIDTH - 1), sub=(0, 0)):
        game.stand(view, facing, pose, cell, percent, clip, sub=sub)
        shot = game.draw()
        if shot:
            rows.append(Row(name, (view, facing, pose, cell, percent, clip[0], clip[1], sub[0] & 0xFFFF, sub[1] & 0xFFFF), shot))

    for forward, kind in ((1, "walk"), (-1, "retreat")):
        for facing in range(4):
            for view in range(4):
                game.stand(view, facing)
                for step in range(2):
                    game.walk(forward=2 * forward)
                    pose, sub = game.pose(), game.sub()
                    shoot("%s_f%d_v%d_%d" % (kind, facing, view, step), view, facing, pose, sub=sub)
                    game.stand(view, facing, pose, sub=sub)
    for name in ("turn", "attack", "hurt", "dead", "idle"):
        for view in range(4):
            shoot("%s_v%d" % (name, view), view, WEST, POSES[name][0])
    side = POSES["walk_w"][0]
    for view in (NORTH, SOUTH):
        for cell in (1, 2, 3, 5, 8):
            for percent in (60, 130, 400):
                shoot("near_v%d_c%d_p%d" % (view, cell, percent), view, WEST, side, cell, percent)
        for number, clip in enumerate(((160, 319), (0, 158), (157, 163))):
            for percent in (60, 100, 300):
                shoot("door_v%d_%d_p%d" % (view, number, percent), view, WEST, side, percent=percent, clip=clip)
    return rows


def table_text():
    rows = scenarios()
    sine = {}
    for row in rows:
        sine.update(row.shot.sine)
    lines = ["# Generated from the original SK.EXE by tests/test_npc_animation.py --write-cases; never edit by hand. The creature is made up.",
             "# case NAME VIEW FACING POSE CELL PERCENT CLIP_L CLIP_R SUB_X SUB_Y | FRAME MIRROR X Y SW SH DW DH STRIDE SKIP_X SKIP_Y MASK | LOOK PICTURE",
             "sprite %d %d %d %d %s" % (SPRITE_W, SPRITE_H, ANCHOR_X, ANCHOR_Y, run_stream(sprite_pixels()).hex()),
             "frames %s" % original().synthetic_table().hex()]
    lines += ["sine %x %x" % item for item in sorted(sine.items())]
    return "\n".join(lines + [row.line() for row in rows]) + "\n"


_ROWS = []


def drawn():
    if not _ROWS:
        _ROWS.extend(scenarios())
    return _ROWS


def real_tables():
    """{creature type: (sprite file, frame table)} of the prepared edition."""
    target, found = sk_emu.Stonekeep(sk_maps.game_exe(GAME)), {}
    buffer = target.allocate(32)
    for creature in range(50):
        result = target.call(TYPE_FILE, buffer, creature)
        name = target.string(buffer).split(".")[0] if result.complete else ""
        try:
            found[creature] = (name, sk_maps.read_resource(GAME, 24, name + ".DAT"))
        except KeyError:
            continue
    return found


@unittest.skipUnless(HAS_EXE, "ESSENTIAL: no original SK.EXE in game/prepared")
class DrawnCreatureTests(unittest.TestCase):
    """The made-up creature through the original's whole drawing path."""

    def test_the_mirror_reaches_the_blitter_as_a_word_without_bit_0(self):
        words = {row.shot.word for row in drawn()}
        self.assertEqual(words, {0, MIRRORED})

    def test_the_blitter_mirrors_for_any_word_but_zero(self):
        self.assertGreater(sum(row.shot.word == MIRRORED for row in drawn()), 40)
        for row in drawn():
            self.assertEqual(compose(row.shot, row.shot.word != 0), row.shot.screen, row.name)

    def test_bit_0_alone_gives_the_backwards_walk_of_the_report(self):
        for row in drawn():
            if row.shot.word and row.name.startswith("walk"):
                self.assertNotEqual(compose(row.shot, row.shot.word & 1), row.shot.screen, row.name)

    def steps(self, kind):
        rows = {row.name: row.shot for row in drawn()}
        for facing in range(4):
            for view in range(4):
                first, second = (rows["%s_f%d_v%d_%d" % (kind, facing, view, step)] for step in range(2))
                yield (facing - view) & 3, first, second

    def test_a_creature_looks_where_it_walks_from_every_side(self):
        seen = set()
        for relative, first, second in self.steps("walk"):
            for shot in (first, second):
                self.assertEqual(shot.frame, {AWAY: BACK, LEFT: SIDE, TOWARD: FRONT, RIGHT: SIDE}[relative])
            moved = second.x - first.x
            if relative in (LEFT, RIGHT):
                self.assertEqual((moved > 0, look(first), look(second)), (relative == RIGHT,) + ("R" if relative == RIGHT else "L",) * 2)
                self.assertNotEqual(moved, 0)
            seen.add(relative)
        self.assertEqual(seen, {AWAY, LEFT, TOWARD, RIGHT})

    def test_a_retreat_keeps_facing_what_it_backs_away_from(self):
        for relative, first, second in self.steps("retreat"):
            if relative in (LEFT, RIGHT):
                moved = second.x - first.x
                self.assertEqual((moved > 0, look(second)), (relative == LEFT, "L" if relative == LEFT else "R"))

    def test_a_turning_camera_shows_each_side_of_a_walking_creature_once(self):
        game = original()
        game.use_table(game.synthetic_table())
        for facing in range(4):
            game.stand(NORTH, facing)
            game.walk()
            shots = []
            for view in range(4):
                game.look_from(view)
                shots.append(game.select(CREATURE, game.pose(), view))
            self.assertEqual(sorted(shots), sorted([(BACK, 0), (FRONT, 0), (SIDE, 0), (SIDE, FLIP)]))
            self.assertEqual(shots[facing], (BACK, 0))

    def test_a_pose_without_a_frame_is_not_drawn(self):
        game = original()
        game.use_table(game.synthetic_table())
        game.stand(NORTH, WEST, POSES["none"][0])
        self.assertIsNone(game.draw())

    def test_the_committed_table_is_what_the_original_draws(self):
        with open(CASES, encoding="utf-8") as handle:
            self.assertEqual(handle.read(), table_text(), "regenerate with: python -B tests/test_npc_animation.py --write-cases")


@unittest.skipUnless(HAS_EXE, "ESSENTIAL: no original SK.EXE in game/prepared")
class RealCreatureTests(unittest.TestCase):
    """The frame tables the game ships, through its own pose and frame routines."""

    SAME_TURN_POSES = {8: "SHARGA", 10: "GUARD", 16: "SHARGA", 44: "ICESHARG"}
    WALKERS = {2: "ANT", 6: "ZOMBIE", 8: "SHARGA", 10: "GUARD", 11: "LANDSNAK", 13: "CHNDWARF", 23: "SHAMAN", 28: "TROLL", 30: "KING",
               37: "FAEGIRL", 39: "FAEMALE", 44: "ICESHARG"}

    @classmethod
    def setUpClass(cls):
        cls.game = original()
        cls.tables = real_tables()

    @classmethod
    def tearDownClass(cls):
        cls.game.use_table(cls.game.synthetic_table())

    def walking(self, creature, steps, cells=2):
        """{(facing, view): (frame, mirror word)} with the creature `steps` sub-steps past the centre of its cell."""
        found = {}
        for facing in range(4):
            self.game.stand(NORTH, facing, creature=creature)
            if steps:
                self.game.walk(forward=steps)
            for view in range(4):
                self.game.look_from(view, cells)
                found[facing, view] = self.game.select(creature, self.game.pose(), view)
        return found

    def test_walkers_show_the_same_side_whatever_the_compass(self):
        for creature, name in self.WALKERS.items():
            self.assertEqual(self.tables[creature][0], name)
            self.game.use_table(self.tables[creature][1], creature)
            sides = {}
            for (facing, view), shown in self.walking(creature, 2).items():
                sides.setdefault((facing - view) & 3, set()).add(shown)
            self.assertEqual((len(sides[LEFT]), len(sides[RIGHT])), (1, 1), (name, sides))
            left, right = min(sides[LEFT]), min(sides[RIGHT])
            self.assertEqual((left[1], right), (0, (left[0], FLIP)), name)
            away, toward = ({frame for frame, _word in sides[side]} for side in (AWAY, TOWARD))
            self.assertFalse(away & toward or left[0] in away | toward, (name, sides))

    def test_an_ant_at_the_centre_of_a_cell_uses_its_own_pictures_for_both_sides(self):
        self.game.use_table(self.tables[2][1], 2)
        shown = self.walking(2, 0, cells=1)
        self.assertEqual([shown[facing, NORTH] for facing in range(4)], [(0x84, 0), (0x81, 0), (0x8A, 0), (0x87, 0)])

    def test_no_creature_is_mirrored_to_walk_left(self):
        self.assertGreaterEqual(len(self.tables), 45)
        for creature, (name, table) in self.tables.items():
            self.game.use_table(table, creature)
            for (facing, view), (frame, word) in self.walking(creature, 2).items():
                relative = (facing - view) & 3
                self.assertIn(word, (0, FLIP), name)
                if relative == LEFT:
                    self.assertEqual(word, 0, (name, frame))

    def test_both_turns_show_the_same_side_whatever_the_compass(self):
        for creature, name in self.SAME_TURN_POSES.items():
            self.assertEqual(self.tables[creature][0], name)
            self.game.use_table(self.tables[creature][1], creature)
            for address in (TURN_LEFT, TURN_RIGHT):
                for half in range(2):
                    sides = {}
                    for facing in range(4):
                        pose = self.game.machine.u16(address + 2 * facing) + half
                        for view in range(4):
                            sides.setdefault((facing - view) & 3, set()).add(self.game.select(creature, pose, view))
                    self.assertTrue(all(len(shown) == 1 for shown in sides.values()), (name, hex(address), half, sides))

    def test_the_walk_advances_one_frame_a_step_in_order(self):
        for creature in (2, 8):
            self.game.use_table(self.tables[creature][1], creature)
            for facing, view in ((WEST, NORTH), (EAST, NORTH)):
                self.game.stand(view, facing, creature=creature)
                frames = []
                for _ in range(3):
                    self.game.walk()
                    frames.append(self.game.select(creature, self.game.pose(), view)[0])
                self.assertEqual(frames, list(range(frames[0], frames[0] + 3)), (creature, facing))


if __name__ == "__main__":
    if "--write-cases" in sys.argv:
        sys.argv.remove("--write-cases")
        if not HAS_EXE:
            sys.exit("the original SK.EXE was not found")
        with open(CASES, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(table_text())
        print("wrote", CASES)
    else:
        unittest.main()
