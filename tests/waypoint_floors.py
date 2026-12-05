"""Objective routes on real floors other than level01a: each floor decoded from the installed game (tools/sk_maps.py), put in
a guest memory dump of its own inside a private temporary directory, and searched by the runtime's own code through
stonekeep_nav_evidence. Every route is checked against a breadth-first search written here from the wall bits, and every
step against sk_maps' wall test from both of its cells. Skipped when the game is not installed. Writes nothing else.
    python -B tests/waypoint_floors.py <stonekeep_nav_evidence.exe>"""
import json
import os
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir, "tools"))
import sk_maps  # noqa: E402

FLOORS = ("level02", "level05b")
GRID = 0x00700000
FOG_RADIUS = 6
SAMPLES = 24
OPPOSITE = (2, 3, 0, 1)

failures = checks = 0


def check(ok, what):
    global failures, checks
    checks += 1
    if not ok:
        failures += 1
        print("FAIL " + what)


def walkable(cells, x, y):
    if not (0 <= y < len(cells) and 0 <= x < len(cells[0])):
        return False
    c = cells[y][x]
    return not c["flags"] & sk_maps.BOUNDARY and ((c["walls"] & 0x0F) != 0x0F or c["walls"] & 0xF0)


def door_sides(cells):
    """Every closed door's side, from both of its cells."""
    return {(x, y, d) for y in range(len(cells)) for x in range(len(cells[0])) for d in range(4)
            if cells[y][x]["walls"] & sk_maps.WALL_BIT[d] and cells[y][x]["walls"] & sk_maps.MARK_BIT[d]}


def passable(cells, x, y, d, doors=()):
    """A step through open sides, or through a closed door listed in `doors` from either of its cells."""
    nx, ny = x + sk_maps.DX[d], y + sk_maps.DY[d]
    if not walkable(cells, x, y) or not walkable(cells, nx, ny):
        return False
    here, there = cells[y][x]["walls"], cells[ny][nx]["walls"]
    if here & sk_maps.WALL_BIT[d] and not here & sk_maps.MARK_BIT[d]:
        return False
    if there & sk_maps.WALL_BIT[OPPOSITE[d]] and not there & sk_maps.MARK_BIT[OPPOSITE[d]]:
        return False
    closed = here & sk_maps.WALL_BIT[d] or there & sk_maps.WALL_BIT[OPPOSITE[d]]
    return not closed or (x, y, d) in doors or (nx, ny, OPPOSITE[d]) in doors


def distances(cells, start, allowed=None, doors=()):
    dist, frontier = {start: 0}, [start]
    while frontier:
        following = []
        for x, y in frontier:
            for d in range(4):
                step = (x + sk_maps.DX[d], y + sk_maps.DY[d])
                if step in dist or not passable(cells, x, y, d, doors) or (allowed is not None and step not in allowed):
                    continue
                dist[step] = dist[(x, y)] + 1
                following.append(step)
        frontier = following
    return dist


def write_dump(path, cells, start, explored, codes=()):
    height, width = len(cells), len(cells[0])
    memory = {}

    def put(va, data):
        for i, b in enumerate(data):
            page = memory.setdefault((va + i) & ~0xFFF, bytearray(4096))
            page[(va + i) & 0xFFF] = b

    put(sk_maps.MAP_WIDTH, struct.pack("<h", width))
    put(sk_maps.MAP_HEIGHT, struct.pack("<h", height))
    put(sk_maps.PLAYER_LEVEL, struct.pack("<h", 2))
    put(sk_maps.PLAYER_X, struct.pack("<h", start[0]))
    put(sk_maps.PLAYER_Y, struct.pack("<h", start[1]))
    put(sk_maps.PLAYER_DIR, struct.pack("<h", 0))
    put(sk_maps.GRID_POINTER, struct.pack("<I", GRID))
    grid = bytearray()
    for y in range(height):
        for x in range(width):
            c = cells[y][x]
            flags = (c["flags"] & ~sk_maps.VISITED) | (sk_maps.VISITED if (x, y) in explored else 0)
            grid += bytes((flags & 0xFF, c["flags2"] & 0xFF, c["walls"])) + struct.pack("<4b", *c["sides"])
            grid += struct.pack("<h", 1 if (x, y) in codes else 0) + bytes(sk_maps.CELL_SIZE - 9)
    put(GRID, grid)
    with open(path, "wb") as f:
        f.write(b"SKMEM001")
        for va in sorted(memory):
            f.write(struct.pack("<II", va, 4096) + bytes(memory[va]))


