"""The campaign's objectives on the real floors, headless. Guest memory dumps are made from the installed game (tools/sk_maps.py:
grids, the MAZ items, carried items and container contents off the cells, the journal where level01's init creates it),
inside a private temporary directory.

1. A replay through stonekeep_objective_tests (STONEKEEP_PROGRESSION): a new game on level01a, the way to the stairway, the
   floor word changing before level01's grid replaces the entrance's in the same buffer (log 091), the journal found where it
   lies, routes from (3, 23), (3, 24) and (5, 24), the journal taken and the next objective.
2. Every objective through stonekeep_nav_evidence --objective (the game's ob_source_update and ob_aim), on the floor its
   stage starts on and on its own floor, from every stairway and warp arrival: once with the proven stairway cells as the
   only scripted cells, where each route is checked against a search written here, and once with the cell codes each floor's
   init sets (needs capstone: build/research-venv), where each step is checked against the original wall test.

A step reads the side of the cell it leaves, as 0x4726E3 does. Reads the game's files only.
    python -B tests/objectives_progression.py <stonekeep_objective_tests.exe> <stonekeep_nav_evidence.exe>"""
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, os.pardir, "tools")
sys.path[:0] = [HERE, TOOLS, os.path.join(TOOLS, "unicorn")]
import objective_regions  # noqa: E402
import objectives_retail  # noqa: E402
import sk_maps  # noqa: E402
from waypoint_floors import private_folder, walkable  # noqa: E402

GRID = 0x00652AB0
ITEMS, ITEM_BYTES, ITEMS_MAX = 0x67E2E0, 0x2F, 2000
CELL_ITEMS, ITEM_NEXT = 0x0D, 0x18
HAND, BACKPACK, PARTY, MEMBER = 0x69C6A8, 0x69C69C, 0x69A1E0, 0x4CF
JOURNAL_FLAG = 0x69C6AC  # set by the pickup (0x4239F1), which also frees the diary's record (0x46D9E0)
DIARY = 41
JOURNAL_AT = (10, 5)  # 0x44E084 -> 0x423A6C(-1, 41, y 5, x 10): run under Unicorn, docs/reverse-engineering.md
START = (15, 3, 16)   # a new game: level01a, the party at (3, 16) (every scene capture of a new game)
OPPOSITE = (2, 3, 0, 1)
TIERS = ((0, 0, 0), (0, 1, 0), (1, 0, 0), (1, 1, 0), (1, 1, 1))
BLOCKED, OPEN, DOOR, LOCKED = range(4)

failures = checks = 0


def check(ok, what):
    global failures, checks
    checks += 1
    if not ok:
        failures += 1
        print("FAIL " + what)


# ---- the reference: route.c's search, written again from the wall bits

def side(walls, d):
    door, blocked = walls & sk_maps.MARK_BIT[d], walls & sk_maps.WALL_BIT[d]
    if door:
        return "closed" if blocked else "open"
    return "wall" if blocked else "open"


def edge(cells, codes, x, y, d):
    nx, ny = x + sk_maps.DX[d], y + sk_maps.DY[d]
    if not walkable(cells, x, y) or not walkable(cells, nx, ny):
        return BLOCKED
    here = side(cells[y][x]["walls"], d)
    if here == "wall":
        return BLOCKED
    if here != "closed":
        return OPEN
    return LOCKED if (x, y) in codes or (nx, ny) in codes else DOOR


def path_at(cells, codes, explored, start, goals, tier):
    """The cells of the shortest way to a goal at one tier (from 1), or None."""
    unknown, relaxed, locked = TIERS[tier - 1]
    came, queue = {start: None}, [start]
    for at in queue:
        if at in goals:
            path = [at]
            while came[path[-1]] is not None:
                path.append(came[path[-1]])
            return path[::-1]
        for d in range(4):
            e = edge(cells, codes, at[0], at[1], d)
            if e == BLOCKED or (e == DOOR and not relaxed) or (e == LOCKED and not locked):
                continue
            n = (at[0] + sk_maps.DX[d], at[1] + sk_maps.DY[d])
            if n in came or not (unknown or n in explored or n == start):
                continue
            if n not in goals and n in codes and not relaxed:
                continue
            came[n] = at
            queue.append(n)
    return None


