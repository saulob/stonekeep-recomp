"""The gates, passages and warps of src/runtime/gates.c, proven from the game's own data and routines (headless, Unicorn only):
 - original routine executed: the forward step reads only the wall bit of the cell it leaves; each pushed wall is walked
   through from both sides and set again behind the party; the key lock on level02, the struck walls on level12 and every
   warp on level13a-c do what the tables say, and nothing without their item;
 - static data: the regions the objectives' places are in, joined only by those actions;
 - static inference: the tables in src/runtime/gates.c carry exactly what was executed.
Skipped without the installed game, a scene capture (STONEKEEP_SCENE_CAPTURES) or the research environment."""
import os
import re
import struct
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, os.pardir)
sys.path[:0] = [HERE, os.path.join(ROOT, "tools"), os.path.join(ROOT, "tools", "unicorn")]

try:
    import sk_gates
    import sk_maps
except ImportError as error:
    raise unittest.SkipTest("use the research environment (tools/setup.ps1 -Research): %s" % error)

GAME = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
EXE = sk_maps.game_exe(GAME)
START, RUNECASTER, CARRIER = (2, 7), (11, 14), (21, 5)
KEY_TYPE, OTHER_KEY = 158, 159
PUSH_EDGES = ((10, 4), (10, 11), (22, 13))
SOURCE = os.path.join(ROOT, "src", "runtime", "gates.c")


def capture():
    folders = [d for d in sk_maps.capture_folders(os.environ.get("STONEKEEP_SCENE_CAPTURES"))
               if os.path.isfile(os.path.join(d, "memory.bin"))]
    return folders[0] if folders else None


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
class RunecasterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.snapshot = capture()
        if not cls.snapshot:
            raise unittest.SkipTest("no scene capture (STONEKEEP_SCENE_CAPTURES)")
        cls.floor = sk_gates.floor_of(cls.snapshot, 2, EXE, GAME)
        cls.maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 2))

    def regions(self):
        return sk_gates.components(self.floor)

    def test_the_three_regions_are_apart_on_the_initial_grid(self):
        r = self.regions()
        self.assertEqual(3, len({r[START], r[RUNECASTER], r[CARRIER]}), "party, runecaster and key carrier are separate")

    def test_the_key_lock_opens_the_runecaster_for_item_158_only(self):
        right = sk_gates.use_key(self.floor, 6, 19, 2, KEY_TYPE, (4, 19, 3))
        wrong = sk_gates.use_key(self.floor, 6, 19, 2, OTHER_KEY, (4, 19, 3))
        self.assertEqual(sk_gates.EXECUTED, right["how"])
        self.assertEqual((right["before"][0] & ~0x01, right["before"][1] & ~0x02), right["after"], "only the two wall bits")
        self.assertTrue(right["before"][0] & 0x01 and right["before"][1] & 0x02, "both bits were set")
        self.assertEqual(wrong["before"], wrong["after"], "another key leaves the wall shut")

    def test_the_opened_wall_joins_the_party_to_the_runecaster(self):
        machine = self.floor.target.machine
        a, b = self.floor.cell(4, 19) + 2, self.floor.cell(5, 19) + 2
        saved = machine.read(a, 1), machine.read(b, 1)
        try:
            machine.write(a, bytes([saved[0][0] & ~0x01]))
            machine.write(b, bytes([saved[1][0] & ~0x02]))
            r = self.regions()
            self.assertEqual(r[START], r[RUNECASTER])
            self.assertNotEqual(r[START], r[CARRIER], "the key is still behind the pushed wall")
        finally:
            machine.write(a, saved[0])
            machine.write(b, saved[1])

    def test_the_step_reads_only_the_side_it_leaves(self):
        machine = self.floor.target.machine
        for x, y in PUSH_EDGES:
            a, b = self.floor.cell(x, y) + 2, self.floor.cell(x, y + 1) + 2
            saved = machine.read(a, 1), machine.read(b, 1)
            try:
                machine.write(a, bytes([saved[0][0] & ~0x04]))
                self.assertTrue(sk_gates.step_allowed(self.floor, x, y, 2), (x, y, "south, own side open"))
                self.assertFalse(sk_gates.step_allowed(self.floor, x, y + 1, 0), (x, y + 1, "north, own side walled"))
                machine.write(a, saved[0])
                machine.write(b, bytes([saved[1][0] & ~0x08]))
                self.assertFalse(sk_gates.step_allowed(self.floor, x, y, 2), (x, y, "south, own side walled"))
                self.assertTrue(sk_gates.step_allowed(self.floor, x, y + 1, 0), (x, y + 1, "north, own side open"))
            finally:
                machine.write(a, saved[0])
                machine.write(b, saved[1])

    def test_each_pushed_wall_is_walked_through_and_set_again(self):
        for x, y in PUSH_EDGES:
            for sx, sy, d in ((x, y, 2), (x, y + 1, 0)):
                crossed, before, after = sk_gates.passage(self.floor, sx, sy, d)
                self.assertTrue(crossed, (sx, sy, d))
                self.assertEqual(before, after, "the wall stands again behind the party")

    def test_the_passage_table_is_what_was_executed(self):
        with open(SOURCE, encoding="utf-8") as stream:
            text = stream.read()
        start = text.index("k_passages[] = {")
        table = text[start:text.index("};", start)]
        rows = {(int(lv), int(x), int(y), "NWSE".index(d))
                for lv, x, y, d in re.findall(r"\{ (\d+), (\d+), (\d+), ([NWSE]) \}", table)}
        expected = {(2, sx, sy, d) for x, y in PUSH_EDGES for sx, sy, d in ((x, y, 2), (x, y + 1, 0))}
        self.assertEqual(expected, {r for r in rows if r[0] == 2})
        self.assertEqual({(3, 24, 20, 3), (3, 25, 20, 1), (3, 27, 29, 2), (3, 27, 30, 0)}, {r for r in rows if r[0] == 3})
        self.assertEqual({2, 3, 13, 17}, {r[0] for r in rows}, "only floors whose level handler was read")

    def test_the_pushed_walls_join_the_party_to_the_carrier(self):
        machine = self.floor.target.machine
        patches = []
        for x, y in PUSH_EDGES[:1]:
            for cx, cy, bit in ((x, y, 0x04), (x, y + 1, 0x08)):
                address = self.floor.cell(cx, cy) + 2
                patches.append((address, machine.read(address, 1)))
                machine.write(address, bytes([patches[-1][1][0] & ~bit]))
        try:
            r = self.regions()
            self.assertEqual(r[START], r[CARRIER])
        finally:
            for address, data in patches:
                machine.write(address, data)

    def test_the_key_is_carried_by_the_creature_starting_at_21_5(self):
        carriers = [m for m in self.maze["monsters"] if any(c[0] == KEY_TYPE for c in m["carried"])]
        self.assertEqual([(CARRIER[1], CARRIER[0])], [(m["record"][1], m["record"][2]) for m in carriers])

    def test_the_gate_table_carries_what_was_proven(self):
        with open(SOURCE, encoding="utf-8") as stream:
            text = stream.read()
        gates = re.findall(r"\{ 2, GT_ACTION_(\w+), (\d+), (\d+), (\w), \{ (\d+), (-?\d+) \}, \{ (\d+), (-?\d+) \}, "
                           r"\{ (\w), (-?\w+) \}, (\w+) \}", text)
        self.assertEqual([("USE_KEY", "4", "19", "E", "6", "-1", "19", "-1", "S", "-1", "KEY_KY07")], gates)
        self.assertIn("{ 2, 21, 5, KEY_KY07, GT_SOURCE_CARRIER }", text)


SPEAK, FIELD5 = 0x431B44, sk_gates.FIELD5


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
class SewersTests(unittest.TestCase):
    """level03: the statue's carrier at (23, 21) is reached from the arrival at (28, 22) only through the pushed wall between
    (24, 20) (code 162) and (25, 20) (code 56)."""
    STATUE_ARRIVAL, STATUE = (28, 22), (23, 21)

    @classmethod
    def setUpClass(cls):
        snapshot = capture()
        if not snapshot:
            raise unittest.SkipTest("no scene capture (STONEKEEP_SCENE_CAPTURES)")
        cls.floor = sk_gates.floor_of(snapshot, 3, EXE, GAME)

    def test_the_pushed_walls_are_walked_through_both_ways(self):
        for x, y, d in ((25, 20, 1), (24, 20, 3), (27, 29, 2), (27, 30, 0)):
            crossed, before, after = sk_gates.passage(self.floor, x, y, d)
            self.assertTrue(crossed, (x, y, d))
            self.assertEqual(before, after, (x, y, d))

    def test_code_162_speaks_once_then_is_a_pushed_wall(self):
        machine, target = self.floor.target.machine, self.floor.target
        spoken = []
        machine.stub(SPEAK, "speak", lambda m: spoken.append(target.string(m.reg("eax"))),
                     "starts the voice line named by the string in eax (0x42C611 passes one the same way)", pop=0)
        try:
            for said, expected in ((0, ["3-26-1"]), (1, [])):
                del spoken[:]
                self.assertEqual(said, self.field5(said), "set up")
                sk_gates._stand(self.floor, 24, 20, 3)
                result = target.call(self.floor.callback(162), sk_gates.PHASE_ENTER)
                self.assertEqual("returned", result.status, result.detail)
                self.assertEqual(expected, spoken)
                self.assertEqual(1, self.field5(), "the line is marked as said")
                machine.undo(result)
        finally:
            del machine.stubs[SPEAK]
            self.field5(0)

    def field5(self, value=None):
        machine, address = self.floor.target.machine, self.floor.cell(24, 20) + FIELD5
        if value is not None:
            machine.write16(address, value)
        return machine.u16(address)

    def test_the_statue_is_reached_from_the_arrival_through_it(self):
        import objective_regions
        cells = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 3)))
        beside = {(22, 21), (24, 21), (23, 20), (23, 22)}
        self.assertFalse(beside & objective_regions.reach(cells, 3, self.STATUE_ARRIVAL), "not on foot without the passage")
        walked = objective_regions.reach(cells, 3, self.STATUE_ARRIVAL, objective_regions.passages())
        self.assertTrue(beside & walked, "the passage joins them")


HAM3, SWD2 = 71, 82
ICE, HAMMER = (21, 27, 1), (24, 16, 0)


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
class IceTests(unittest.TestCase):
    """level12: Helion's Orb's carrier at (31, 3) is behind the wall north of (24, 16), which opens to a strike with HAM3; the
    hammer is in the chest at (20, 27), behind the ice wall west of (21, 27), which opens once 5 points of damage are dealt."""

    @classmethod
    def setUpClass(cls):
        snapshot = capture()
        if not snapshot:
            raise unittest.SkipTest("no scene capture (STONEKEEP_SCENE_CAPTURES)")
        cls.floor = sk_gates.floor_of(snapshot, 12, EXE, GAME)

    def opened(self, before, direction):
        return before[0] & ~sk_maps.WALL_BIT[direction], before[1] & ~sk_maps.WALL_BIT[(direction + 2) & 3]

    def test_the_ice_wall_opens_once_its_hit_points_are_spent(self):
        x, y, d = ICE
        hit = sk_gates.strike(self.floor, x, y, d, SWD2, 2, hit_points=5)
        self.assertEqual((hit["before"], 3), (hit["after"], hit["hit_points"]), "2 of 5 points: still standing")
        for damage in (5, 7):
            hit = sk_gates.strike(self.floor, x, y, d, SWD2, damage, hit_points=5)
            self.assertEqual(self.opened(hit["before"], d), hit["after"], damage)
        hit = sk_gates.strike(self.floor, x, y, 0, SWD2, 7, hit_points=5)
        self.assertEqual(hit["before"], hit["after"], "facing another side")

    def test_the_wall_to_the_orb_opens_for_the_hammer_only(self):
        x, y, d = HAMMER
        hit = sk_gates.strike(self.floor, x, y, d, HAM3, 1)
        self.assertEqual(self.opened(hit["before"], d), hit["after"])
        for weapon, facing in ((SWD2, d), (0, d), (HAM3, 1), (HAM3, 3)):
            hit = sk_gates.strike(self.floor, x, y, facing, weapon, 1)
            self.assertEqual(hit["before"], hit["after"], (weapon, facing))

    def test_the_hammer_is_in_the_chest_behind_the_ice(self):
        items = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 12))
        import objectives_retail
        self.assertIn(HAM3, objectives_retail.placed(items).get((20, 27, "CHEST"), set()))

    def test_the_orb_is_reached_once_both_walls_open(self):
        import objective_regions
        cells = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 12)))
        import objectives_retail
        beside = set(objectives_retail.beside(cells, 31, 3))
        chest = set(objectives_retail.beside(cells, 20, 27))
        start = (17, 11)
        self.assertFalse(beside & objective_regions.reach(cells, 12, start), "not on foot")
        ice = objective_regions.both_sides([(12,) + ICE])
        walked = objective_regions.reach(cells, 12, start, opened=ice)
        self.assertFalse(beside & walked, "the ice alone does not")
        self.assertIn((21, 27), walked, "the ice wall is reached on foot")
        hammer = objective_regions.both_sides([(12,) + HAMMER])
        self.assertIn((24, 16), objective_regions.reach(cells, 12, start), "so is the wall to the orb")
        self.assertTrue(beside & objective_regions.reach(cells, 12, start, opened=ice | hammer))
        self.assertFalse(chest, "the chest has no open side before the ice breaks")

    def test_the_gate_table_carries_what_was_executed(self):
        import objective_regions
        rows = {g for g in objective_regions.gates() if g[0] == 12}
        self.assertEqual({(12,) + ICE + ("STRIKE", "0"), (12,) + HAMMER + ("STRIKE", "HAM3"),
                          (12, 31, 11, 2, "DEFEAT_ICE_QUEEN", "0")}, rows)
        with open(SOURCE, encoding="utf-8") as stream:
            text = stream.read()
        self.assertIn("{ 12, 20, 27, HAM3, GT_SOURCE_CHEST }", text)
        self.assertIn("HAM3 = %d" % HAM3, text)


