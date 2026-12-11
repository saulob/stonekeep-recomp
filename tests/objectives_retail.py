"""The objective table (src/runtime/objective_policy.c) against the installed game: every item type by its name in
OBJTYPE.DEF, every item an objective asks for where and as the floor's MAZ places it (FLOOR on the floor, CHEST in a
container, CARRIER carried by a creature starting there) with an open cell beside it to stand on, every stairway's cells
open on both floors, every floor entrance of the Save Editor on an open cell with a free view, and the floor file names as
SK.EXE's own table holds them. Reads the game's files only; skipped when
the game is not installed.
    python -B tests/objectives_retail.py"""
import os
import re
import struct
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir)
sys.path[:0] = [os.path.join(ROOT, "tools"), os.path.join(ROOT, "third_party", "pcrecomp", "tools", "le")]
import sk_maps  # noqa: E402

SOURCE = os.path.join(ROOT, "src", "runtime", "objective_policy.c")
ENTRIES = os.path.join(ROOT, "src", "runtime", "floor_entry.c")
GATES = os.path.join(ROOT, "src", "runtime", "gates.c")
LEVEL_NAME_TABLE, LEVEL_NAME_STRIDE = 0x4E5D44, 9
DIRECTIONS = {"N": 0, "W": 1, "S": 2, "E": 3}
OPPOSITE = (2, 3, 0, 1)
# The journal is not in the MAZ: level01's init creates it at (10, 5) (docs/reverse-engineering.md).
CREATED_BY_SCRIPT = {"ruins.journal", "palace.marif", "tower1.ankh"}

failures = checks = 0


def check(ok, what):
    global failures, checks
    checks += 1
    if not ok:
        failures += 1
        print("FAIL " + what)


def table():
    with open(SOURCE, encoding="utf-8") as stream:
        text = stream.read()
    types = {name: int(value) for name, value in re.findall(r"\bT_([A-Z0-9]+) = (\d+)", text)}
    body = text[text.index("k_objectives[] = {"):]
    body = body[:body.index("\n};")]
    objectives = []
    for entry in re.split(r"\n    \{ \"", body)[1:]:
        entry = " ".join(entry.split())
        ident = entry[:entry.index('"')]
        level = int(entry.split(", ")[2])
        tests = [(kind, [types[t.strip()[2:]] for t in args.split(",")]) for kind, args in re.findall(r"\b(HAS|ALL|LIES)\(([^)]*)\)", entry)]
        places = [(int(x), int(y), "STAND" if how == "FACE" else how) for how, x, y in
                  re.findall(r"\b(FLOOR|CREATED|CHEST|CARRIER|STAND|FACE)\((\d+), (\d+)(?:, [NWSE])?\)", entry)]
        objectives.append({"id": ident, "level": level, "tests": tests, "places": places})
    stairways = [(int(a), int(x), int(y), DIRECTIONS[d], int(b), int(ax), int(ay), ev) for a, x, y, d, b, ax, ay, ev in
                 re.findall(r"\{ (\d+), (\d+), (\d+), ([NWSE]), (\d+), (-?\d+), (-?\d+), (OB_\w+) \}", text)]
    files = re.search(r"k_floor_files\[NAV_LEVELS\] = \{(.*?)\};", text, re.S).group(1)
    return types, objectives, stairways, re.findall(r'"([a-z0-9_]+)"', files)


def floor_entries():
    """[(file, x, y, facing, arrive_x, arrive_y, arrive_facing)] of src/runtime/floor_entry.c, in floor index order; x is -1
    where a floor has no entrance."""
    with open(ENTRIES, encoding="utf-8") as stream:
        text = stream.read().replace("NO_ENTRY", "-1")
    return [(name, int(x), int(y), DIRECTIONS[d], int(ax), int(ay), DIRECTIONS[ad]) for name, x, y, d, ax, ay, ad in
            re.findall(r'\{ "([a-z0-9_]+)", (-?\d+), (-?\d+), ([NWSE]), (-?\d+), (-?\d+), ([NWSE]) \}', text)]


def warp_triggers():
    """{(level, x, y, facing)} of every proven warp of src/runtime/gates.c."""
    with open(GATES, encoding="utf-8") as stream:
        text = stream.read()
    body = text[text.index("k_warps[] = {"):]
    body = body[:body.index("\n};")]
    return {(int(a), int(x), int(y), DIRECTIONS[d]) for a, x, y, d in
            re.findall(r"\{ (\d+), (\d+), (\d+), ([NWSE]), \{[^}]*\}, \d+, \d+, \d+, [NWSE] \}", body)}