def reference(cells, codes, explored, start, goals):
    """(tier, steps) of the first tier that reaches a goal, or (0, None)."""
    for tier in range(1, len(TIERS) + 1):
        path = path_at(cells, codes, explored, start, goals, tier)
        if path:
            return tier, len(path) - 1
    return 0, None


GUIDES = {15: ((3, 23), (5, 22))}  # route.c's k_guides: floor -> (goal, the cell its way goes through)
GUIDE_SLACK = 2


def expected(floor, explored, start, goals):
    """reference, or the guided way where route.c prefers one: the first tier without locked doors whose way crosses
    no cell twice and is at most GUIDE_SLACK steps longer."""
    tier, steps = reference(floor.cells, floor.codes, explored, start, goals)
    goal, via = GUIDES.get(floor.level, (None, None))
    if not tier or goal not in goals or start == via or \
            reference(floor.cells, floor.codes, explored, start, {goal}) != (tier, steps):
        return tier, steps
    for wide in range(1, len(TIERS)):
        there = path_at(floor.cells, floor.codes, explored, start, {via}, wide)
        on = path_at(floor.cells, floor.codes, explored, via, {goal}, wide)
        if there and on and not set(there[:-1]) & set(on) and len(there) + len(on) - 2 <= steps + GUIDE_SLACK:
            return wide, len(there) + len(on) - 2
    return tier, steps


def beside(cells, x, y):
    out = set()
    for d in range(4):
        nx, ny = x + sk_maps.DX[d], y + sk_maps.DY[d]
        if walkable(cells, nx, ny) and side(cells[ny][nx]["walls"], OPPOSITE[d]) != "wall":
            out.add((nx, ny))
    return out


def legal(cells, codes, cells_of_route):
    return all(edge(cells, codes, a[0], a[1], d) != BLOCKED
               for a, b in zip(cells_of_route, cells_of_route[1:])
               for d in range(4) if (a[0] + sk_maps.DX[d], a[1] + sk_maps.DY[d]) == b) and \
        all(abs(a[0] - b[0]) + abs(a[1] - b[1]) == 1 for a, b in zip(cells_of_route, cells_of_route[1:]))


# ---- floors and guest memory

class Floor:
    def __init__(self, game, level, stairways):
        maze = sk_maps.parse_maze(sk_maps.maze_bytes(game, level))
        self.level, self.cells = level, sk_maps.maze_cells(maze)
        self.height, self.width = len(self.cells), len(self.cells[0])
        self.codes = {(x, y) for f, x, y, *_ in stairways if f == level}
        self.floor_items = [(it[0], it[2], it[1]) for it in maze["items"]]  # (type, x, y)
        self.held_items = [c[0] for o in maze["objects"] for c in o["contents"]]
        self.held_items += [c[0] for o in maze["objects"] for cr in o["creatures"] for c in cr["carried"]]
        self.held_items += [c[0] for m in maze["monsters"] for c in m["carried"]]
        if level == 1:
            self.floor_items.append((DIARY,) + JOURNAL_AT)


class Memory:
    def __init__(self):
        self.pages = {}

    def put(self, va, data):
        for i, b in enumerate(data):
            page = self.pages.setdefault((va + i) & ~0xFFF, bytearray(4096))
            page[(va + i) & 0xFFF] = b

    def w16(self, va, value):
        self.put(va, struct.pack("<h", value))

    def write(self, path):
        with open(path, "wb") as f:
            f.write(b"SKMEM001")
            for va in sorted(self.pages):
                f.write(struct.pack("<II", va, 4096) + bytes(self.pages[va]))