# The research environment: build/research-venv, or the one STONEKEEP_RESEARCH_PYTHON belongs to.
RESEARCH = os.environ.get("STONEKEEP_RESEARCH_PYTHON")
RESEARCH = os.path.dirname(os.path.dirname(RESEARCH)) if RESEARCH else os.path.join(ROOT, "build", "research-venv")


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
@unittest.skipUnless(os.path.normcase(os.path.realpath(sys.prefix)) == os.path.normcase(os.path.realpath(RESEARCH)),
                     "requires the research environment (build/research-venv)")
class CampaignFixture(unittest.TestCase):
    def floor(self, level):
        return sk_gates.floor_of(None, level, EXE, GAME, geometry_only=True)

    def event(self, floor, x, y, direction, phase, stop):
        sk_gates._stand(floor, x, y, direction)
        result = floor.target.call(floor.callback(floor.cells[y][x]["code"]), phase, stops=(stop,))
        self.assertEqual(("stopped", stop), (result.status, result.stop), result.detail)
        return result

    def transition(self, floor, x, y, direction, phase, stop, arrival):
        result = self.event(floor, x, y, direction, phase, stop)
        machine = floor.target.machine
        regs = result.registers
        self.assertEqual(arrival, (machine.u16(regs["esp"] + 4), regs["edx"], regs["eax"], regs["ebx"]))
        machine.undo(result)

    def script(self, floor, name, creature, state, group=11):
        target = floor.target
        m = target.machine
        data = sk_maps.read_resource(GAME, group, name)
        script, definition, variables = target.allocate(len(data)), target.allocate(0x52), target.allocate(0x140)
        m.write(script, data)
        m.write16(definition + 0x29, len(data))
        actor = 0x6771F8
        m.write16(actor, creature)
        m.write16(actor + 2, state)
        for address, value in ((0x69A164, actor), (0x69A16C, variables), (0x650D20, script), (0x650D24, definition)):
            m.write32(address, value)
        for address, value in ((0x69C556, 8), (0x69C554, 0xFFFF), (0x69C546, 0)):
            m.write16(address, value)
        return actor, script

    def join_from_script(self, floor, script, entry, member, kind):
        target, m = floor.target, floor.target.machine
        for address in (0x46CCA1, 0x46CD08, 0x4663C0):
            m.stub(address, "script_support", lambda _: 0, "shared script state or actor art")
        m.write32(0x650D1C, script + entry)
        result = target.call(0x47D570, stops=(0x46C3DB,))
        self.assertEqual(("stopped", kind), (result.status, m.u16(0x69A1E0 + member * 0x4CF)), result.detail)