def reachable(cells, start):
    """The cells walked to from `start` a step at a time, through doors, as the original forward move allows."""
    seen, stack = {start}, [start]
    while stack:
        x, y = stack.pop()
        for d in range(4):
            wall = cells[y][x]["walls"]
            if wall & sk_maps.WALL_BIT[d] and not wall & sk_maps.MARK_BIT[d]:
                continue
            step = (x + sk_maps.DX[d], y + sk_maps.DY[d])
            if step not in seen and walkable(cells, *step):
                seen.add(step)
                stack.append(step)
    return seen


def placed(maze):
    """Every item type the MAZ puts on a cell, by how: {(x, y, "FLOOR" | "CHEST" | "CARRIER"): {type, ...}}."""
    at = {}
    for item in maze["items"]:
        at.setdefault((item[2], item[1], "FLOOR"), set()).add(item[0])
    for obj in maze["objects"]:
        for content in obj["contents"]:
            at.setdefault((obj["x"], obj["y"], "CHEST"), set()).add(content[0])
        for creature in obj["creatures"]:
            for carried in creature["carried"]:
                at.setdefault((obj["x"], obj["y"], "CARRIER"), set()).add(carried[0])
    for monster in maze["monsters"]:
        record = monster["record"]
        for carried in monster["carried"]:
            at.setdefault((record[2], record[1], "CARRIER"), set()).add(carried[0])
    return at


def walkable(cells, x, y):
    if not (0 <= y < len(cells) and 0 <= x < len(cells[0])):
        return False
    c = cells[y][x]
    return not c["flags"] & sk_maps.BOUNDARY and ((c["walls"] & 0x0F) != 0x0F or c["walls"] & 0xF0)


def beside(cells, x, y):
    """The open cells next to (x, y) not walled from it: where the party stands to reach it."""
    out = []
    for d in range(4):
        nx, ny = x + sk_maps.DX[d], y + sk_maps.DY[d]
        if walkable(cells, nx, ny) and not (cells[ny][nx]["walls"] & sk_maps.WALL_BIT[OPPOSITE[d]] and
                                            not cells[ny][nx]["walls"] & sk_maps.MARK_BIT[OPPOSITE[d]]):
            out.append((nx, ny))
    return out


def level_names_in_exe(game):
    import hashlib
    try:
        from le_parse import LEImage
        from run_lift import KNOWN_SHA256, LOAD_BASE
    except ImportError as error:  # the LE loader needs capstone: build/research-venv has it
        print("objectives retail: SK.EXE's level names skipped (%s)" % error)
        return None
    path = os.path.join(game, "SK.EXE")
    if not os.path.isfile(path):
        return None
    data = open(path, "rb").read()
    if hashlib.sha256(data).hexdigest() != KNOWN_SHA256:
        print("objectives retail: another SK.EXE, its level names skipped")
        return None
    image, base, _, _ = LEImage(data).build(LOAD_BASE)
    names = []
    for i in range(len(sk_maps.LEVEL_NAMES)):
        at = LEVEL_NAME_TABLE - base + i * LEVEL_NAME_STRIDE
        names.append(bytes(image[at:at + LEVEL_NAME_STRIDE]).split(b"\0")[0].decode("latin1").lower())
    return names