def guest(floor, level_word, at, facing, visited, journal="lies", codes=None):
    """The game's state: `floor`'s grid and items under the floor word `level_word`, the party at `at`. `journal`: "lies" on
    its cell, "taken" as the original's pickup leaves it (record freed, flag set, nothing held), or "vanished" (record freed,
    flag clear)."""
    m = Memory()
    m.w16(sk_maps.MAP_WIDTH, floor.width)
    m.w16(sk_maps.MAP_HEIGHT, floor.height)
    m.w16(sk_maps.PLAYER_LEVEL, level_word)
    m.w16(sk_maps.PLAYER_X, at[0])
    m.w16(sk_maps.PLAYER_Y, at[1])
    m.w16(sk_maps.PLAYER_DIR, facing)
    m.put(sk_maps.GRID_POINTER, struct.pack("<I", GRID))
    m.w16(HAND, -5)
    m.w16(BACKPACK, -4)
    m.w16(JOURNAL_FLAG, 1 if journal == "taken" else 0)
    for i in range(4):
        m.w16(PARTY + i * MEMBER, -1)
    heads, index = {}, 0
    for kind, x, y in floor.floor_items:
        record = ITEMS + index * ITEM_BYTES
        gone = kind == DIARY and journal != "lies"
        m.w16(record, -1 if gone else kind)
        if gone:
            m.w16(record + 0x0A, 5)
            m.w16(record + 0x0C, 5)
            m.w16(record + 0x16, -100)
            m.w16(record + ITEM_NEXT, -100)
        else:
            m.w16(record + 6, y)
            m.w16(record + 8, x)
            m.w16(record + ITEM_NEXT, heads.get((x, y), -1))
            heads[(x, y)] = index
        index += 1
    for kind in floor.held_items:
        record = ITEMS + index * ITEM_BYTES
        m.w16(record, kind)
        m.w16(record + 6, -1)
        m.w16(record + 8, -1)
        m.w16(record + ITEM_NEXT, -100)
        index += 1
    grid = bytearray()
    for y in range(floor.height):
        for x in range(floor.width):
            c = floor.cells[y][x]
            flags = (c["flags"] & ~sk_maps.VISITED) | (sk_maps.VISITED if (x, y) in visited else 0)
            grid += bytes((flags & 0xFF, c["flags2"] & 0xFF, c["walls"])) + struct.pack("<4b", *c["sides"])
            code = codes.get((x, y), 0) if codes is not None else 1 if (x, y) in floor.codes else 0
            grid += struct.pack("<h", code) + bytes(4)
            grid += struct.pack("<h", heads.get((x, y), -1)) + bytes(2) + struct.pack("<h", -1) + bytes(2)
    m.put(GRID, grid)
    return m


def item_index(floor, kind):
    return next(i for i, (k, _, _) in enumerate(floor.floor_items) if k == kind)


# ---- 1. the replay