class EarlyCampaignTests(CampaignFixture):
    def test_afri_approach_uses_the_original_initial_locks_and_keys(self):
        floor = self.floor(1)
        target, m = floor.target, floor.target.machine
        m.stub(0x44DAA9, "clear_objects", lambda _: 0, "empty fixture")
        m.stub(0x44D2F1, "saved_floor", lambda _: 0, "first visit")
        init = target.call(0x44DD09, stops=(0x44E594,))
        self.assertEqual(("stopped", 0x44E594), (init.status, init.stop), init.detail)
        self.assertEqual([0, 0, 0], [floor.ask(14, 6, 2, lock)[0] for lock in (-1, 0, 1)])
        for x, y, direction, key in ((11, 6, 2, 154), (14, 10, 2, 155), (14, 16, 0, 155)):
            door = floor.cell(x, y) + 9
            self.assertEqual(0xFFFF, m.u16(door))
            self.assertEqual(0, floor.ask(x, y, direction, -1)[0])
            for item, expected in ((153, 0xFFFF), (key, 1)):
                sk_gates.carry(floor, (item,))
                self.event(floor, x, y, direction, 0x13, 0x45A37D)
                self.assertEqual(expected, m.u16(door))
            self.assertEqual(1, floor.ask(x, y, direction, m.u16(door))[0])

    def test_every_ruins_key_is_reachable_from_the_arrivals(self):
        import objective_regions
        import objectives_retail

        floor = self.floor(1)
        target, m = floor.target, floor.target.machine
        m.stub(0x44DAA9, "clear_objects", lambda _: 0, "empty fixture")
        m.stub(0x44D2F1, "saved_floor", lambda _: 0, "first visit")
        init = target.call(0x44DD09, stops=(0x44E594,))
        self.assertEqual(("stopped", 0x44E594), (init.status, init.stop), init.detail)
        keys = {98: 154, 99: 154, 100: 155, 101: 155, 102: 155, 103: 155, 104: 155}
        shut = {}
        for y, row in enumerate(floor.cells):
            for x, cell in enumerate(row):
                for d in range(4):
                    if cell["walls"] & sk_maps.WALL_BIT[d] and cell["walls"] & sk_maps.MARK_BIT[d]:
                        lock = struct.unpack("<h", m.read(floor.cell(x, y) + 9, 2))[0]
                        if not floor.ask(x, y, d, lock)[0]:
                            generic = m.u16(floor.cell(x, y) + 11) if cell["code"] == 2 else None
                            shut[(x, y, d)] = keys.get(cell["code"], generic)

        def reach(start, held):
            cells = [[dict(cell) for cell in row] for row in floor.cells]
            for (x, y, d), key in shut.items():
                if key not in held:
                    cells[y][x]["walls"] &= ~sk_maps.MARK_BIT[d]
            return objective_regions.reach(cells, 1, start)

        def beside(seen, x, y):
            return any(c in seen for c in objectives_retail.beside(floor.cells, x, y))

        for arrival in ((3, 3), (25, 3), (3, 22), (25, 22), (24, 7)):
            with self.subTest(arrival=arrival):
                bare, brass, bronze = reach(arrival, ()), reach(arrival, (154,)), reach(arrival, (154, 155))
                self.assertTrue(beside(bare, 26, 13) or beside(bare, 5, 18), "a brass key carrier needs no key")
                self.assertNotIn((23, 10), bare)
                self.assertIn((23, 10), brass, "the brass key opens the way to the kitchen sacks")
                self.assertFalse(beside(brass, 14, 13))
                self.assertTrue(beside(bronze, 14, 13), "the ants' bronze key opens the way to the orb")
                self.assertNotIn((5, 10), brass, "the other stairway down lies behind the bronze doors")
                self.assertNotIn((22, 8), bronze, "the key's cell is never walked: only an ant fetches it")

    def test_kitchen_ant_recovers_and_drops_the_bronze_key(self):
        floor = self.floor(1)
        target, m = floor.target, floor.target.machine
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 1))
        sacks = [obj for obj in maze["objects"] if (obj["x"], obj["y"], obj["type"]) == (24, 10, 4)]
        self.assertEqual(2, len(sacks))
        self.assertTrue(all(any(creature["type"] == 2 for creature in sack["creatures"]) for sack in sacks))
        actor, script = self.script(floor, "ANT.S01", 2, 1, group=1)
        ground = floor.cell(22, 9) + 13
        for address, value in ((floor.cell(22, 8) + 13, 5), (ground, -100), (actor + 0x36, -100),
                               (actor + 0x10, 9), (actor + 0x12, 22), (0x69C57E, 22), (0x69C580, 8)):
            m.write16(address, value)
        record = sk_gates.ITEMS + 5 * sk_gates.ITEM_SIZE
        for offset, value in ((0, 155), (6, 8), (8, 22), (0x16, -100), (0x18, -100)):
            m.write16(record + offset, value)
        m.write32(0x650D1C, script + 4228)
        fetched = target.call(0x47D570, stops=(0x47F1D1,))
        self.assertEqual(("stopped", 5, 0xFFFF, 0xFFFF),
                         (fetched.status, m.u16(actor + 0x36), m.u16(record + 6), m.u16(record + 8)), fetched.detail)
        m.write32(0x650D1C, script + 4635)
        dropped = target.call(0x47D570)
        self.assertEqual(("returned", 5, 0xFF9C, 155),
                         (dropped.status, m.u16(ground), m.u16(actor + 0x36), m.u16(record)), dropped.detail)

    def test_early_carriers_drop_campaign_items(self):
        for level, x, y, kind, item in ((1, 14, 13, 8, 183), (8, 27, 27, 23, 133)):
            maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, level))
            matching = [actor for actor in maze["monsters"] if actor["record"][:3] == [kind, y, x]]
            self.assertTrue(any(item in [i[0] for i in a["carried"]] for a in matching))
            floor = self.floor(level)
            target, m = floor.target, floor.target.machine
            actor, record = 0x6771F8, sk_gates.ITEMS + 5 * sk_gates.ITEM_SIZE
            for offset, value in ((0, kind), (0x10, y), (0x12, x), (0x36, 5)):
                m.write16(actor + offset, value)
            for offset, value in ((0, item), (0x16, -100), (0x18, -100)):
                m.write16(record + offset, value)
            m.write16(floor.cell(x, y) + 13, -100)
            drop = target.call(0x482220, 0)
            self.assertEqual(("returned", 0xFF9C, 5, x, y), (drop.status, m.u16(actor + 0x36),
                             m.u16(floor.cell(x, y) + 13), m.u16(record + 8), m.u16(record + 6)), drop.detail)
            sk_gates.carry(floor, ())
            m.stub(0x46E030, "draw_item", lambda _: 0, "inventory presentation")
            removed = target.call(0x46D540, 5, y, x)
            taken = target.call(0x42DC7A, 5)
            self.assertEqual(("returned", "returned", 5, item),
                             (removed.status, taken.status, m.u16(sk_gates.HAND), m.u16(record)), taken.detail)

    def test_native_container_links_keep_the_original_item(self):
        floor = self.floor(4)
        target, m = floor.target, floor.target.machine
        chest = 9
        record = 0x695210 + chest * 0x30
        m.write16(record + 0x22, -100)
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 4))
        contents = next(o["contents"] for o in maze["objects"] if (o["x"], o["y"]) == (18, 28) and o["type"] == 27)
        self.assertEqual({163, 179}, {i[0] for i in contents} & {163, 179})
        for index, kind in ((6, 179), (7, 163)):
            m.write16(sk_gates.ITEMS + index * sk_gates.ITEM_SIZE, kind)
            self.assertEqual("returned", target.call(0x4010B0, index, chest).status)
        self.assertEqual(7, m.u16(record + 0x22))
        self.assertEqual(6, m.u16(sk_gates.ITEMS + 7 * sk_gates.ITEM_SIZE + 0x18))
        self.assertEqual(179, m.u16(sk_gates.ITEMS + 6 * sk_gates.ITEM_SIZE))
        m.write16(floor.cell(18, 28) + 17, chest)
        m.write16(record, 27)
        m.write16(record + 0x10, -100)
        saved = bytearray()

        def write(stream):
            size, count = stream.reg("edx"), stream.reg("ebx")
            saved.extend(stream.read(stream.reg("eax"), size * count))
            return count

        m.stub(0x430A9D, "open_save", lambda _: 1, "in-memory save stream")
        m.stub(0x430B84, "write_save", write, "in-memory save stream")
        result = target.call(0x44D731, target.allocate(16), stops=(0x44D8AC,))
        self.assertEqual(("stopped", 0x44D8AC), (result.status, result.stop), result.detail)
        parsed = sk_maps.parse_save_level(saved)
        self.assertEqual(chest, parsed["cells"][28][18]["words"][4])
        self.assertEqual(7, struct.unpack_from("<h", parsed["objects"][chest], 0x22)[0])

    def test_mines_exit_and_temple_arrival(self):
        ruins = self.floor(2)
        step = self.event(ruins, 23, 25, 2, 2, 0x4931C9)
        self.assertEqual((4, 32, 19, 2), (ruins.target.machine.u16(step.registers["esp"] + 4),
                                             step.registers["edx"], step.registers["eax"], step.registers["ecx"]))
        mines = self.floor(5)
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 5))
        self.assertIn((2, 10), [(s["x"], s["y"]) for s in maze["sides"] if s["type"] == 4])
        m = mines.target.machine
        m.stub(0x45A239, "stair_animation", lambda _: 0, "stair presentation")
        init = mines.target.call(0x440DCB, stops=(0x440DFD,))
        self.assertEqual(("stopped", 0x440DFD), (init.status, init.stop), init.detail)
        self.assertEqual((0xFFFF, 163), (m.u16(mines.cell(2, 10) + 9), m.u16(mines.cell(2, 10) + 11)))
        sk_gates._stand(mines, 2, 10, 1)
        opened = mines.target.call(mines.callback(191), 15)
        self.assertEqual(("returned", 0), (opened.status, opened.registers["eax"]), opened.detail)
        m.stub(0x41A833, "key_feedback", lambda _: 0, "presentation after using a key")
        m.stub(0x48C9B2, "key_sound", lambda _: 0, "key feedback", pop=4)
        for key, lock in ((162, 0xFFFF), (163, 1)):
            sk_gates.carry(mines, (key,))
            used = mines.target.call(0x45A3DF)
            self.assertEqual(("returned", lock), (used.status, m.u16(mines.cell(2, 10) + 9)), used.detail)
        opened = mines.target.call(mines.callback(191), 15)
        self.assertEqual(("returned", 1), (opened.status, opened.registers["eax"]), opened.detail)
        self.transition(mines, 2, 10, 1, 2, 0x492DC7, (6, 32, 4, 2))

    def test_draining_and_placing_the_statue_consume_the_items(self):
        ruins = self.floor(2)
        target, m = ruins.target, ruins.target.machine
        for address, pop in ((0x48C984, 0), (0x41A833, 0), (0x49CD48, 0), (0x475021, 0),
                             (0x42DBDC, 0), (0x46FB7D, 0), (0x49C69A, 32)):
            m.stub(address, "drain_presentation", lambda _: 0, "switch or pedestal presentation", pop=pop)
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 2))
        switches = [(19, 140, 14, 12), (22, 141, 13, 11)]
        for y, _, initial, _ in switches:
            self.assertIn((19, y, 1, initial), [(s["x"], s["y"], s["dir"], s["type"]) for s in maze["sides"]])
            m.write(ruins.cell(19, y) + 4, bytes([initial]))
        for i, (y, code, _, installed) in enumerate(reversed(switches), 5):
            item = sk_gates.ITEMS + i * sk_gates.ITEM_SIZE
            m.write16(item, 127)
            m.write16(sk_gates.HAND, i)
            sk_gates._stand(ruins, 19, y, 1)
            insert = target.call(ruins.callback(code), 0x36)
            self.assertEqual(("returned", installed, 0xFFFF, 0), (insert.status, m.read(ruins.cell(19, y) + 4, 1)[0],
                                                                m.u16(item), m.u16(0x69C712)), insert.detail)
        turn = target.call(ruins.callback(140), 0x36)
        self.assertEqual(("returned", 1, 0), (turn.status, m.u16(0x69C708), m.u16(0x69C712)), turn.detail)
        m.write(ruins.cell(19, 22) + 4, bytes([12]))
        drain = target.call(ruins.callback(140), 0x36)
        self.assertEqual(("returned", 1), (drain.status, m.u16(0x69C712)), drain.detail)

        sk_gates._stand(ruins, 23, 24, 0)
        m.write16(sk_gates.HAND, 7)
        statue = sk_gates.ITEMS + 7 * sk_gates.ITEM_SIZE
        m.write16(statue, 236)
        opened = target.call(ruins.callback(142), 0x39)
        self.assertEqual(("returned", 1, 0xFFFF, 0), (opened.status, m.u16(ruins.cell(23, 24) + 9),
                                                       m.u16(statue), sk_gates.walls(ruins, 23, 25) & 4), opened.detail)

    def test_throggi_descent_requires_dombur(self):
        temple = self.floor(7)
        target, m = temple.target, temple.target.machine
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 7))
        objects = [o for o in maze["objects"] if (o["x"], o["y"]) == (12, 7)]
        self.assertTrue(objects and objects[0]["type"] == 47)
        for i, obj in enumerate(objects, 1):
            record = 0x695210 + i * 0x30
            m.write16(record, obj["type"])
            m.write16(record + 0x10, i + 1 if i < len(objects) else -100)
        m.write16(temple.cell(12, 7) + 17, 1)
        m.write(temple.cell(13, 14) + 4, bytes([1]))
        m.stub(0x45A230, "lever_presentation", lambda _: 0, "lever presentation after its gate action")
        sk_gates._stand(temple, 13, 14, 1)
        lever = temple.target.call(temple.callback(213), 0x36)
        self.assertEqual(("returned", 1), (lever.status, m.u16(0x695210 + 0x30 + 0x2A)), lever.detail)
        sk_gates._stand(temple, 5, 30, 2)
        for member in range(4):
            m.write16(0x69A1E0 + member * 0x4CF, -1)
        refused = temple.target.call(temple.callback(231), 15)
        self.assertEqual(("returned", 0, 1), (refused.status, refused.registers["eax"], m.u16(temple.cell(5, 30) + 9)))
        actor, script = self.script(temple, "DOMBUR.S07", 15, 0, group=24)
        variables = m.u32(0x69A16C)
        for x, y, step, next_instruction in ((13, 7, 8, 1157), (13, 8, 9, 1157), (11, 7, 9, 1157), (13, 7, 9, 1090)):
            sk_gates._stand(temple, x, y, 1)
            m.write16(actor + 0xBB, 0)
            m.write16(variables + 0x30 * 2, step)
            m.write32(0x650D1C, script + 1056)
            talk = target.call(0x47D570, stops=(0x47F1D1,))
            self.assertIn(talk.status, ("returned", "stopped"), talk.detail)
            self.assertEqual(script + next_instruction, m.u32(0x650D1C))
            m.undo(talk)
        self.join_from_script(temple, script, 1149, 2, 10)
        sk_gates._stand(temple, 5, 30, 2)
        ready = temple.target.call(temple.callback(231), 15)
        self.assertEqual(("returned", 2), (ready.status, m.u16(temple.cell(5, 30) + 9)), ready.detail)
        self.transition(temple, 5, 30, 2, 2, 0x492DC7, (8, 28, 13, 1))

    def test_tower_nook_barrier_ignores_the_party_and_opens_for_a_scripted_cast(self):
        tower = self.floor(17)
        m = tower.target.machine
        for phase, effect, opened in ((0x21, 0x2D, False), (0x49, 0x2D, False), (0x4A, 0x2D, False),
                                      (0x43, 0x2B, False), (0x43, 0x2D, True)):
            sk_gates._stand(tower, 17, 4, 2)
            m.write16(0x69C442, effect)
            result = tower.target.call(tower.callback(481), phase)
            self.assertEqual("returned", result.status, result.detail)
            self.assertEqual(opened, sk_gates.step_allowed(tower, 17, 5, 0))
            self.assertEqual(opened, sk_gates.step_allowed(tower, 17, 4, 2))

    def test_the_tower_nook_is_sealed_off_and_holds_no_objective(self):
        import objective_regions
        import objectives_retail
        floor = self.floor(17)
        raw = floor.target.machine.read(floor.grid, floor.width * floor.height * sk_maps.CELL_SIZE)
        cells = sk_maps.unpack_grid(raw, floor.width, floor.height)
        passages, jumps = objective_regions.passages(), objective_regions.warps()
        nook = {(17, 5), (17, 6)}
        for arrival in ((13, 18), (8, 15), (13, 11)):
            walked = objective_regions.reach(cells, 17, arrival, passages, jumps)
            self.assertIn((6, 4), walked, "the Ankh needs no barrier from %s" % (arrival,))
        self.assertEqual(nook, objective_regions.reach(cells, 17, (17, 6), passages, jumps))
        outside = [(x, y) for y in range(floor.height) for x in range(floor.width)
                   if (x, y) not in nook and objectives_retail.walkable(cells, x, y)]
        self.assertFalse([c for c in outside if nook & objective_regions.reach(cells, 17, c, passages, jumps)])
        _, _, stairways, _ = objectives_retail.table()
        self.assertEqual([(17, 17, 5)], [tuple(s[:3]) for s in stairways if s[4] == 21])
        self.assertFalse([w for w in jumps if w[5] == 21 or (w[5] == 17 and (w[6], w[7]) in nook)])

    def test_farli_dispels_the_tower_nook_barrier_in_conversation(self):
        for step, opened, after in ((0, False, 1), (2, True, 4), (4, False, 4)):
            tower = self.floor(17)
            m = tower.target.machine
            _, script = self.script(tower, "FARLI.S17", 8, 0, group=24)
            variables = m.u32(0x69A16C)
            m.write16(variables + 2 * 0x1C, step)
            m.write16(variables + 2 * 0x43, 1)
            for address in (0x46CCA1, 0x46CD08, 0x4663C0):
                m.stub(address, "script_support", lambda _: 0, "shared script state or actor art")
            sk_gates._stand(tower, 17, 5, 0)
            m.write32(0x650D1C, script + 1042)
            result = tower.target.call(0x47D570)
            self.assertEqual("returned", result.status, result.detail)
            self.assertEqual((opened, after), (sk_gates.step_allowed(tower, 17, 5, 0), m.u16(variables + 2 * 0x1C)))

    def test_feather_spares_the_party_from_the_guard_rune_trap(self):
        for x, y, direction, held, stops_in_trap in ((25, 26, 3, (), True), (25, 26, 3, (133,), False),
                                                     (26, 26, 1, (), True), (26, 26, 1, (133,), False)):
            floor = self.floor(8)
            target, m = floor.target, floor.target.machine
            guard = 0x695210 + 0x30
            for offset, value in ((0, 110), (2, 1), (0x10, 0xFFFF)):
                m.write16(guard + offset, value)
            m.write16(floor.cell(x, y) + 17, 1)
            sk_gates.carry(floor, held)
            sk_gates._stand(floor, x, y, direction)
            result = target.call(floor.callback(floor.cells[y][x]["code"]), 3, stops=(0x45A73A, 0x444818))
            self.assertEqual(("stopped", 0x45A73A if stops_in_trap else 0x444818), (result.status, result.stop),
                             result.detail)

    def test_sardin_marks_key_halves_in_the_dwarves_shared_words(self):
        floor = self.floor(10)
        target, m = floor.target, floor.target.machine
        actor, script = self.script(floor, "CHNDWARF.MMS", 29, 0, group=10)
        shared = m.u32(0x69A16C)
        instance = target.allocate(0x200)
        m.write32(actor + 0x54, instance)
        m.write16(actor + 0xBB, 0)
        m.write16(0x69C6EE, 170)
        m.write16(0x69C526, 0)
        m.write32(0x650D1C, script + 15942)
        result = target.call(0x47D570)
        self.assertEqual("returned", result.status, result.detail)
        self.assertEqual((0xFFFF, 0), (m.u16(shared + 2 * 0x46), m.u16(instance + 2 * 0x46)))

    def test_tower_nook_mana_circle_refills_runecaster_on_level13e(self):
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 21))
        self.assertIn((2, 2, 111), [(o["x"], o["y"], o["type"]) for o in maze["objects"]])
        floor = self.floor(21)
        target, m = floor.target, floor.target.machine
        circle = 0x695210 + 0x30
        for offset, value in ((0, 111), (2, 1), (0x10, 0xFFFF)):
            m.write16(circle + offset, value)
        m.write16(floor.cell(2, 2) + 17, 1)
        sk_gates._stand(floor, 2, 2, 0)
        for address, value in ((0x6624B4, 5), (0x6624EC, 6), (0x69C6A8, 0xFFFB), (0x69C69C, 0xFFFC),
                               (0x67E2E0 + 5 * 0x2F, 105), (0x69C47E, 2), (0x69C806, 0), (0x69C808, 6)):
            m.write16(address, value)
        for i in range(5):
            m.write16(0x69C804 + i * 0x91, 105 + i)
        for address in (0x475D48, 0x424707, 0x45B0D8):
            m.stub(address, "charge_service", lambda _: 0, "mana circle presentation")
        result = target.call(0x42D5C7, 1)
        self.assertEqual(("returned", 6), (result.status, m.u16(0x69C806)), result.detail)

    def test_sewer_floodgates_open_from_opposed_switches_and_connect_wings(self):
        import objective_regions
        floor = self.floor(3)
        target, m = floor.target, floor.target.machine
        m.write16(0x69C708, 1)
        m.write16(floor.cell(30, 9) + 11, 0)
        m.stub(0x45AF4D, "has_farli", lambda _: 0, "party voice check")
        sk_gates._stand(floor, 30, 9, 0)
        opened = target.call(floor.callback(154), 1, stops=(0x451D88,))
        self.assertEqual(("stopped", 0, 1), (opened.status, m.u16(0x69C708), m.u16(floor.cell(30, 9) + 11)), opened.detail)
        self.assertEqual((0x08, 0x03, 0x03, 0x03),
                         tuple(sk_gates.walls(floor, x, y) for x, y in ((16, 18), (16, 19), (22, 12), (22, 13))))
        cells = sk_maps.unpack_grid(m.read(floor.grid, floor.width * floor.height * sk_maps.CELL_SIZE), floor.width, floor.height)
        for start in ((30, 10), (23, 17)):
            walked = objective_regions.reach(cells, 3, start, objective_regions.passages())
            self.assertIn((28, 22), walked, start)
            self.assertIn((28, 21), walked, start)

    def test_each_sewer_stairway_enters_its_own_wing_while_the_floodgates_are_shut(self):
        import objective_regions
        import objectives_retail
        cells = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 3)))
        passages = objective_regions.passages()
        arrivals = ((23, 17), (28, 22), (30, 10))
        statue = set(objectives_retail.beside(cells, 23, 21))
        for arrival in arrivals:
            walked = objective_regions.reach(cells, 3, arrival, passages)
            self.assertEqual([arrival], [a for a in arrivals if a in walked])
            self.assertEqual(arrival == (28, 22), bool(statue & walked), arrival)
        _, _, stairways, _ = objectives_retail.table()
        self.assertEqual([(2, 23, 16)], [tuple(s[:3]) for s in stairways if tuple(s[4:7]) == (3, 28, 22)])

    def test_feather_suppresses_the_guard_runes(self):
        for x, direction, code in ((25, 3, 246), (26, 1, 247)):
            floor = self.floor(8)
            target, m = floor.target, floor.target.machine
            obj = 0x695210 + 0x30
            for address, value in ((obj, 110), (obj + 0x10, -100), (floor.cell(x, 26) + 17, 1)):
                m.write16(address, value)
            for member in range(4):
                m.write16(0x69A1E0 + member * 0x4CF, -1)
            for items, active, stop in (((), 1, 0x4447D3), ((133,), 1, 0x444818), ((), 0, 0x444818)):
                m.write16(obj + 2, active)
                sk_gates.carry(floor, items)
                self.event(floor, x, 26, direction, 3, stop)

    def test_farli_door_accepts_the_native_opening_event(self):
        floor = self.floor(2)
        target, m = floor.target, floor.target.machine
        jail = floor.cell(23, 7)
        m.write16(jail + 9, -1)
        m.write16(jail + 11, 158)
        sk_gates._stand(floor, 23, 7, 1)
        m.stub(0x41A833, "key_feedback", lambda _: 0, "presentation after using a key")
        for key, lock in ((157, 0xFFFF), (158, 1)):
            sk_gates.carry(floor, (key,))
            unlocked = target.call(0x45A3DF)
            self.assertEqual(("returned", lock), (unlocked.status, m.u16(jail + 9)), unlocked.detail)
        door = floor.cell(23, 19)
        sk_gates._stand(floor, 23, 19, 1)
        m.write16(door + 9, -1)
        m.write16(door + 11, -1)
        m.write16(0x69C442, 0)
        refused = target.call(floor.callback(147), 0x43)
        self.assertEqual(("returned", 0xFFFF, 0xFFFF),
                         (refused.status, m.u16(door + 9), m.u16(door + 11)), refused.detail)
        _, script = self.script(floor, "FARLI.S02", 13, 0, group=24)
        self.join_from_script(floor, script, 888, 1, 8)
        m.write32(0x650D1C, script + 2534)
        opened = target.call(0x47D570, stops=(0x47F1D1,))
        self.assertEqual(("stopped", 1, 1), (opened.status, m.u16(door + 9), m.u16(door + 11)), opened.detail)
        allowed = target.call(floor.callback(147), 15)
        self.assertEqual(("returned", 1), (allowed.status, allowed.registers["eax"]), allowed.detail)

    def test_level_save_writes_a_carrier_after_variable_script_state(self):
        floor = self.floor(2)
        target, m = floor.target, floor.target.machine
        scripts = {8: (2, "SHARGA.S02"), 13: (24, "FARLI.S02"), 14: (24, "KARZAK.S01"),
                   15: (24, "DOMBUR.S01"), 16: (24, "SKUZ.S02"), 17: (24, "ELF.MMS"),
                   18: (24, "SPARKLE.MMS"), 19: (24, "WAHO_NPC.MMS")}
        headers = {kind: sk_maps.read_resource(GAME, group, name)[:7] for kind, (group, name) in scripts.items()}
        for kind, header in headers.items():
            definition = 0x4F0E26 + kind * 0x52
            data = target.allocate(len(header))
            m.write(data, header)
            m.write16(definition + 0xA, int(kind == 8))
            m.write32(definition + 0x2B, data)
            m.write32(definition + 0x2F, target.allocate(header[5] * 2))
        for index in range(96):
            m.write16(0x6771F8 + index * 0x111, -1)
        creature = 0x6771F8 + 95 * 0x111
        for offset, value in ((0, 8), (0x10, 7), (0x12, 22), (0x36, 23), (0x46, 1)):
            m.write16(creature + offset, value)
        m.write32(creature + 0x54, target.allocate(headers[8][2] * 2))
        saved = bytearray()

        def write(stream):
            size, count = stream.reg("edx"), stream.reg("ebx")
            if size and count:
                saved.extend(stream.read(stream.reg("eax"), size * count))
            return count

        m.stub(0x430A9D, "open_save", lambda _: 1, "in-memory save stream")
        m.stub(0x430B84, "write_save", write, "in-memory save stream")
        m.stub(0x418354, "close_save", lambda _: 0, "in-memory save stream")
        result = target.call(0x44D731, target.allocate(16))
        self.assertEqual(("returned", 1), (result.status, result.registers["eax"]), result.detail)
        parsed = sk_maps.parse_save_level(saved)
        section = (11 + parsed["width"] * parsed["height"] * sk_maps.CELL_SIZE + 0x12C0 + 2 + 0x16C8 +
                   2 + len(parsed["objects"]) * sk_maps.OBJECT_SIZE)
        exchanges = struct.unpack_from("<H", saved, section)[0]
        self.assertEqual(25, exchanges)
        actor = section + 2 + exchanges * 6 + 50 * 4 + sum(header[5] * 2 for header in headers.values()) + 95 * 0x111
        self.assertEqual((8, 7, 22, 23, 1), tuple(struct.unpack_from("<h", saved, actor + off)[0]
                                                  for off in (0, 0x10, 0x12, 0x36, 0x46)))
        self.assertEqual(len(saved), actor + 0x111 + headers[8][2] * 2)


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
class CampaignPrerequisiteTests(CampaignFixture):
    def test_shrink_and_spoilspell_scrolls_and_costs(self):
        floor = self.floor(7)
        target, m = floor.target, floor.target.machine
        book = sk_maps.read_resource(GAME, 24, "BOOKINT.ENC")
        page = target.allocate(len(book))
        m.write(page, book)
        result = target.call(0x498E5E, page, len(book))
        self.assertEqual("returned", result.status, result.detail)
        decoded = m.read(page, len(book))
        for rune, cost, scrolls in ((13, 4, (14, 41, 63)), (28, 6, (75,))):
            for number in scrolls:
                start = decoded.index(b"game_scroll%03d {" % number)
                section = decoded[start:decoded.index(b"}", start)]
                self.assertIn(b"[FUNCTION 33 %d]" % rune, section)
            for inscription, expected in ((rune, cost), (rune | 0x2000, (cost * 10 + 3) // 4)):
                result = target.call(0x476C0A, inscription)
                self.assertEqual(("returned", expected), (result.status, result.registers["eax"]), result.detail)

    def test_sardin_accepts_flint_and_both_halves_and_drops_the_repaired_key(self):
        floor = self.floor(10)
        target, m = floor.target, floor.target.machine
        actor, script = self.script(floor, "CHNDWARF.MMS", 29, 0, group=10)
        variables = m.u32(0x69A16C)
        for event, kind, accepts in ((14797, 177, 1), (14797, 169, 0), (15942, 170, 1), (15942, 171, 1), (15942, 177, 0)):
            m.write16(actor + 0xBB, 0)
            m.write16(0x69C6EE, kind)
            m.write16(0x69C526, 0)
            m.write32(0x650D1C, script + event)
            reply = target.call(0x47D570, stops=(0x47D8F7,))
            self.assertEqual(("stopped", accepts), (reply.status, m.u16(0x69C526)), reply.detail)
        self.assertEqual((0xFFFF, 0xFFFF), (m.u16(variables + 0x46 * 2), m.u16(variables + 0x47 * 2)))
        definitions = sk_maps.read_resource(GAME, 24, "OBJTYPE.DEF")
        definitions_va = target.allocate(len(definitions))
        m.write(definitions_va, definitions)
        m.write32(0x69A170, definitions_va)
        m.write(sk_gates.ITEMS, (b"\xff\xff" + bytes(sk_gates.ITEM_SIZE - 2)) * 2000)
        for index, kind in ((5, 123), (6, 169), (7, 170), (8, 171)):
            record = sk_gates.ITEMS + index * sk_gates.ITEM_SIZE
            for offset, value in ((0, kind), (0xA, 1), (0xC, 1), (0x16, index - 1 if index > 5 else -100),
                                  (0x18, index + 1 if index < 8 else -100)):
                m.write16(record + offset, value)
        for offset, value in ((0x10, 7), (0x12, 2), (0x36, 5)):
            m.write16(actor + offset, value)
        ground = floor.cell(2, 7) + 13
        m.write16(ground, -100)
        for entry, expected in ((14428, 5), (16283, 5), (16545, 6)):
            m.write16(actor + 0xBB, 0)
            m.write32(0x650D1C, script + entry)
            stop = (0x47F1D1,) if entry == 16283 else ()
            result = target.call(0x47D570, stops=stop)
            self.assertEqual(("stopped" if stop else "returned", expected), (result.status, m.u16(ground)), result.detail)
        self.assertEqual((169, 0xFFFF, 0xFFFF),
                         tuple(m.u16(sk_gates.ITEMS + index * sk_gates.ITEM_SIZE) for index in (6, 7, 8)))

    def test_chisel_releases_one_flint_from_the_rock(self):
        floor = self.floor(9)
        target, m = floor.target, floor.target.machine
        definitions = sk_maps.read_resource(GAME, 24, "OBJTYPE.DEF")
        definitions_va = target.allocate(len(definitions))
        m.write(definitions_va, definitions)
        m.write32(0x69A170, definitions_va)
        m.write(sk_gates.ITEMS, (b"\xff\xff" + bytes(sk_gates.ITEM_SIZE - 2)) * 2000)
        lock = floor.cell(28, 12) + 9
        ground = floor.cell(27, 13) + 13
        for address, value in ((lock, 0), (floor.cell(28, 12) + 17, 1), (ground, -100),
                               (0x695210 + 0x30, 113), (0x695210 + 0x30 + 0x10, -100), (0x69C3F4, 113)):
            m.write16(address, value)
        for kind, accepts in ((122, 0), (123, 1)):
            use = target.call(0x41AB65, 0x2C, kind)
            self.assertEqual(("returned", accepts), (use.status, use.registers["eax"]), use.detail)
        m.stub(0x48C984, "rock_message", lambda _: 0, "rock feedback")
        m.stub(0x49C69A, "rock_art", lambda _: 0, "presentation after the release", pop=32)
        sk_gates._stand(floor, 27, 12, 3)
        release = target.call(floor.callback(259), 0x39)
        self.assertEqual(("returned", 1, 0, 177), (release.status, m.u16(lock), m.u16(ground),
                                                  m.u16(sk_gates.ITEMS)), release.detail)
        m.stub(0x41A7FA, "empty_rock", lambda _: 0, "depleted rock feedback")
        m.stub(0x42D4F5, "rock_default", lambda _: 0, "default event after depletion")
        repeated = target.call(floor.callback(259), 0x39)
        self.assertEqual(("returned", 0xFFFF), (repeated.status, m.u16(sk_gates.ITEMS + sk_gates.ITEM_SIZE)), repeated.detail)


class CampaignTransitionTests(CampaignFixture):
    def test_firebolt_scroll_is_placed_and_teaches_the_persistent_rune(self):
        floor = self.floor(2)
        target = floor.target
        m = target.machine
        shelf, item = 0x695210 + 0x30, 0x67E2E0
        m.write16(shelf, 106)
        m.write16(shelf + 0x10, 0xFFFF)
        m.write16(shelf + 0x2A, 0xFFFF)
        m.write16(floor.cell(11, 18) + 17, 1)
        m.write16(item, 0xFFFF)
        dimensions = target.allocate(8)
        m.stub(0x46DFB0, "dimensions", lambda _: dimensions, "item art dimensions for shelf placement")
        placed = target.call(0x44FF44, stops=(0x44FF61,))
        self.assertEqual(("stopped", 0x44FF61), (placed.status, placed.stop), placed.detail)
        self.assertEqual((220, 4, 0), (m.u16(item), m.u16(item + 4), m.u16(shelf + 0x2A)))

        book = sk_maps.read_resource(GAME, 24, "BOOKINT.ENC")
        page = target.allocate(len(book))
        m.write(page, book)
        result = target.call(0x498E5E, page, len(book))
        self.assertEqual("returned", result.status, result.detail)
        decoded = m.read(page, len(book))
        for number in (4, 65):
            start = decoded.index(b"game_scroll%03d {" % number)
            section = decoded[start:decoded.index(b"}", start)]
            match = re.search(rb"\[FUNCTION 33 (\d+)\]", section)
            self.assertIsNotNone(match)
            self.assertEqual(b"21", match[1])

        argument = target.allocate(8)
        m.write32(argument, argument + 4)
        m.stub(0x4988AD, "draw_rune", lambda _: 0, "scroll rune art")
        m.stub(0x40B344, "draw_diary", lambda _: 0, "diary rune art")
        for rune, learned in ((22, 0), (21, 1)):
            m.write(argument + 4, (str(rune) + "\0").encode())
            token = target.call(0x49896D, 0, argument)
            self.assertEqual("returned", token.status, token.detail)
            self.assertEqual(rune, m.u16(0x69C46E))
            record = target.call(0x404289, m.u16(0x69C46E))
            self.assertEqual("returned", record.status, record.detail)
            read = target.call(0x40B309, 21)
            self.assertEqual(("returned", learned), (read.status, read.registers["eax"]), read.detail)

        saved = []
        m.write16(0x69C806, 3)

        def save(stream):
            saved.append(stream.read(stream.reg("eax"), stream.reg("edx")))
            return 1

        def load(stream):
            data = saved.pop(0)
            self.assertEqual(stream.reg("edx"), len(data))
            stream.write(stream.reg("eax"), data)
            return 1

        m.stub(0x430B84, "save_bytes", save, "in-memory save stream")
        m.stub(0x430AF8, "load_bytes", load, "in-memory save stream")
        write = target.call(0x44B9BD, registers={"esi": 0}, stops=(0x44BA02,))
        self.assertEqual(("stopped", 0x44BA02), (write.status, write.stop), write.detail)
        self.assertEqual([0x91] * 5 + [0x42], [len(record) for record in saved])
        reset = target.call(0x404773)
        self.assertEqual("returned", reset.status, reset.detail)
        self.assertEqual(0, m.u16(0x69C188 + 21 * 2))
        frame = target.allocate(0x76)
        read = target.call(0x44D019, registers={"ebp": frame, "esi": 0}, stops=(0x44D04E,))
        self.assertEqual(("stopped", 0x44D04E), (read.status, read.stop), read.detail)
        self.assertEqual((1, 3), (m.u16(0x69C188 + 21 * 2), m.u16(0x69C806)))

    def test_mana_circle_refills_and_firebolt_checks_charge(self):
        floor = self.floor(2)
        target = floor.target
        m = target.machine
        circle = 0x695210 + 0x30
        m.write16(circle, 111)
        m.write16(circle + 2, 1)
        m.write16(circle + 0x10, 0xFFFF)
        m.write16(floor.cell(11, 14) + 17, 1)
        sk_gates._stand(floor, 11, 14, 0)
        m.write16(0x6624B4, 5)
        m.write16(0x6624EC, 6)
        m.write16(0x69C6A8, 0xFFFB)
        m.write16(0x69C69C, 0xFFFC)
        m.write16(0x67E2E0 + 5 * 0x2F, 105)
        m.write16(0x69C47E, 2)
        for i in range(5):
            m.write16(0x69C804 + i * 0x91, 105 + i)
        m.write16(0x69C808, 4)
        m.stub(0x475D48, "draw_charge", lambda _: 0, "mana display")
        m.stub(0x424707, "circle_effect", lambda _: 0, "feedback after charging")
        m.stub(0x45B0D8, "find_effect", lambda _: 0, "no spell effects active")
        for address, argument, mana in ((0x476EE7, 21, 0), (0x42D5C7, 2, 0), (0x42D5C7, 1, 4),
                                        (0x476EE7, 21, 3), (0x476EE7, 0x6015, 2)):
            result = target.call(address, argument)
            self.assertEqual("returned", result.status, result.detail)
            self.assertEqual(mana, m.u16(0x69C806))
            if address == 0x476EE7:
                self.assertEqual(int(mana != 3), result.registers["eax"])

    def test_the_ice_queens_death_opens_the_way_to_the_gate(self):
        for health, outcome, walls in ((500, "returned", (0x07, 0x0B)), (0, "stopped", (0x03, 0x03))):
            floor = self.floor(12)
            target, m = floor.target, floor.target.machine
            data = sk_maps.read_resource(GAME, 12, "ICEQUEEN.MMS")
            script, variables, own = target.allocate(len(data)), target.allocate(0x400), target.allocate(0x400)
            m.write(script, data)
            actor, definition = 0x6771F8, 0x4F0E26 + 46 * 0x52
            m.write16(definition + 0x29, len(data))
            for address, value in ((definition + 0x2B, script), (definition + 0x2F, variables), (actor + 0x54, own)):
                m.write32(address, value)
            for offset, value in ((0, 46), (2, 1), (0x10, 3), (0x12, 31), (0x46, health)):
                m.write16(actor + offset, value)
            for member in range(4):
                m.write16(0x69A1E0 + member * 0x4CF, 0xFFFF)
            m.stub(0x482220, "drop_items", lambda _: 0, "the carried items fall")
            sk_gates._stand(floor, 31, 4, 0)
            result = target.call(0x483AF0, 0, stops=(0x456A36,))
            self.assertEqual(outcome, result.status, result.detail)
            self.assertEqual(walls, tuple(sk_gates.walls(floor, 31, y) for y in (11, 12)))
            if not health:
                self.transition(floor, 31, 12, 2, 2, 0x492DC7, (13, 13, 32, 0))

    def test_only_the_ice_queens_script_casts_the_opening_effect(self):
        casters = []
        for group in range(40):
            try:
                with open(sk_maps._find(GAME, "CD", "DATA", "GROUP%02d" % group), "rb") as stream:
                    data = stream.read()
                entries = sk_maps.group_directory(data)
            except (FileNotFoundError, ValueError):
                continue
            casters += [(group, name) for name, (offset, size) in entries.items()
                        if (".MMS" in name or ".S" in name) and b">@+c" in data[offset:offset + size]]
        self.assertEqual([(12, "ICEQUEEN.MMS")], casters)

    def test_a_firebolt_does_not_open_the_ice_exit(self):
        floor = self.floor(12)
        m = floor.target.machine
        shot = floor.target.call(0x494590, 21, 0, 31, 2, 0, 0, 0, 0, 100, 100, 100, 100, 0, 1, 1, stops=(0x494B6B,))
        self.assertEqual(("stopped", 0x494B6B), (shot.status, shot.stop), shot.detail)
        self.assertEqual(247, shot.registers["eax"])
        m.undo(shot)
        m.write16(0x69C426, 21)
        for phase in (0x21, 0x22, 0x23, 0x24, 0x4B, 0x49):
            self.event(floor, 31, 1, 0, phase, 0x456A36)
            self.assertEqual((0x07, 0x0B), tuple(sk_gates.walls(floor, 31, y) for y in (11, 12)), hex(phase))
        self.assertEqual(1, m.u16(floor.cell(31, 1) + 9), "the cast on the throne only melts it")

    def test_faerie_round_trip(self):
        for level, cell, facing, arrival in ((9, (29, 10), 3, (11, 39, 1, 2)), (11, (39, 1), 0, (9, 29, 10, 1))):
            floor = self.floor(level)
            m = floor.target.machine
            for address, pop in ((0x45C173, 0), (0x4751C3, 4)):
                m.stub(address, "portal_effect", lambda _: 0, "presentation before the transition", pop=pop)
            if level == 9:
                record = 0x67E2E0 + 5 * 0x2F
                m.write16(floor.cell(28, 10) + 13, 5)
                m.write16(record + 0x18, 0xFFFF)
                for flower, expected in ((136, (13, 15)), (137, (12, 13))):
                    m.write16(record, flower)
                    result = self.event(floor, 28, 10, 3, 0x1A, 0x444EB5)
                    self.assertEqual(expected, tuple(sk_gates.walls(floor, x, 10) for x in (28, 29)))
                    if flower != 137:
                        m.undo(result)
                self.event(floor, 28, 10, 3, 2, 0x444EB5)
            else:
                self.event(floor, 39, 2, 0, 2, 0x454B12)
            self.assertEqual(1, m.u16(floor.cell(*cell) + 9))
            self.transition(floor, *cell, facing, 1, sk_gates.LEVEL_CHANGE, arrival)

    def test_faerie_and_pits_items(self):
        from objectives_retail import placed
        for level, x, y, how, kind in ((9, 26, 20, "FLOOR", 137), (11, 10, 11, "FLOOR", 129), (11, 31, 3, "CARRIER", 140),
                                        (11, 15, 26, "CARRIER", 185), (13, 25, 13, "FLOOR", 173), (14, 19, 4, "FLOOR", 184),
                                        (13, 22, 14, "FLOOR", 156), (14, 13, 19, "FLOOR", 168)):
            grid = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, level))
            self.assertIn(kind, placed(grid)[(x, y, how)])

    def test_sweetie_accepts_the_chain_and_the_clover_changes_the_troll_script(self):
        floor = self.floor(11)
        target = floor.target
        m = target.machine
        actor, script = self.script(floor, "FAEGIRL.S08", 37, 19)
        for item, accepts in ((137, 0), (129, 1)):
            m.write16(0x69C6EE, item)
            m.write16(0x69C526, 0)
            m.write16(actor + 0xBB, 0)
            m.write32(0x650D1C, script + 366)
            result = target.call(0x47D570, stops=(0x47F1D1,))
            self.assertEqual(("stopped", 0x47F1D1), (result.status, result.stop), result.detail)
            self.assertEqual(accepts, m.u16(0x69C526))

        m.write32(0x650D1C, script + 4493)
        offer = target.call(0x47D570)
        self.assertEqual("returned", offer.status, offer.detail)
        self.assertEqual((0x3F, 140), (m.u16(0x69C6FC), m.u16(0x69C6EE)))
        clover = 0x67E2E0 + 6 * 0x2F
        m.write16(actor + 0x36, 6)
        m.write16(clover, 140)
        m.write16(clover + 0x16, 0xFF9C)
        m.write16(clover + 0x18, 0xFF9C)
        for address in (0x41A833, 0x46E030):
            m.stub(address, "draw_item", lambda _: 0, "inventory presentation")
        taken = target.call(0x42BB3E, stops=(0x468510,))
        self.assertEqual(("stopped", 0x468510), (taken.status, taken.stop), taken.detail)
        self.assertEqual((6, 1, 0xFF9C), (m.u16(0x69C6A8), m.u16(0x69C6DC), m.u16(actor + 0x36)))

        actor, script = self.script(floor, "TROLL.MMS", 28, 0)
        for clovers, branch in ((0, 4431), (1, 4442)):
            m.write16(0x69C6DC, clovers)
            m.write16(actor + 0xBB, 0)
            m.write32(0x650D1C, script + 4415)
            result = target.call(0x47D570, stops=(0x47EF9C,))
            self.assertEqual(("stopped", 0x47EF9C), (result.status, result.stop), result.detail)
            self.assertEqual(script + branch, m.u32(0x650D1C))

    def test_troll_inventory_drop_becomes_a_real_pickup(self):
        floor = self.floor(11)
        target = floor.target
        m = target.machine
        actor, script = self.script(floor, "TROLL.MMS", 28, 0)
        orb = 0x67E2E0 + 5 * 0x2F
        m.write32(0x69A168, target.allocate(0x200))
        m.write16(0x69C53A, 8)
        for offset, value in ((0x10, 26), (0x12, 15), (0x36, 5), (0x46, 20)):
            m.write16(actor + offset, value)
        for offset, value in ((0, 185), (0x16, 0xFF9C), (0x18, 0xFF9C)):
            m.write16(orb + offset, value)
        head = floor.cell(15, 26) + 13
        m.write16(head, 0xFF9C)
        m.stub(0x484B41, "show_hit", lambda _: 0, "contact sound")
        m.stub(0x468510, "start_actor_script", lambda _: 0, "run the troll's reaction below with its original script")
        hit = target.call(0x4156C2, 0, 0, 0, 0, 40, 0, 0, 1, 1)
        self.assertEqual("returned", hit.status, hit.detail)
        self.assertGreaterEqual(m.u16(actor + 0x62), 20)
        m.write32(0x650D1C, script + 48)
        for _ in range(2):
            reaction = target.call(0x47D570)
            self.assertEqual("returned", reaction.status, reaction.detail)
        death = target.call(0x47D570, stops=(0x482220,))
        self.assertEqual(("stopped", 0x482220), (death.status, death.stop), death.detail)
        self.assertEqual((0, 0, 5), (m.u16(actor + 0x46), m.u16(actor + 0x62), m.u16(actor + 0x36)))
        m.undo(death)
        dropped = target.call(0x47D570)
        self.assertEqual("returned", dropped.status, dropped.detail)
        self.assertEqual((0xFF9C, 5, 15, 26), (m.u16(actor + 0x36), m.u16(head), m.u16(orb + 8), m.u16(orb + 6)))
        remove = target.call(0x46D540, 5, 26, 15)
        self.assertEqual("returned", remove.status, remove.detail)
        m.stub(0x46E030, "draw_item", lambda _: 0, "inventory presentation")
        take = target.call(0x42DC7A, 5)
        self.assertEqual("returned", take.status, take.detail)
        self.assertEqual((5, 185), (m.u16(0x69C6A8), m.u16(orb)))
        self.assertGreaterEqual(m.u16(head), 0x8000)

    def test_pits_route_and_plate(self):
        floor = self.floor(13)
        m = floor.target.machine
        m.stub(0x48C984, "fall_message", lambda _: 0, "text shown before falling")
        for x, y, direction in ((11, 9, 3), (12, 9, 1), (13, 25, 2), (14, 15, 1), (14, 16, 1)):
            self.assertTrue(sk_gates.passage(floor, x, y, direction)[0], (x, y, direction))
        for x, y, direction in ((9, 11, 2), (18, 8, 1), (22, 12, 2), (20, 14, 2), (6, 19, 1)):
            self.transition(floor, x, y, direction, 1, 0x492F68, (14, x, y, direction))
        landing = self.event(floor, 18, 8, 1, 1, 0x492F68)
        self.assertEqual(1, m.u16(0x69C70E))
        m.undo(landing)

        floor = self.floor(14)
        m = floor.target.machine
        self.transition(floor, 17, 11, 3, 1, 0x492EC6, (13, 17, 11, 3))
        self.transition(floor, 6, 15, 1, 1, 0x492EC6, (13, 6, 15, 1))
        m.stub(0x4888DD, "plate_effect", lambda _: 0, "presentation after the native wall write")
        for falling, wall in ((0, 0x0C), (1, 0x04)):
            m.write16(0x69C70E, falling)
            result = self.event(floor, 18, 8, 1, 1, 0x447365)
            self.assertEqual(wall, sk_gates.walls(floor, 18, 8))
            m.undo(result)

        import objective_regions as regions
        from objectives_retail import beside
        orb = set(beside(floor.cells, 19, 4))
        self.assertFalse(orb & regions.reach(floor.cells, 14, (18, 8)))
        self.assertTrue(orb & regions.reach(floor.cells, 14, (18, 8), opened={(14, 18, 8, 0)}))

        m.write16(0x69C70E, 1)
        self.event(floor, 18, 8, 1, 1, 0x447365)
        item = 0x67E2E0 + 5 * 0x2F
        m.write16(item, 0xFFFF)
        create = floor.target.call(0x46D8A0, 5, 184, 0, 0, 0, 0)
        self.assertEqual(("returned", 5), (create.status, create.registers["eax"]), create.detail)
        head = floor.cell(19, 4) + 13
        m.write16(head, 0xFF9C)
        m.write16(0x69C460, 1)
        place = floor.target.call(0x46D060, 5, 4, 19, 0, 0)
        self.assertEqual("returned", place.status, place.detail)
        m.write16(0x69C460, 0)
        self.assertEqual(5, m.u16(head))
        remove = floor.target.call(0x46D540, 5, 4, 19)
        self.assertEqual("returned", remove.status, remove.detail)
        m.stub(0x46E030, "draw_orb", lambda _: 0, "inventory presentation")
        take = floor.target.call(0x42DC7A, 5)
        self.assertEqual("returned", take.status, take.detail)
        self.assertEqual((5, 184), (m.u16(0x69C6A8), m.u16(item)))