def route(tool, dump, target, reveal=False, seen=()):
    args = [tool, dump, "-", "--waypoint", "%d,%d" % target]
    if reveal:
        args.append("--reveal")
    for x, y, d in seen:
        args += ["--seen-open", "%d,%d,%d" % (x, y, d)]
    out = subprocess.run(args, capture_output=True, text=True, timeout=60)
    lines = [l for l in out.stdout.splitlines() if l.startswith("{\"waypoint\"")]
    return json.loads(lines[-1]) if lines else None


def legal(cells, result, doors=()):
    path = result["cells"]
    for (ax, ay, _), (bx, by, _) in zip(path, path[1:]):
        moves = [d for d in range(4) if (ax + sk_maps.DX[d], ay + sk_maps.DY[d]) == (bx, by)]
        if len(moves) != 1:
            return False
        d = moves[0]
        both = sk_maps.can_step(cells, ax, ay, d, doors) and sk_maps.can_step(cells, bx, by, OPPOSITE[d], doors)
        if not both and not ((ax, ay, d) in doors or (bx, by, OPPOSITE[d]) in doors):
            return False
    return True


def spread(cells_by_distance, n):
    ordered = sorted(cells_by_distance.items(), key=lambda kv: (kv[1], kv[0]))
    if len(ordered) <= n:
        return ordered
    return [ordered[i * (len(ordered) - 1) // (n - 1)] for i in range(n)]


def floor(tool, game, name, folder):
    cells = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(game, sk_maps.LEVEL_NAMES.index(name))))
    open_cells = [(x, y) for y in range(len(cells)) for x in range(len(cells[0])) if walkable(cells, x, y)]
    reach = {c: distances(cells, c) for c in open_cells[:: max(1, len(open_cells) // 40)]}
    start = max(reach, key=lambda c: len(reach[c]))
    everywhere = reach[start]
    doors = door_sides(cells)
    through_doors = distances(cells, start, doors=doors)
    dump = os.path.join(folder, name + ".bin")
    routes = 0

    # Every cell explored, no cell script: open passages first, none through a closed door or into another part.
    write_dump(dump, cells, start, set(open_cells))
    for target, steps in spread({c: d for c, d in everywhere.items() if c != start}, SAMPLES):
        r = route(tool, dump, target)
        check(r is not None and r["status"] == "route" and r["steps"] == steps and r["tier"] == 1 and not r["doors"],
              "%s %s: %d steps, as the reference (%s)" % (name, target, steps, r))
        check(r is not None and legal(cells, r), "%s %s: every step passes the wall test from both of its cells" % (name, target))
        routes += 1

    # Beyond a closed door with no cell script the game opens it for the party: the second tier goes through.
    gained = {c: d for c, d in through_doors.items() if c not in everywhere}
    for target, steps in spread(gained, 8):
        r = route(tool, dump, target)
        check(r is not None and r["status"] == "route" and r["steps"] == steps and r["tier"] == 2 and r["doors"] >= 1 and
              not r["locked"], "%s %s: through plain closed doors, %d steps (%s)" % (name, target, steps, r))
        check(r is not None and legal(cells, r, doors), "%s %s: legal through the doors" % (name, target))
        routes += 1
    for target in [c for c in open_cells if c not in through_doors][:6]:
        r = route(tool, dump, target)
        check(r is not None and r["status"] == "no route", "%s %s: cut off by walls: no route (%s)" % (name, target, r))

    # A closed door on the edge of the open part, its cells scripted: it may stay locked (last tier) until seen open.
    door = next(((x, y, d) for (x, y) in sorted(everywhere) for d in range(4)
                 if (x, y, d) in doors and walkable(cells, x + sk_maps.DX[d], y + sk_maps.DY[d]) and
                 (x + sk_maps.DX[d], y + sk_maps.DY[d]) not in everywhere), None)
    if door:
        x, y, d = door
        beyond = (x + sk_maps.DX[d], y + sk_maps.DY[d])
        others = doors - {door, (beyond[0], beyond[1], OPPOSITE[d])}
        only_there = {c: s for c, s in through_doors.items() if c not in distances(cells, start, doors=others) and c != beyond}
        write_dump(dump, cells, start, set(open_cells), codes={(x, y), beyond})
        for target, steps in spread(only_there, 4):
            r = route(tool, dump, target)
            check(r is not None and r["status"] == "route" and r["steps"] == steps and r["tier"] == 5 and r["locked"] >= 1,
                  "%s %s: through the scripted door %s, maybe locked, %d steps (%s)" % (name, target, door, steps, r))
            r = route(tool, dump, target, seen=[door])
            check(r is not None and r["status"] == "route" and r["steps"] == steps and r["tier"] == 2 and not r["locked"],
                  "%s %s: the same door seen open, %d steps (%s)" % (name, target, steps, r))
            check(r is not None and legal(cells, r, doors), "%s %s: legal through the seen door" % (name, target))
            routes += 1

    # Fog: only the cells within FOG_RADIUS steps explored.
    explored = {c for c, d in everywhere.items() if d <= FOG_RADIUS}
    write_dump(dump, cells, start, explored)
    known = distances(cells, start, allowed=explored)
    for target, steps in spread({c: d for c, d in known.items() if c != start}, 10):
        r = route(tool, dump, target)
        check(r is not None and r["status"] == "route" and r["steps"] == steps and not r["unexplored"] and
              all((x, y) in explored for x, y, _ in r["cells"]),
              "%s %s: explored cells only, %d steps (%s)" % (name, target, steps, r))
        routes += 1
    hidden = [c for c in everywhere if c not in explored]
    for target, steps in spread({c: everywhere[c] for c in hidden}, 8):
        r = route(tool, dump, target)
        check(r is not None and r["status"] == "route" and r["steps"] == steps and r["unexplored"] > 0 and r["tier"] == 3,
              "%s %s: an objective in unexplored cells is still led to, %d steps (%s)" % (name, target, steps, r))
        check(r == route(tool, dump, target, reveal=True), "%s %s: Reveal Full Map does not change the route" % (name, target))
        routes += 1
    with open(dump, "rb") as f:
        before = f.read()
    route(tool, dump, start)
    with open(dump, "rb") as f:
        check(f.read() == before, "%s: the dump is only read" % name)
    print("waypoint floors: %s from %s, %d open cells, %d routes checked" % (name, start, len(open_cells), routes))
    return 1


def _within(path, folder):
    try:
        return os.path.commonpath([path, folder]) == folder
    except ValueError:  # another drive
        return False


def private_folder(path):
    real, temp = os.path.realpath(path), os.path.realpath(tempfile.gettempdir())
    repo = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir))
    inside_temp = _within(real, temp) and real != temp
    touches_repo = _within(real, repo) or _within(repo, real)
    if not inside_temp or touches_repo:
        raise RuntimeError("refusing a working folder outside the temporary directory: " + real)
    return real


def main():
    if len(sys.argv) != 2 or not os.path.isfile(sys.argv[1]):
        print("usage: waypoint_floors.py <stonekeep_nav_evidence.exe>")
        return 2
    game = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
    if not os.path.isdir(game):
        print("waypoint floors: no installed game at %s, skipped" % game)
        return 0
    done = 0
    with tempfile.TemporaryDirectory(prefix="sk_waypoint_floors_") as folder:
        folder = private_folder(folder)
        for name in FLOORS:
            try:
                sk_maps.maze_bytes(game, sk_maps.LEVEL_NAMES.index(name))
            except (OSError, KeyError, ValueError):
                print("waypoint floors: %s is not installed, skipped" % name)
                continue
            done += floor(os.path.abspath(sys.argv[1]), game, name, folder)
    print("waypoint floors: %d floors, %d checks, %d failures" % (done, checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