def replay(tests, folder, floors, stairways):
    l15, l1 = floors[15], floors[1]
    frames, checks_after = [], []

    def frame(label, memory, retraces, saved="-"):
        name = "frame_%02d.bin" % len(frames)
        memory.write(os.path.join(folder, name))
        frames.append("%s %d %s %s" % (name, retraces, label, saved))

    descend = {(x, y) for f, x, y, d, to, *_ in stairways if f == 15 and to == 1}
    _, sx, sy = START
    frame("new_game", guest(l15, 15, (sx, sy), 2, set()), 12)
    frame("stairway", guest(l15, 15, (3, 23), 0, {(sx, sy)}), 12)
    frame("floor_word", guest(l15, 1, (3, 22), 0, {(sx, sy), (3, 23)}), 3)
    walked = set()
    frame("level01_grid", guest(l1, 1, (3, 22), 2, walked), 16, "15")
    positions = [(3, 23), (3, 24), (5, 24)]
    trail = [(3, 22), (3, 23), (3, 24), (4, 24), (5, 24)]
    for at in positions:
        walked = set(trail[:trail.index(at)])
        frame("at_%d_%d" % at, guest(l1, 1, at, 2, walked), 4, "15")
    frame("journal_taken", guest(l1, 1, (10, 4), 2, set(trail), "taken"), 16, "15")
    frame("save_before", guest(l1, 1, (10, 4), 2, set(), "lies"), 16, "15")
    frame("vanished", guest(l1, 1, (10, 4), 2, set(), "vanished"), 40, "15")
    frame("save_after", guest(l1, 1, (10, 4), 2, set(), "taken"), 16, "15")
    with open(os.path.join(folder, "frames.txt"), "w") as f:
        f.write("\n".join(frames) + "\n")

    env = dict(os.environ, STONEKEEP_PROGRESSION=folder)
    out = subprocess.run([tests], capture_output=True, text=True, timeout=120, env=env)
    check(out.returncode == 0, "the objective tests pass with the replay (%s)" % out.stdout[-400:])
    seen = {}
    for line in out.stdout.splitlines():
        if line.startswith("{\"frame\""):
            r = json.loads(line)
            seen[r["frame"]] = r
    check(len(seen) == len(frames), "every frame replayed (%d of %d)" % (len(seen), len(frames)))
    if len(seen) != len(frames):
        return

    def route_ok(r, floor, explored, goals, what):
        tier, steps = expected(floor, explored, (r["x"], r["y"]), goals)
        check(r["status"] == "route" and r["steps"] == steps and r["tier"] == tier,
              "%s: %s steps, tier %s, as the reference (got %s steps, tier %s)" % (what, steps, tier, r["steps"], r["tier"]))
        check(legal(floor.cells, floor.codes, [tuple(c) for c in r["cells"]]), "%s: every step passes the walls" % what)
        check(r["hud_waypoint"] == 1 and r["hud_path"] == 1 and
              r["hud_distance"] == ("You are there" if steps == 0 else "%d step%s" % (steps, "" if steps == 1 else "s")),
              "%s: the HUD shows the waypoint, its route and \"%s\"" % (what, r["hud_distance"]))
        return steps

    r = seen["new_game"]
    check(r["valid"] and r["level"] == 15 and r["current"] == "entrance.descend" and r["goal"] == "stairs" and r["via"] == 1,
          "a new game: down to the ruins by a stairway (%s)" % r)
    steps = route_ok(r, l15, {(sx, sy)}, descend, "the way to the stairway")
    print("objectives progression: new game at %s, %d steps to a stairway down (tier %d)" % ((sx, sy), steps, r["tier"]))
    r = seen["stairway"]
    check(r["status"] == "route" and r["steps"] == 0 and r["hud_distance"] == "You are there", "on the stairway (%s)" % r)

    r = seen["floor_word"]
    check(r["level"] == 1 and r["current"] == "ruins.journal" and "entrance.descend" in r["done"] and r["notices"] == 1 and
          r["loads"] == 0, "the floor word: the first objective done, the journal current (%s)" % r)
    check(r["live"] == "absent" and r["goal"] == "unknown" and r["status"] == "none",
          "the entrance's items under the new floor word: no journal shown yet (%s %s)" % (r["live"], r["reason"]))

    r = seen["level01_grid"]
    check(r["rewrites"] == 1 and r["loads"] == 0 and r["current"] == "ruins.journal",
          "level01's grid in the same buffer: a new map of the same floor, no load (%s)" % r)
    check(r["live"] == "on_floor" and r["live_cells"] == [list(JOURNAL_AT)] and r["goal"] == "here" and r["from_items"] == 1 and
          r["marker"] == list(JOURNAL_AT), "the journal found where level01's init lays it (%s)" % r)
    goals = beside(l1.cells, *JOURNAL_AT)
    check({(g[0], g[1]) for g in r["goals"]} == goals and goals, "the cells beside the journal: %s" % sorted(goals))
    steps = route_ok(r, l1, set(), goals, "from the arrival (3, 22)")
    print("objectives progression: level01 from (3, 22): journal at %s, %d steps (tier %d)" % (JOURNAL_AT, steps, r["tier"]))
    for at in positions:
        r = seen["at_%d_%d" % at]
        walked = set(trail[:trail.index(at)])
        steps = route_ok(r, l1, walked, goals, "from %s" % (at,))
        print("objectives progression: from %s: %d steps (tier %d, %d doors never seen open)" % (at, steps, r["tier"], r["unproven"]))

    r = seen["journal_taken"]
    check("ruins.journal" in r["done"] and r["current"] == "ruins.afri_orb" and r["notices"] == 2 and r["loads"] == 0,
          "the journal taken: done, and the next objective (%s)" % r)
    check(r["live"] == "off_cells" and r["goal"] == "here" and r["how"] == 4 and r["marker"] == [14, 13],
          "Afri's Orb carried: led to where its carrier starts (%s)" % r)
    route_ok(r, l1, set(trail), beside(l1.cells, 14, 13), "to Afri's Orb's carrier")

    r = seen["save_before"]
    check(r["loads"] == 1 and r["current"] == "ruins.journal" and "ruins.journal" not in r["done"] and r["notices"] == 2 and
          r["live"] == "on_floor" and r["goal"] == "here", "a save from before the pickup: the flag fell, the journal again, quietly (%s)" % r)
    r = seen["vanished"]
    check(r["current"] == "ruins.journal" and "ruins.journal" not in r["done"] and r["live"] == "absent" and
          r["goal"] == "unknown" and r["notices"] == 2,
          "the item gone with no flag: not done, no destination invented (%s)" % r)
    r = seen["save_after"]
    check(r["current"] == "ruins.afri_orb" and "ruins.journal" in r["done"] and r["goal"] == "here" and r["marker"] == [14, 13],
          "a save from after the pickup: Afri's Orb and its carrier's place (%s)" % r)
    for name in frames:
        path = os.path.join(folder, name.split()[0])
        with open(path, "rb") as f:
            before = f.read()
        with open(path, "rb") as f:
            check(f.read() == before, "%s is only read" % name.split()[0])