class PalaceTransitionTests(CampaignFixture):
    def test_earlier_palace_locks_and_eagle_key_fire(self):
        floor = self.floor(13)
        m = floor.target.machine
        m.stub(0x42D9CC, "button_art", lambda _: 0, "button interaction art dimensions")
        m.write(floor.cell(9, 22) + 3, b"\x19")
        m.write16(floor.cell(9, 22) + 9, 0)
        self.event(floor, 9, 22, 0, 0x38, 0x49FBAC)
        self.assertEqual((3, 3), tuple(sk_gates.walls(floor, 8, y) for y in (20, 21)))

        for side, stop in ((24, 0x446A68), (25, 0x44684F)):
            m.write(floor.cell(21, 35) + 3, bytes([side]))
            self.event(floor, 22, 17, 0, 1, stop)

        key = 0x67E2E0 + 5 * 0x2F
        m.write16(0x69C6A8, 5)
        m.stub(0x48C9B2, "key_sound", lambda _: 0, "feedback before testing the held key", pop=4)
        for x, y, correct in ((19, 20, 168), (16, 5, 156)):
            locks = (floor.cell(x, y) + 9, floor.cell(x + 1, y) + 9)
            for item, expected in ((173, 0xFFFF), (correct, 1)):
                for lock in locks:
                    m.write16(lock, 0xFFFF)
                m.write16(key, item)
                self.event(floor, x, y, 3, 0x13, 0x45A37D)
                self.assertEqual((expected, expected), tuple(m.u16(lock) for lock in locks))

        fire, latch = 0x695210 + 0x30, floor.cell(22, 14) + 9
        m.write16(fire, 8)
        m.write16(fire + 2, 1)
        m.write16(fire + 0x10, 0xFFFF)
        m.write16(floor.cell(22, 14) + 17, 1)
        for effect, state, stop in ((1, 0, 0x45BA90), (0x19, 1, 0x45B7AF)):
            m.write16(latch, 0)
            m.write16(0x69C426, effect)
            self.event(floor, 22, 14, 0, 0x49, stop)
            self.assertEqual((state, 1 - state), (m.u16(latch), m.u16(fire + 2)))

    def test_wolf_button_and_portcullis_safe_window(self):

        floor = self.floor(14)
        m = floor.target.machine
        side = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 14))["sides"]
        button = next(s for s in side if (s["x"], s["y"], s["dir"]) == (7, 19, 2))
        self.assertEqual(24, button["type"])
        floor.cells[19][7]["code"] = 38
        m.write(floor.cell(7, 19) + 5, bytes([button["type"]]))
        m.stub(0x42D9CC, "button_art", lambda _: 0, "button art dimensions")
        self.assertEqual((7, 12), tuple(sk_gates.walls(floor, 7, y) for y in (18, 19)))
        self.event(floor, 7, 19, 2, 0x38, 0x49FBAC)
        self.assertEqual((3, 4), tuple(sk_gates.walls(floor, 7, y) for y in (18, 19)))

        floor = self.floor(13)
        target = floor.target
        m = target.machine
        data = sk_maps.read_resource(GAME, 24, "BANIM01.DAT")
        offset = 6
        for _ in range(47):
            offset += 2 + 2 * struct.unpack_from("<H", data, offset)[0]
        size = 2 * struct.unpack_from("<H", data, offset)[0]
        frames = target.allocate(size)
        m.write(frames, data[offset + 2:offset + 2 + size])
        m.write(0x4F1E43 + 47 * 0x2E, b"M")
        m.write32(0x4F1E44 + 47 * 0x2E, frames)
        record = 0x695210
        m.write16(record, 47)
        m.write16(record + 0x10, 0xFFFF)
        m.write16(floor.cell(24, 9) + 17, 0)
        sk_gates._stand(floor, 24, 9, 2)
        for cycling in (0, 1):
            for offset, value in ((0x2A, 2), (0x2C, cycling), (0x2E, 0)):
                m.write16(record + offset, value)
            safe, spear = [], []
            for tick in range(44 if cycling else 22):
                if cycling:
                    step = target.call(floor.callback(358), 3, stops=(0x45A73A,))
                    if step.status == "stopped":
                        self.assertEqual(0x45A73A, step.stop)
                        spear.append(tick)
                    else:
                        self.assertEqual("returned", step.status, step.detail)
                        if step.registers["eax"] == 1:
                            safe.append(tick)
                advance = target.call(0x402D90, 0, 100)
                self.assertEqual("returned", advance.status, advance.detail)
            self.assertEqual(2 if cycling else 1, m.u16(record + 0x2A))
            if cycling:
                self.assertEqual(list(range(15, 22)), safe)
                self.assertEqual(list(range(22, 33)), spear)

        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 13))
        grilles = []
        for first, x in ((1, 12), (8, 14)):
            kinds = [o["type"] for o in maze["objects"] if (o["x"], o["y"]) == (x, 37)]
            self.assertIn(47, kinds)
            m.write16(floor.cell(x, 37) + 17, first)
            for i, kind in enumerate(kinds, first):
                object_va = 0x695210 + i * 0x30
                m.write16(object_va, kind)
                m.write16(object_va + 0x10, i + 1 if i + 1 < first + len(kinds) else 0xFFFF)
                if kind == 47:
                    grilles.append(object_va)
        sk_gates._stand(floor, 13, 34, 0)
        for side, phase, cycling in ((24, 3, 1), (25, 2, 0)):
            m.write(floor.cell(13, 34) + 3, bytes([side]))
            switch = target.call(floor.callback(363), 0x38)
            self.assertEqual("returned", switch.status, switch.detail)
            self.assertEqual([(phase, cycling, 0)] * 2,
                             [(m.u16(va + 0x2A), m.u16(va + 0x2C), m.u16(va + 0x2E)) for va in grilles])

    def test_orb_levitation_and_palace_portal(self):
        floor = self.floor(14)
        m = floor.target.machine
        m.stub(0x48C984, "orb_message", lambda _: 0, "text shown before rising")
        m.write16(0x69C42E, 5)
        record = 0x67E2E0 + 5 * 0x2F
        m.write16(record, 185)
        self.event(floor, 19, 4, 1, 0x41, 0x42CDBA)
        m.write16(record, 184)
        self.transition(floor, 19, 4, 1, 0x41, 0x493114, (13, 19, 4, 1))
        self.transition(floor, 13, 25, 2, 0x41, 0x493114, (13, 13, 25, 2))

        floor = self.floor(13)
        m = floor.target.machine
        for address, pop in ((0x475139, 0), (0x4751C3, 4), (0x4005B0, 0)):
            m.stub(address, "palace_effect", lambda _: 0, "presentation before the palace transition", pop=pop)
        self.event(floor, 13, 16, 2, 3, 0x446C70)
        self.transition(floor, 13, 16, 0, 3, sk_gates.LEVEL_CHANGE, (16, 17, 12, 0))

    def test_palace_portal_commits_the_destination_floor_and_position(self):
        floor = self.floor(13)
        target = floor.target
        m = target.machine
        for address in (0x475139, 0x4005B0, 0x45C75F, 0x45C7B7, 0x45C7E5, 0x41C4A0, 0x474904, 0x420DA0,
                        0x4933AB, 0x4A6B90, 0x4603F0, 0x48488C, 0x44D378, 0x467630, 0x46CC05, 0x40B48B):
            m.stub(address, "transition_service", lambda _: 0, "presentation, resources and file I/O around the native state writes")
        m.write16(0x69C6A0, 13)
        self.event(floor, 13, 16, 0, 3, 0x446C3E)
        queue = 0x69C1CA
        commands = [m.read(queue + i * 10, 10) for i in range(m.u16(0x69C686))]
        change = [command for command in commands if command[:2] == b"\x08\x00"]
        self.assertEqual(1, len(change))
        m.write(queue, change[0])
        result = target.call(0x4752F6, target.allocate(4), stops=(0x44DCA6,))
        self.assertEqual(("stopped", 0x44DCA6), (result.status, result.stop), result.detail)
        self.assertEqual((16, 17, 12, 0), tuple(m.u16(addr) for addr in (0x69C6A0, 0x69C69A, 0x69C698, 0x69C6AE)))
        from objectives_retail import walkable
        self.assertTrue(walkable(self.floor(16).cells, 17, 12))

    def test_palace_symbols_marif_and_tower_stairs(self):
        from objective_regions import reach

        floor = self.floor(16)
        target, m = floor.target, floor.target.machine
        for address, pop in ((0x4888DD, 0), (0x45B34F, 0), (0x431B44, 0), (0x41A833, 0), (0x42D9CC, 8), (0x483570, 4)):
            m.stub(address, "feedback", lambda _: None, "presentation or actor setup around the puzzle events", pop=pop)
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 16))
        for side in maze["sides"]:
            if (side["x"], side["y"], side["dir"]) in ((14, 5, 0), (20, 5, 0), (18, 18, 0)):
                m.write(floor.cell(side["x"], side["y"]) + 3, bytes([side["type"]]))

        sk_gates._stand(floor, 14, 5, 0)
        m.write16(0x69C6B4, 0xFFF9)
        take = target.call(0x4A04CD, stops=(0x42DCBC,))
        self.assertEqual(("stopped", 0x42DCBC, 239), (take.status, take.stop, take.registers["eax"]), take.detail)
        self.assertEqual(b"\x1e", m.read(floor.cell(14, 5) + 3, 1))

        mirror = self.event(floor, 14, 11, 3, 3, 0x42C766)
        self.assertEqual((20, 11, 3), tuple(mirror.registers[r] for r in ("edx", "eax", "ebx")))
        sk_gates._stand(floor, 20, 5, 0)
        m.write16(0x67E2E0 + 5 * 0x2F, 239)
        m.write16(0x69C6A8, 5)
        m.write16(0x69C6B4, 0xFFFB)
        offer = target.call(0x4A0246, stops=(0x41A5F1,))
        self.assertEqual(("stopped", 0x41A5F1), (offer.status, offer.stop), offer.detail)
        joined = target.call(0x4A04CD, stops=(0x4A052A,))
        self.assertEqual(("stopped", 0x4A052A), (joined.status, joined.stop), joined.detail)
        self.assertEqual(b"\x21", m.read(floor.cell(20, 5) + 3, 1))
        self.event(floor, 20, 5, 0, 0x3C, 0x458B23)
        self.assertEqual(0x2E, sk_gates.walls(floor, 19, 5))
        cells = sk_maps.unpack_grid(m.read(floor.grid, floor.width * floor.height * sk_maps.CELL_SIZE), floor.width, floor.height)
        self.assertIn((17, 17), reach(cells, 16, (20, 5)))

        cell = floor.cell(17, 18)
        objects = [record["type"] for record in maze["objects"] if (record["x"], record["y"]) == (17, 18)]
        for i, kind in enumerate(objects, 1):
            record = 0x695210 + i * 0x30
            m.write16(record, kind)
            m.write16(record + 2, 1)
            m.write16(record + 0x10, i + 1 if i < len(objects) else 0xFFFF)
        m.write16(cell + 17, 1)
        m.write16(cell + 13, 0xFF9C)
        m.write16(0x67E2E0, 0xFFFF)
        for effect, expected in ((0, 0xFFFF), (13, 182)):
            m.write16(0x69C426, effect)
            self.event(floor, 17, 18, 2, 0x49, 0x45884B)
            self.assertEqual(expected, m.u16(0x67E2E0))
        self.assertEqual(0, m.u16(cell + 13))

        m.write(floor.cell(18, 18) + 3, b"\x17")
        self.event(floor, 18, 18, 0, 0x38, 0x49FBAC)
        self.assertEqual((0x0C, 0x01), tuple(sk_gates.walls(floor, x, 18) for x in (19, 20)))
        cells = sk_maps.unpack_grid(m.read(floor.grid, floor.width * floor.height * sk_maps.CELL_SIZE), floor.width, floor.height)
        self.assertIn((20, 29), reach(cells, 16, (18, 18)))

        for i in range(4):
            m.write16(0x69A1E0 + 0x4CF * i, 0xFFFF)
        m.write16(0x69C69C, 0xFFFC)
        m.write16(0x69C6A8, 0xFFFB)
        self.event(floor, 29, 29, 1, 3, 0x4586E1)
        m.write16(0x69C6A8, 0)
        self.event(floor, 29, 29, 1, 3, 0x45876A)

        exit_latch = floor.cell(20, 29) + 9
        for direction, effect, latch in ((0, 21, 0), (3, 0, 0), (3, 21, 2)):
            m.write16(0x69C426, effect)
            self.event(floor, 20, 29, direction, 0x4B, 0x458638)
            self.assertEqual(latch, m.u16(exit_latch))
        self.assertEqual(0x1D, sk_gates.walls(floor, 20, 29))
        self.transition(floor, 20, 29, 3, 2, 0x4931C9, (17, 13, 19, 0))

    def test_tower_gatekeeper_requires_seven_orbs_and_two_correct_answers(self):
        floor = self.floor(17)
        target, m = floor.target, floor.target.machine
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 17))
        objects = [record["type"] for record in maze["objects"] if (record["x"], record["y"]) == (13, 18)]
        for i, kind in enumerate(objects, 1):
            record = 0x695210 + i * 0x30
            m.write16(record, kind)
            m.write16(record + 0x10, i + 1 if i < len(objects) else 0xFFFF)
        for address in (0x431B44, 0x4991F3, 0x475139, 0x41A7FA):
            m.stub(address, "feedback", lambda _: None, "presentation after gatekeeper checks")

        def settle_buttons(machine):
            for i in range(1, len(objects) + 1):
                machine.write16(0x695210 + i * 0x30 + 0x12, 0xFFFF)

        m.stub(0x49CD48, "animation_tick", settle_buttons, "finish the button animation before the native inventory checks")
        cell = floor.cell(13, 18)
        m.write16(cell + 17, 1)
        m.write16(cell + 11, 0xFFFF)
        m.write16(cell + 9, 2)
        m.write16(0x69C6A8, 0xFFFB)
        for i in range(4):
            m.write16(0x69A1E0 + 0x4CF * i, 0xFFFF)
        orbs = (178, 179, 181, 182, 183, 184, 185)
        for i, orb in enumerate(orbs, 1):
            record = 0x67E2E0 + i * 0x2F
            m.write16(record, orb)
            m.write16(record + 0x18, i + 1 if i < len(orbs) else 0xFFFC)
        for backpack, phase, stop, state, lock in ((2, 0x37, 0x44832B, 2, 0xFFFF), (1, 0x37, 0x44832B, 3, 0xFFFF),
                                                   (1, 0x39, 0x448349, 9, 1)):
            m.write16(0x69C69C, backpack)
            self.event(floor, 13, 18, 0, phase, stop)
            self.assertEqual((state, lock), (m.u16(cell + 9), m.u16(cell + 11)))
        opened = target.call(floor.callback(472), 0x0F)
        self.assertEqual(("returned", 1), (opened.status, opened.registers["eax"]), opened.detail)
        m.stub(0x4241D9, "stair_effect", lambda _: None, "stair effect before the original floor change")
        self.event(floor, 13, 18, 2, 3, 0x448349)
        self.assertEqual(1, m.u16(floor.cell(13, 19) + 9))
        self.transition(floor, 13, 19, 2, 1, 0x492DC7, (16, 21, 29, 1))

    def test_palace_return_portals(self):
        palace = self.floor(16)
        steps = ((16, 24, 27, 3, 0x492BA6, (7, 1, 28, 3)), (7, 1, 28, 1, 0x492BA6, (16, 24, 27, 1)),
                 (16, 10, 27, 1, 0x492BA6, (14, 19, 5, 1)), (14, 19, 5, 3, 0x49318C, (16, 10, 27, 3)))
        returning = 0
        for level, x, y, direction, stop, arrival in steps:
            floor = palace if level == 16 else self.floor(level)
            target, m = floor.target, floor.target.machine
            for address in (0x424037, 0x424297, 0x45ABCC, 0x45ADA7):
                m.stub(address, "portal_effect", lambda _: 0, "presentation surrounding the native floor transition")
            m.write16(0x69C70C, returning)
            if level == 14:
                sk_gates._stand(floor, x, y, direction)
                m.write16(0x69C70C, 0)
                closed = target.call(floor.callback(408), 3, stops=(stop,))
                self.assertEqual("returned", closed.status, closed.detail)
                m.write16(0x69C70C, returning)
            result = self.event(floor, x, y, direction, 3, stop)
            regs = result.registers
            self.assertEqual(arrival, (m.u16(regs["esp"] + 4), regs["edx"], regs["eax"], regs["ebx"]))
            returning = m.u16(0x69C70C)
            self.assertEqual(1, returning)

    def test_azrael_comes_from_the_red_eye(self):
        floor = self.floor(7)
        target, m = floor.target, floor.target.machine
        x, y = 18, 4
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 7))
        objects = [obj["type"] for obj in maze["objects"] if (obj["x"], obj["y"]) == (x, y)]
        for i, kind in enumerate(objects, 1):
            record = 0x695210 + i * 0x30
            m.write16(record, kind)
            m.write16(record + 0x10, i + 1 if i < len(objects) else 0xFFFF)
        m.write16(floor.cell(x, y) + 17, 1)
        sk_gates._stand(floor, x, y, 0)
        m.write16(0x650DE8, y)
        m.write16(0x650DEA, x)
        m.stub(0x41A833, "eye_sound", lambda _: 0, "statue presentation")
        result = target.call(0x48E838, 1, stops=(0x42DCBC,))
        self.assertEqual(("stopped", 0x42DCBC, 181), (result.status, result.stop, result.registers["eax"]), result.detail)

    def test_palace_key_turns_only_the_matching_lock(self):
        floor = self.floor(13)
        m = floor.target.machine
        lock = floor.cell(13, 17) + 9
        for item, expected in ((156, 0xFFFF), (173, 1)):
            m.write16(lock, 0xFFFF)
            saved = sk_gates.carry(floor, (item,))
            result = floor.target.call(0x45A433, 173, 17, 13)
            self.assertEqual("returned", result.status, result.detail)
            self.assertEqual(expected, m.u16(lock))
            m.undo(result)
            sk_gates._put_back(m, saved)


