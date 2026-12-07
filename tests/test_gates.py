"""The gates, passages and warps of src/runtime/gates.c, proven from the game's own data and routines (headless, Unicorn only):
 - original routine executed: the forward step reads only the wall bit of the cell it leaves; each pushed wall is walked
   through from both sides and set again behind the party; the key lock on level02, the struck walls on level12 and every
   warp on level13a-c do what the tables say, and nothing without their item;
 - static data: the regions the objectives' places are in, joined only by those actions;
 - static inference: the tables in src/runtime/gates.c carry exactly what was executed.
Skipped without the installed game, a scene capture (STONEKEEP_SCENE_CAPTURES) or the research environment."""
import os
import re
import sys
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir)
sys.path[:0] = [os.path.join(ROOT, "tools"), os.path.join(ROOT, "tools", "unicorn")]

try:
    import sk_gates
    import sk_maps
except ImportError as error:
    raise unittest.SkipTest("use the research environment (tools/setup.ps1 -Research): %s" % error)

GAME = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
EXE = os.path.join(GAME, "SK.EXE")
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
        self.assertEqual({2, 3, 17}, {r[0] for r in rows}, "only floors whose level handler was read")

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
        self.assertEqual({(12,) + ICE + ("STRIKE", "0"), (12,) + HAMMER + ("STRIKE", "HAM3")}, rows)
        with open(SOURCE, encoding="utf-8") as stream:
            text = stream.read()
        self.assertIn("{ 12, 20, 27, HAM3, GT_SOURCE_CHEST }", text)
        self.assertIn("HAM3 = %d" % HAM3, text)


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
        cls.warps = objective_regions.warps()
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