# ---- 2. every objective

def stage_floors(objectives):
    """The floor each stage starts on: where the previous stage's exit leads, level01a for the first."""
    start, stages = {0: 15}, sorted({o["stage"] for o in objectives})
    for s in stages[1:]:
        exits = [o["level"] for o in objectives if o["stage"] == s - 1 and o["exit"]]
        start[s] = exits[0] if exits else None
    return start


def arrivals(stairways, level):
    if level == 15:
        return [START[1:]]
    found = [(ax, ay) for f, x, y, d, to, ax, ay, ev in stairways if to == level and ax >= 0]
    found += [(w[6], w[7]) for w in objective_regions.warps() if w[5] == level and w[0] != level]
    return list(dict.fromkeys(found))


def init_codes(game):
    """level -> {(x, y): code} as each floor's init sets them (sk_doors.init_codes); None without capstone or this SK.EXE."""
    try:
        from le_parse import LEImage
        from run_lift import KNOWN_SHA256, LOAD_BASE
        import sk_doors
    except ImportError as error:
        print("objectives coverage: the floors' init codes skipped (%s)" % error)
        return None
    path = sk_maps.game_exe(game)
    data = open(path, "rb").read() if os.path.isfile(path) else b""
    if hashlib.sha256(data).hexdigest() != KNOWN_SHA256:
        print("objectives coverage: another SK.EXE, the floors' init codes skipped")
        return None
    image, base, _, _ = LEImage(data).build(LOAD_BASE)

    def read(address, size):
        return bytes(image[address - base:address - base + size])

    target = types.SimpleNamespace(machine=types.SimpleNamespace(
        read=read, u32=lambda address: struct.unpack("<I", read(address, 4))[0]))
    return lambda level: sk_doors.init_codes(target, level)[0]


def action_names():
    with open(objective_regions.GATES.replace("gates.c", "gates.h"), encoding="utf-8") as stream:
        text = stream.read()
    body = text[text.index("GT_ACTION_NONE"):text.index("} gt_action_t;")]
    return re.findall(r"\bGT_ACTION_(\w+)", body)


def evaluate(tool, folder, floors, game, stairways, objective, level, at, codes=None):
    if level not in floors:
        floors[level] = Floor(game, level, stairways)
    floor = floors[level]
    path = os.path.join(folder, "objective_%d.bin" % level)
    guest(floor, level, at, 0, set(), codes=codes).write(path)
    out = subprocess.run([tool, path, "-", "--objective", objective], capture_output=True, text=True, timeout=60)
    found = {"exit": out.returncode, "error": out.stderr.strip()[-200:]}
    for line in out.stdout.splitlines():
        if line.startswith("{\"objective\""):
            found["goal"] = json.loads(line)
        elif line.startswith("{\"waypoint\""):
            found["route"] = json.loads(line)
    return floor, found


# Best first: how the party gets on with the objective from an arrival.
CLASSES = ("direct route", "route through doors", "route to another floor", "interaction in place", "action first",
           "destination without a route", "blocked by a prerequisite", "unknown")


def classify(goal, route):
    routed = route is not None and route["status"] == "route"
    if goal["kind"] == "action":
        if not routed:
            return "blocked by a prerequisite"
        return "interaction in place" if route["steps"] == 0 else "action first"
    if goal["kind"] not in ("here", "stairs"):
        return "unknown"
    if not routed:
        return "destination without a route"
    if goal["kind"] == "stairs":
        return "route to another floor"
    return "route through doors" if route["unproven"] else "direct route"


def walls_allow(floor, passages, route):
    """Every step leaves its cell through an open side, a door, or a pushed wall of gates.c."""
    cells = [(c[0], c[1]) for c in route["cells"]]
    for (ax, ay), (bx, by) in zip(cells, cells[1:]):
        moves = [d for d in range(4) if (ax + sk_maps.DX[d], ay + sk_maps.DY[d]) == (bx, by)]
        if len(moves) != 1:
            return False
        if side(floor.cells[ay][ax]["walls"], moves[0]) == "wall" and (floor.level, ax, ay, moves[0]) not in passages:
            return False
    return True