class FinaleTransitionTests(CampaignFixture):
    def test_shadowking_script_hands_over_the_two_original_orbs(self):
        floor = self.floor(20)
        target, m = floor.target, floor.target.machine
        actor, script = self.script(floor, "KING_SPC.MMS", 49, 0, group=20)
        definition = 0x4F0E26 + 49 * 0x52
        m.write16(definition + 0x29, len(sk_maps.read_resource(GAME, 20, "KING_SPC.MMS")))
        m.write32(definition + 0x2B, script)
        m.write32(definition + 0x2F, target.allocate(0x200))
        m.write32(actor + 0x54, target.allocate(0x200))
        definitions = sk_maps.read_resource(GAME, 24, "OBJTYPE.DEF")
        definitions_va = target.allocate(len(definitions))
        m.write(definitions_va, definitions)
        m.write32(0x69A170, definitions_va)
        for offset, value in ((0x10, 10), (0x12, 5), (0x32, 6), (0x36, 5), (0x46, 200), (0x3E, -1)):
            m.write16(actor + offset, value)
        for index in range(1, 104):
            m.write16(actor + index * 0x111, -1)
        m.write(sk_gates.ITEMS, (b"\xff\xff" + bytes(sk_gates.ITEM_SIZE - 2)) * 2000)
        for index, kind in ((5, 186), (6, 180)):
            record = sk_gates.ITEMS + index * sk_gates.ITEM_SIZE
            for offset, value in ((0, kind), (0xA, -3), (0xC, 3 if index == 6 else -3),
                                  (0x16, 5 if index == 6 else -100), (0x18, 6 if index == 5 else -100)):
                m.write16(record + offset, value)
        center = floor.cell(5, 10)
        for offset, value in ((11, 3), (13, -100), (15, 0)):
            m.write16(center + offset, value)
        sk_gates.carry(floor, ())
        sk_gates._stand(floor, 5, 9, 2)
        m.write16(0x650D4E, -1)
        for address in (0x48C984, 0x4848C6, 0x46E030):
            m.stub(address, "encounter_art", lambda _: 0, "presentation and sound")
        for phase, action in ((1, 0xFFFF), (3, 0xF9FB)):
            talk = target.call(0x483AF0, 0)
            self.assertEqual(("returned", phase, action),
                             (talk.status, m.u16(actor + 2), m.u16(actor + 0x3E)), talk.detail)
        handover = target.call(0x43CD66, 0, stops=(0x43D605,))
        self.assertEqual(("stopped", 6, 0xFF9C),
                         (handover.status, m.u16(center + 13), m.u16(actor + 0x36)), handover.detail)
        self.assertEqual(5, m.u16(sk_gates.ITEMS + 6 * sk_gates.ITEM_SIZE + 0x18))
        for index, kind, other in ((5, 186, 180), (6, 180, 186)):
            self.assertEqual("returned", target.call(0x46D540, index, 10, 5).status)
            self.assertEqual("returned", target.call(0x42DC7A, index).status)
            self.assertEqual(1, target.call(0x45B0D8, kind).registers["eax"])
            self.assertEqual(int(index == 6), target.call(0x45B0D8, other).registers["eax"])
            if index == 5:
                m.write16(sk_gates.HAND, -5)
                m.write16(sk_gates.BACKPACK, 5)
                m.write16(sk_gates.ITEMS + 5 * sk_gates.ITEM_SIZE + sk_gates.ITEM_NEXT, -4)

    def test_fourth_symbol_event_changes_the_original_shadowking_phase(self):
        floor = self.floor(20)
        target, m = floor.target, floor.target.machine
        actor, script = self.script(floor, "KING_SPC.MMS", 49, 0, group=20)
        definition = 0x4F0E26 + 49 * 0x52
        m.write16(definition + 0x29, len(sk_maps.read_resource(GAME, 20, "KING_SPC.MMS")))
        m.write32(definition + 0x2B, script)
        m.write32(definition + 0x2F, target.allocate(0x200))
        m.write32(actor + 0x54, m.u32(0x69A16C))
        for offset, value in ((0x10, 10), (0x12, 5), (0x46, 200), (0x3E, -1)):
            m.write16(actor + offset, value)
        for index in range(1, 104):
            m.write16(actor + index * 0x111, -1)
        sk_gates._stand(floor, 5, 9, 2)
        armed = target.call(0x483570, 2, 49, -1, -1, 0x47)
        self.assertEqual(("returned", 10, 0xFFDA), (armed.status, m.u16(actor + 2), m.u16(actor + 0x3E)), armed.detail)

    def test_final_portal_checks_the_nine_orbs_and_latches(self):
        floor = self.floor(20)
        m = floor.target.machine
        for address in (0x45C173, 0x431B44, 0x4991F3):
            m.stub(address, "portal_services", lambda _: 0, "portal effects and speech")
        orbs = tuple(range(178, 187))
        arrival = {"x": 8, "y": 9, "dir": 0, "level": 22}
        self.assertEqual(arrival, sk_gates.warp(floor, 5, 14, 2, orbs))
        self.assertIsNone(sk_gates.warp(floor, 5, 14, 2, orbs[:-1]))
        self.assertIsNone(sk_gates.warp(floor, 5, 14, 0, orbs))
        m.write16(floor.cell(5, 14) + 9, 1)
        self.assertIsNone(sk_gates.warp(floor, 5, 14, 2, orbs))
        m.write16(floor.cell(2, 2) + 9, 1)
        self.assertEqual(arrival, sk_gates.warp(floor, 5, 14, 2, orbs))

    def test_three_symbols_arm_the_cage_and_the_fourth_traps_khull(self):
        self.place_four_symbols(capture=True)

    def test_premature_fourth_releases_symbols_again(self):
        self.place_four_symbols(capture=False)

    def place_four_symbols(self, *, capture):
        floor = self.floor(20)
        target, m = floor.target, floor.target.machine
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 20))
        definitions = sk_maps.read_resource(GAME, 24, "OBJTYPE.DEF")
        definitions_va = target.allocate(len(definitions))
        m.write(definitions_va, definitions)
        m.write32(0x69A170, definitions_va)
        m.write(sk_gates.ITEMS, (b"\xff\xff" + bytes(sk_gates.ITEM_SIZE - 2)) * 2000)
        carried = next(a["carried"] for a in maze["monsters"] if (a["record"][2], a["record"][1]) == (5, 10))
        self.assertEqual({180, 186}, {item[0] for item in carried})
        actor, script = self.script(floor, "KING_SPC.MMS", 49, 0, group=20)
        for address, pop in ((0x483570, 4), (0x49CD48, 0), (0x4A6B90, 0), (0x472F84, 0)):
            m.stub(address, "cage_effect", lambda _: 0, "presentation around the cage sequence", pop=pop)
        pedestals = ((6, 10, 1, -4, 0, 232), (5, 11, 0, 0, 4, 233), (4, 10, 3, 4, 0, 234), (5, 9, 2, 0, -4, 235))
        center, latch = floor.cell(5, 10), floor.cell(2, 2) + 9
        for i, (x, y, facing, dx, dy, symbol) in enumerate(pedestals):
            kinds = [o["type"] for o in maze["objects"] if (o["x"], o["y"]) == (x, y)]
            first = i * 8 + 1
            for j, kind in enumerate(kinds, first):
                record = 0x695210 + j * 0x30
                m.write16(record, kind)
                m.write16(record + 0x10, j + 1 if j + 1 < first + len(kinds) else 0xFFFF)
            m.write16(floor.cell(x, y) + 17, first)
            sk_gates._stand(floor, x, y, facing)
            m.write16(0x69C442, dx)
            m.write16(0x69C444, dy)
            item = sk_gates.ITEMS + 5 * sk_gates.ITEM_SIZE
            for offset, value in ((0, symbol), (6, y), (8, x), (0x16, -1), (0x18, -1)):
                m.write16(item + offset, value)
            m.write16(0x69C42E, 5)
            m.write16(floor.cell(x, y) + 13, 5)
            if i == 3 and capture:
                m.write16(actor + 0x2C, 0)
                m.write32(0x650D1C, script + 613)
                active = target.call(0x47D570, stops=(0x47F084,))
                self.assertEqual(("stopped", 1), (active.status, m.u16(actor + 0x2C)), active.detail)
                m.write16(center + 15, 0)
            placed = target.call(floor.callback(floor.cells[y][x]["code"]), 0x18)
            self.assertEqual("returned", placed.status, placed.detail)
            self.assertEqual((min(3, i + 1), i == 3, 0xFFFF), (m.u16(center + 11), m.u16(latch), m.u16(item)))
        if capture:
            movie = target.call(floor.callback(511), 1, stops=(0x46A580,))
            self.assertEqual(("stopped", 21, 1), (movie.status, movie.registers["eax"], m.u16(0x69C692)), movie.detail)
            return

        reset = target.call(floor.callback(511), 1)
        self.assertEqual(("returned", 0, 0, 1), (reset.status, m.u16(center + 11), m.u16(0x69C692), m.u16(latch)), reset.detail)
        for _ in range(4):
            kind = m.u16(0x69C1CA)
            run = target.call(0x475220)
            self.assertEqual("returned", run.status, (run.detail, kind))
            if kind == 13:
                break
        self.assertEqual(13, kind)
        self.assertEqual(1, m.u16(0x69B51C + 7 * 2))
        for timer in (7, 6):
            self.assertEqual(1, m.u16(0x69B51C + timer * 2))
            self.assertEqual((5, 10), (m.u16(0x69A1CC + timer * 2), m.u16(0x69A1B8 + timer * 2)))
            for _ in range(11):
                tick = target.call(0x42DF39, timer)
                self.assertEqual("returned", tick.status, tick.detail)
                if not m.u16(0x69B51C + timer * 2):
                    break
            self.assertEqual(0, m.u16(0x69B51C + timer * 2))
        released = set()
        for x, y, *_ in pedestals:
            item = m.u16(floor.cell(x, y) + 13)
            self.assertLess(item, 2000)
            released.add(m.u16(sk_gates.ITEMS + item * sk_gates.ITEM_SIZE))
        self.assertEqual({232, 233, 234, 235}, released)

    def test_final_altar_uses_ordered_placements_and_queues_the_ending(self):
        floor = self.floor(22)
        target = floor.target
        m = target.machine
        stack, count, ending = 0x69C2D8, 0x69C6D8, 0x69CAF7
        for address in (0x48C984, 0x41A833, 0x4259B5, 0x42DC48, 0x42DBDC, 0x475139, 0x425AAB, 0x46E030, 0x485537, 0x46FE57):
            m.stub(address, "altar_services", lambda _: 0, "presentation and sound")
        sk_gates._stand(floor, 8, 9, 0)
        callback = floor.callback(527)
        record = sk_gates.ITEMS + 5 * sk_gates.ITEM_SIZE

        def place(kind):
            m.write16(sk_gates.HAND, 5)
            m.write16(record, kind)
            result = target.call(callback, 0x45)
            self.assertEqual("returned", result.status, result.detail)
            self.assertEqual(0xFFFF, m.u16(record))
            self.assertEqual(0xFFFB, m.u16(sk_gates.HAND))

        place(178)
        place(181)
        self.assertEqual((2, 0), (m.u16(count), m.read(ending, 1)[0]))
        m.write16(sk_gates.ITEMS, 0xFFFF)
        result = target.call(callback, 0x46)
        self.assertEqual("returned", result.status, result.detail)
        self.assertEqual((1, 181, 0xFFFF), (m.u16(count), m.u16(sk_gates.ITEMS), m.u16(stack + 2)))

        saved = []

        def write_save(machine):
            saved.append(machine.read(machine.reg("eax"), machine.reg("edx")))
            return 1

        def read_save(machine):
            machine.write(machine.reg("eax"), saved.pop(0))
            return 1

        m.stub(0x430B84, "write_save", write_save, "save bytes kept in memory")
        m.stub(0x430AF8, "read_save", read_save, "save bytes restored from memory")
        write = target.call(0x44BF02, stops=(0x44BF36,))
        self.assertEqual("stopped", write.status, write.detail)
        self.assertEqual([18, 2], [len(data) for data in saved])
        reset = target.call(0x499F72, registers={"ebx": 0}, stops=(0x499F8D,))
        self.assertEqual("stopped", reset.status, reset.detail)
        self.assertEqual((0, 0xFFFF), (m.u16(count), m.u16(stack)))
        read = target.call(0x44C8C1, stops=(0x44C8E3,))
        self.assertEqual("stopped", read.status, read.detail)
        self.assertEqual((1, 178), (m.u16(count), m.u16(stack)))

        for kind in (179, 180, 181, 182, 183, 184, 186):
            place(kind)
            self.assertEqual(0, m.read(ending, 1)[0])
        place(185)
        self.assertEqual((9, 1), (m.u16(count), m.read(ending, 1)[0]))
        launch = target.call(0x4752F6, target.allocate(2), stops=(0x46A560,))
        self.assertEqual("stopped", launch.status, launch.detail)
        self.assertEqual(11, launch.registers["eax"])


