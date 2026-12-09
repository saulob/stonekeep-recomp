"""The objective table (src/runtime/objective_policy.c) against the installed game: every item type by its name in
OBJTYPE.DEF, every item an objective asks for where and as the floor's MAZ places it (FLOOR on the floor, CHEST in a
container, CARRIER carried by a creature starting there) with an open cell beside it to stand on, every stairway's cells
open on both floors, and the floor file names as SK.EXE's own table holds them. Reads the game's files only; skipped when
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

    check(files == [n.lower() for n in sk_maps.LEVEL_NAMES], "the floor files are sk_maps' level names")
    names = level_names_in_exe(game)
    if names is not None:
        check(names == files, "the floor files are SK.EXE's level name table at 0x%X (%s)" % (LEVEL_NAME_TABLE, names))
    print("objectives retail: %d objectives, %d items located, %d stairways, %d checks, %d failures" %
          (len(objectives), located, len(stairways), checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
