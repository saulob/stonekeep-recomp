"""Which objective places the party can walk to on their floor's initial MAZ grid from a proven arrival there. A step follows the
original forward step (0x4726E3): it needs no wall on the side of the cell it leaves (a closed door counts as passable), or a
pushed wall proven in src/runtime/gates.c (k_passages). With --actions the proven gates count as opened and the proven warps
(k_warps) as taken, their items carried, and a warp from another floor is an arrival. A place no arrival reaches needs an action
not proven yet or is not reachable on the initial grid. Reads the installed game, src/runtime/objective_policy.c and gates.c;
writes nothing.
    python -B tools/objective_regions.py [--actions]"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(ROOT, "tests"), HERE]

import objectives_retail as retail  # noqa: E402
import sk_maps  # noqa: E402

GATES = os.path.join(ROOT, "src", "runtime", "gates.c")
DIRECTIONS = "NWSE"


def _table(name, path=GATES):
    with open(path, encoding="utf-8") as stream:
        text = stream.read()
    start = text.index(name + "[] = {")
    return text[start:text.index("};", start)]


def passages(path=GATES):
    return {(int(level), int(x), int(y), DIRECTIONS.index(d))
            for level, x, y, d in re.findall(r"\{ (\d+), (\d+), (\d+), ([NWSE]) \}", _table("k_passages", path))}


def gates(path=GATES):
    """(level, x, y, side) of each wall a proven gate opens, and its kind and item."""
    return [(int(level), int(x), int(y), DIRECTIONS.index(d), kind, item) for level, kind, x, y, d, item in
            re.findall(r"\{ (\d+), GT_ACTION_(\w+), (\d+), (\d+), ([NWSE]), \{[^}]*\}, \{[^}]*\}, \{[^}]*\}, (\w+) \}",
                       _table("k_gates", path))]


def warps(path=GATES):
    """(level, x, y, facing, items, to_level, to_x, to_y, to_facing) of each proven warp; items as written in gates.c."""
    out = []
    for level, x, y, d, items, to, tx, ty, td in re.findall(
            r"\{ (\d+), (\d+), (\d+), ([NWSE]), \{ ([^}]*) \}, (\d+), (\d+), (\d+), ([NWSE]) \}", _table("k_warps", path)):
        names = tuple(i.strip() for i in items.split(",") if i.strip() != "0")
        out.append((int(level), int(x), int(y), DIRECTIONS.index(d), names, int(to), int(tx), int(ty), DIRECTIONS.index(td)))
    return out


def reach(cells, level, start, proven=frozenset(), jumps=(), opened=frozenset()):
    """The cells the party walks to from `start`, one step at a time; `jumps` are this floor's warps, `opened` the sides of
    walls an action opens."""
    height, width = len(cells), len(cells[0])

    def leaves(x, y, d):
        walls = cells[y][x]["walls"]
        return (not walls & sk_maps.WALL_BIT[d] or walls & sk_maps.MARK_BIT[d] or (level, x, y, d) in proven or
                (level, x, y, d) in opened)

    seen, stack = {start}, [start]
    while stack:
        x, y = stack.pop()
        nexts = [(x + sk_maps.DX[d], y + sk_maps.DY[d]) for d in range(4) if leaves(x, y, d)]
        nexts += [(w[6], w[7]) for w in jumps if w[0] == level and w[5] == level and (w[1], w[2]) == (x, y)]
        for nx, ny in nexts:
            if (nx, ny) in seen or not (0 <= nx < width and 0 <= ny < height) or not retail.walkable(cells, nx, ny):
                continue
            seen.add((nx, ny))
            stack.append((nx, ny))
    return seen


def both_sides(edges):
    out = set()
    for level, x, y, d in edges:
        out |= {(level, x, y, d), (level, x + sk_maps.DX[d], y + sk_maps.DY[d], (d + 2) & 3)}
    return out


def verdicts(game, proven, actions=False):
    _, objectives, stairways, _ = retail.table()
    arrivals = {}
    for _, _, _, _, to, ax, ay, _ in stairways:
        if ax >= 0:
            arrivals.setdefault(to, set()).add((ax, ay))
    jumps, opened = (), frozenset()
    if actions:
        jumps = warps()
        opened = both_sides((g[0], g[1], g[2], g[3]) for g in gates())
        for level, _, _, _, _, to, tx, ty, _ in jumps:
            if to != level:
                arrivals.setdefault(to, set()).add((tx, ty))
    floors, out = {}, []
    for o in objectives:
        if not o["places"]:
            continue
        level = o["level"]
        if level not in floors:
            floors[level] = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(game, level)))
        cells = floors[level]
        beside = {c for x, y, _ in o["places"] for c in retail.beside(cells, x, y)}
        found = sorted(a for a in arrivals.get(level, ()) if beside & reach(cells, level, a, proven, jumps, opened))
        out.append((o["id"], level, found, bool(arrivals.get(level))))
    return out


def main(argv=None):
    actions = "--actions" in (argv if argv is not None else sys.argv[1:])
    game = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
    for name, level, found, any_arrival in verdicts(game, passages(), actions):
        verdict = "reachable from " + str(found) if found else ("APART from every arrival" if any_arrival else "no proven arrival on this floor")
        print("%-22s level %-2d %s" % (name, level, verdict))
    return 0


if __name__ == "__main__":
    sys.exit(main())