ANKH, CIRC, CRES, CROS = 232, 233, 234, 235
ANKH_CREATION = (0x447D44, 0x447D88)  # level13a's init on the first visit (0x44D2F1 answered 0 at 0x447A45)


@unittest.skipUnless(os.path.isfile(EXE), "the installed game is not here")
class TowerTests(unittest.TestCase):
    """level13a-c: the ankh level13a's init creates, the warps of src/runtime/gates.c (k_warps) and level13a's pushed walls."""

    @classmethod
    def setUpClass(cls):
        snapshot = capture()
        if not snapshot:
            raise unittest.SkipTest("no scene capture (STONEKEEP_SCENE_CAPTURES)")
        cls.floors = {level: sk_gates.floor_of(snapshot, level, EXE, GAME) for level in (17, 18, 19)}
        import objective_regions
        cls.warps = [warp for warp in objective_regions.warps() if warp[0] in cls.floors and warp[5] != 16]
        cls.types = {"ANKH": ANKH, "CIRC": CIRC, "CRES": CRES, "CROS": CROS}

    def test_the_ankh_is_created_at_6_4(self):
        floor = self.floors[17]
        result = floor.target.call(ANKH_CREATION[0], stops=(ANKH_CREATION[1],))
        try:
            self.assertEqual("stopped", result.status, result.detail)
            record = sk_gates.ITEMS + result.registers["esi"]
            machine = floor.target.machine
            self.assertEqual((ANKH, 4, 6), (machine.u16(record), machine.u16(record + 6), machine.u16(record + 8)))
        finally:
            floor.target.machine.undo(result)

    def test_each_warp_moves_the_party_where_the_table_says(self):
        self.assertEqual(11, len(self.warps))
        for level, x, y, d, items, to, tx, ty, td in self.warps:
            floor, row = self.floors[level], (level, x, y, d)
            expected = {"level": to, "x": tx, "y": ty, "dir": td}
            if items:
                kinds = [self.types[i] for i in items]
                self.assertEqual(expected, sk_gates.warp(floor, x, y, d, kinds), row)
                self.assertIsNone(sk_gates.warp(floor, x, y, d, kinds[:-1]), (row, "without the last item"))
            else:
                self.assertEqual(expected, sk_gates.push_and_enter(floor, x, y, d), row)
                self.assertIsNone(sk_gates.push_and_enter(floor, x, y, d, push=False), (row, "a step not armed by the push"))

    def test_the_level13a_passages_are_walked_through(self):
        floor = self.floors[17]
        rows = [p for p in __import__("objective_regions").passages() if p[0] == 17]
        self.assertEqual(17, len(rows))
        for _, x, y, d in rows:
            crossed, before, after = sk_gates.passage(floor, x, y, d)
            self.assertTrue(crossed, (x, y, d))
            self.assertEqual(before, after, (x, y, d))

    def test_the_level13a_handler_is_a_bare_return(self):
        floor = self.floors[17]
        handler = floor.target.machine.u32(0x699DDC)
        self.assertEqual(b"\xc3", floor.target.machine.read(handler, 1))

    def test_the_symbols_are_reached_only_by_the_warps(self):
        import objective_regions
        found = {name: (level, arrivals) for name, level, arrivals, _ in
                 objective_regions.verdicts(GAME, objective_regions.passages())}
        acted = {name: (level, arrivals) for name, level, arrivals, _ in
                 objective_regions.verdicts(GAME, objective_regions.passages(), actions=True)}
        for name in ("tower2.cross", "tower3.circle", "ice.helion_orb"):
            self.assertEqual([], found[name][1], name)
            self.assertTrue(acted[name][1], name)
        self.assertEqual([(10, 7)], acted["tower3.circle"][1], "only where the crescent's warp arrives")
        self.assertTrue(found["tower1.ankh"][1], "the ankh's cell is walked to through level13a's pushed walls")


if __name__ == "__main__":
    unittest.main()