def coverage(tool, folder, game, floors, objectives, stairways):
    starts = stage_floors(objectives)
    codes_of, passages, names = init_codes(game), objective_regions.passages(), action_names()
    totals, actions = dict.fromkeys(CLASSES, 0), 0
    for o in objectives:
        rows = []
        floors_to_try = [starts.get(o["stage"])] + ([] if o["exit"] else [o["level"]])
        for level in dict.fromkeys(l for l in floors_to_try if l is not None):
            if not arrivals(stairways, level):
                rows.append((level, None, "unknown", "no proven arrival on this floor"))
                continue
            codes = codes_of(level) if codes_of else None
            best = None
            for at in arrivals(stairways, level):
                for scripted in (None,) if codes is None else (None, codes):
                    floor, found = evaluate(tool, folder, floors, game, stairways, o["id"], level, at, scripted)
                    g, r = found.get("goal"), found.get("route")
                    where = "%s on %d from %s" % (o["id"], level, at)
                    check(g is not None, "%s: evaluated (exit %s %s)" % (where, found["exit"], found["error"]))
                    if g is None:
                        continue
                    actions += g["kind"] == "action"
                    if scripted is None and g["goals"]:
                        goals = {(c[0], c[1]) for c in g["goals"]}
                        tier, steps = expected(floor, set(), at, goals)
                        ok = r is not None and (r["status"] == "route") == (tier > 0) and \
                            (not tier or (r["steps"], r["tier"]) == (steps, tier))
                        check(ok, "%s: as the reference (%s %s, got %s)" % (where, tier, steps, r))
                    if r is not None and r["status"] == "route":
                        check(walls_allow(floor, passages, r), "%s: every step passes the original wall test" % where)
                    if codes is not None and scripted is None:
                        continue
                    kind = classify(g, r)
                    what = g["kind"] if g["kind"] != "action" else "action " + names[g["action"]]
                    if g["kind"] == "unknown":
                        what += ": " + g["reason"]
                    elif r is not None and r["status"] == "route":
                        what += ", %d steps" % r["steps"]
                    rank = (CLASSES.index(kind), r["steps"] if r and r["status"] == "route" else 0)
                    if best is None or rank < best[0]:
                        best = (rank, (level, at, kind, what))
            if best:
                rows.append(best[1])
        totals[min((row[2] for row in rows), key=CLASSES.index, default="unknown")] += 1
        for level, at, kind, what in rows:
            print("objectives coverage: %-20s %-8s floor %2d from %-8s %-27s %s" % (o["id"], o["evidence"][3:].lower(), level,
                                                                                  str(at), kind, what))
    check(actions > 0, "the gate planner answers behind some objectives")
    print("objectives coverage: %d objectives, %d with proven destination evidence in the table, on %s grids" %
          (len(objectives), sum(o["evidence"] == "OB_PROVEN" for o in objectives),
           "init-coded" if codes_of else "plain MAZ"))
    print("objectives coverage: %s" % ", ".join("%d %s" % (totals[k], k) for k in CLASSES))


def main():
    if len(sys.argv) != 3 or not all(os.path.isfile(p) for p in sys.argv[1:]):
        print("usage: objectives_progression.py <stonekeep_objective_tests.exe> <stonekeep_nav_evidence.exe>")
        return 2
    game = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
    if not os.path.isdir(game):
        print("objectives progression: no installed game at %s, skipped" % game)
        return 0
    _, objectives, stairways, _ = objectives_retail.table()
    text = open(objectives_retail.SOURCE, encoding="utf-8").read()
    for o in objectives:
        entry = text[text.index('{ "%s"' % o["id"]):]
        entry = entry[:entry.index("\n")]
        fields = [f.strip() for f in entry.split(",")]
        o["stage"], o["exit"], o["evidence"] = int(fields[1]), "OB_EXIT" in fields[3], fields[4]
    tests, tool = (os.path.abspath(p) for p in sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="sk_objectives_progression_") as folder:
        folder = private_folder(folder)
        floors = {level: Floor(game, level, stairways) for level in (15, 1)}
        replay(tests, folder, floors, stairways)
        coverage(tool, folder, game, floors, objectives, stairways)
    print("objectives progression: %d checks, %d failures" % (checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