def main():
    game = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
    if not os.path.isdir(game):
        print("objectives retail: no installed game at %s, skipped" % game)
        return 0
    types, objectives, stairways, files = table()
    check(len(objectives) > 20 and len(stairways) > 40 and len(files) == len(sk_maps.LEVEL_NAMES), "the table is read")

    definitions = sk_maps.read_resource(game, 24, "OBJTYPE.DEF")
    for name, value in sorted(types.items()):
        record = definitions[value * 56 + 6:value * 56 + 15].split(b"\0")[0].decode("latin1")
        check(record.upper() == name, "item type %d is %s in OBJTYPE.DEF (%s)" % (value, name, record))

    mazes = {}

    def maze(level):
        if level not in mazes:
            data = sk_maps.parse_maze(sk_maps.maze_bytes(game, level))
            mazes[level] = (data, sk_maps.maze_cells(data), placed(data))
        return mazes[level]

    located = 0
    for o in objectives:
        if not o["places"]:
            continue
        _, cells, items = maze(o["level"])
        wanted = {t for _, kinds in o["tests"] for t in kinds}
        every = any(kind == "ALL" for kind, _ in o["tests"])
        for x, y, how in o["places"]:
            if how == "STAND":
                check(walkable(cells, x, y), "%s: interaction stand on floor %d" % (o["id"], o["level"]))
                continue
            check(len(beside(cells, x, y)) > 0, "%s: an open cell beside (%d, %d) on floor %d" % (o["id"], x, y, o["level"]))
            if how == "CREATED":
                check(o["id"] in CREATED_BY_SCRIPT, "%s: only a proven creation is CREATED" % o["id"])
                continue
            there = items.get((x, y, how), set())
            found = wanted <= there if every else bool(wanted & there)
            check(found, "%s: floor %d's MAZ places %s of %s at (%d, %d) %s (there: %s)" %
                  (o["id"], o["level"], "all" if every else "one", sorted(wanted), x, y, how, sorted(there)))
            located += found

    for source, x, y, facing, to, ax, ay, evidence in stairways:
        _, cells, _ = maze(source)
        check(walkable(cells, x, y), "stairway %d (%d, %d): the cell to stand on is open" % (source, x, y))
        if ax >= 0:
            _, there, _ = maze(to)
            check(walkable(there, ax, ay), "stairway %d -> %d: arrives on an open cell (%d, %d)" % (source, to, ax, ay))

    entries = floor_entries()
    check(len(entries) == len(files) and [e[0] for e in entries] == files, "the floor entrances name every floor file in the game's order")
    triggers = {(a, x, y, d) for a, x, y, d, *_ in stairways} | warp_triggers()
    for level, (name, x, y, facing, ax, ay, arrive_facing) in enumerate(entries):
        if x < 0:
            continue
        label = "floor %d (%s)" % (level, name)
        data, there, _ = maze(level)
        check(walkable(there, x, y), "%s: the entrance (%d, %d) is an open cell" % (label, x, y))
        check(not there[y][x]["flags"] & sk_maps.BOUNDARY, "%s: the entrance is not solid rock" % label)
        ahead = (x + sk_maps.DX[facing], y + sk_maps.DY[facing])
        free = (0 <= ahead[0] < len(there[0]) and 0 <= ahead[1] < len(there) and walkable(there, *ahead) and
                not there[y][x]["walls"] & sk_maps.WALL_BIT[facing])
        check(free, "%s: the entrance faces an open cell with no wall or closed door between" % label)
        check((level, x, y, facing) not in triggers, "%s: the first step ahead is not a stairway or portal" % label)
        check(walkable(there, ax, ay) and (ax, ay) in reachable(there, (x, y)) and (x, y) in reachable(there, (ax, ay)),
              "%s: the entrance and the arrival (%d, %d) are one walk apart, doors included" % (label, ax, ay))
        door = (ax + sk_maps.DX[arrive_facing], ay + sk_maps.DY[arrive_facing])
        check((x, y) == (ax, ay) or ((x, y) == door and there[ay][ax]["walls"] & sk_maps.WALL_BIT[arrive_facing]),
              "%s: the entrance is the arrival cell, or the cell past the door the arrival faces" % label)
        if (x, y) == door and (x, y) != (ax, ay):
            check(facing == arrive_facing or (there[ay][ax]["walls"] & 0xF0) and not there[y][x]["walls"] & sk_maps.WALL_BIT[facing],
                  "%s: past the door the party faces on, or toward the cell's open side" % label)
        shown = {(x, y), ahead}
        check(not any(o["creatures"] for o in data["objects"] if (o["x"], o["y"]) in shown) and
              not any(m.get("x") is not None and (m["x"], m["y"]) in shown for m in data["monsters"]),
              "%s: no creature starts on the entrance or the cell in front of it" % label)
        if (x, y) != (ax, ay):
            check(not any((o["x"], o["y"]) in shown for o in data["objects"]),
                  "%s: no object stands in the stairwell's far cell or in front of it" % label)
        if (x, y) == (ax, ay) and facing != arrive_facing:
            check(there[ay][ax]["walls"] & sk_maps.WALL_BIT[arrive_facing] and there[ay][ax]["walls"] & sk_maps.MARK_BIT[arrive_facing],
                  "%s: only a door ahead of the arrival turns the party around" % label)
    flagged = {level for level, e in enumerate(entries) if e[1] >= 0 and (e[1], e[2]) != (e[4], e[5])}
    turned = {level for level, e in enumerate(entries) if e[1] >= 0 and (e[1], e[2]) == (e[4], e[5]) and e[3] != e[6]}
    check(flagged == {1, 2, 5, 6, 7, 8, 9, 13, 18, 19, 20, 21} and turned == {10},
          "the floors whose stairwell was closed are the ones the entrance differs on (%s, turned %s)" % (sorted(flagged), sorted(turned)))
    check(entries[22][1:] == (8, 9, 0, 8, 9, 0) and entries[15][1:] == (3, 16, 2, 3, 16, 2),
          "end_game and level01a keep the entrances proven in play and by a new game")

    check(files == [n.lower() for n in sk_maps.LEVEL_NAMES], "the floor files are sk_maps' level names")
    names = level_names_in_exe(game)
    if names is not None:
        check(names == files, "the floor files are SK.EXE's level name table at 0x%X (%s)" % (LEVEL_NAME_TABLE, names))
    print("objectives retail: %d objectives, %d items located, %d stairways, %d checks, %d failures" %
          (len(objectives), located, len(stairways), checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
