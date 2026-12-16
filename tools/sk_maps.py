"""Headless decoder and exporter for Stonekeep dungeon levels: MAZ resources, saves, the journal map file and
guest memory snapshots. Reads the installed game; writes only where --out points."""
import argparse
import json
import os
import struct
import sys

LEVEL_NAMES = (
    "level00", "level01", "level02", "level03", "level04a", "level04b", "level05a", "level05b", "level06a",
    "level06b", "level07", "level08", "level09", "level10a", "level10b", "level01a", "level12", "level13a",
    "level13b", "level13c", "level13d", "level13e", "end_game",
)
NO_VALUE = -100
CELL_SIZE = 21
STRIDE_LIMIT = 54
BOUNDARY = 0x10
VISITED = 0x01

DIR_NAMES = "NWSE"
DX = (0, -1, 0, 1)
DY = (-1, 0, 1, 0)
WALL_BIT = (0x08, 0x02, 0x04, 0x01)
MARK_BIT = (0x80, 0x20, 0x40, 0x10)

GRID_POINTER = 0x4ECD0D
MAP_HEIGHT, MAP_WIDTH = 0x69C4F2, 0x69C4F4
PLAYER_X, PLAYER_Y, PLAYER_DIR, PLAYER_LEVEL = 0x69C69A, 0x69C698, 0x69C6AE, 0x69C6A0
TURN_DELTA, TURN_PHASE = 0x69C40A, 0x69C448
OBJECT_COUNT_MAX, OBJECTS, OBJECT_SIZE = 0x400, 0x695210, 0x30

BMAP_LEVELS, BMAP_NOTES, BMAP_PAGES, BMAP_PAGE = 25, 0x19, 0x7E9, 0x2230
BMAP_SIZE = 0x55299


def prepared_roots():
    """The folders that hold one prepared edition each, in the order src/core/paths.cpp resolves them: STONEKEEP_GAME_DIR,
    then game/prepared under STONEKEEP_PORTABLE_DIR or the repository."""
    given = os.environ.get("STONEKEEP_GAME_DIR")
    if given:
        return [given]
    root = os.environ.get("STONEKEEP_PORTABLE_DIR") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    return [os.path.join(root, "game", "prepared")]


def default_game_dir():
    """The prepared English GOG edition, then any other prepared edition; the first name when nothing is there yet."""
    candidates = []
    for root in prepared_roots():
        candidates.append(os.path.join(root, "gog-en"))
        if os.path.isdir(root):
            candidates.extend(os.path.join(root, name) for name in sorted(os.listdir(root)) if name != "gog-en")
    for candidate in candidates:
        if os.path.isfile(game_exe(candidate)):
            return candidate
    return candidates[0]


def game_exe(game):
    """The official 1.2 executable whose code a prepared edition plays: SK.EXE of the GOG English folder, PATCH/SK_V12.EXE
    where an earlier import kept it, else STONEKEEP_CODE_EXE (every edition plays that same code over its own data)."""
    for parts in (("SK.EXE",), ("PATCH", "SK_V12.EXE")):
        if os.path.isfile(os.path.join(game, *parts)):
            return os.path.join(game, *parts)
    code = os.environ.get("STONEKEEP_CODE_EXE")
    if code and os.path.isfile(code):
        return code
    return os.path.join(game, "SK.EXE")


def capture_folders(root):
    """Alt+F8 captures under a logs folder: <root>/stonekeep_NNN/scene_capture_N, and <root>/scene_capture_N from before the
    logs were numbered per session. `root` may also be one capture folder."""
    if not root or not os.path.isdir(root):
        return []
    if os.path.isfile(os.path.join(root, "memory.bin")):
        return [root]
    found = []
    for name in sorted(os.listdir(root)):
        path = os.path.join(root, name)
        if name.startswith("scene_capture_"):
            found.append(path)
        elif name.startswith("stonekeep_") and os.path.isdir(path):
            found.extend(os.path.join(path, n) for n in sorted(os.listdir(path)) if n.startswith("scene_capture_"))
    return [path for path in found if os.path.isdir(path)]


def _find(directory, *parts):
    """Case-insensitive path lookup so the DOS names also resolve on case-sensitive file systems."""
    path = directory
    for part in parts:
        exact = os.path.join(path, part)
        if os.path.exists(exact):
            path = exact
            continue
        matches = [n for n in os.listdir(path) if n.lower() == part.lower()]
        if not matches:
            raise FileNotFoundError(os.path.join(path, part))
        path = os.path.join(path, matches[0])
    return path


def group_directory(data):
    """CD\\DATA\\GROUPnn: u16 count, then 22-byte entries {char name[13]; u8 hash; u32 file_offset; u32 link}."""
    count = struct.unpack_from("<H", data)[0]
    if 2 + count * 22 > len(data):
        raise ValueError("not a group file with a directory")
    entries = []
    for i in range(count):
        at = 2 + i * 22
        name = data[at:at + 13].split(b"\0")[0].decode("latin1")
        entries.append((name, struct.unpack_from("<I", data, at + 14)[0]))
    offsets = sorted(offset for _, offset in entries) + [len(data)]
    return {name.upper(): (offset, next(o for o in offsets if o > offset) - offset) for name, offset in entries}


def read_resource(game, group, name):
    with open(_find(game, "CD", "DATA", "GROUP%02d" % group), "rb") as stream:
        data = stream.read()
    offset, size = group_directory(data)[name.upper()]
    return data[offset:offset + size]


def maze_bytes(game, level):
    return read_resource(game, level, LEVEL_NAMES[level].upper() + ".MAZ")


class _Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def take(self, n):
        if n < 0 or self.at + n > len(self.data):
            raise ValueError("truncated resource at 0x%X" % self.at)
        chunk = self.data[self.at:self.at + n]
        self.at += n
        return chunk

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def words(self, n):
        return list(struct.unpack("<%dh" % (n // 2), self.take(n)))


def _contained(reader, size, sub_word, sub_size):
    record = reader.take(size)
    count = struct.unpack_from("<h", record, sub_word)[0]
    return record, [list(struct.unpack("<%dh" % (sub_size // 2), reader.take(sub_size))) for _ in range(max(count, 0))]


def parse_maze(data):
    reader = _Reader(data)
    if reader.take(2) != b"ON":
        raise ValueError("not a maze resource")
    height, width = reader.u16(), reader.u16()
    if not (0 < width <= STRIDE_LIMIT and 0 < height <= STRIDE_LIMIT):
        raise ValueError("implausible maze size %dx%d" % (width, height))
    walls = reader.take(width * height)
    flags = reader.take(width * height)
    items = [reader.words(0x12) for _ in range(reader.u16())]
    sides = []
    for _ in range(reader.u16()):
        kind, y, x, direction, argument = reader.words(10)
        extra = reader.words(8) if kind == 3 and (argument >= 0 or argument == -99) else None
        sides.append({"type": kind, "x": x, "y": y, "dir": direction, "arg": argument, "extra": extra})
    objects = []
    for _ in range(reader.u16()):
        record, contents = _contained(reader, 0x1A, 0x18, 0x10)
        words = struct.unpack("<13h", record)
        creatures = [_creature(*_contained(reader, 0x10, 0x0E, 0x0E), x_word=2, y_word=1) for _ in range(reader.u16())]
        objects.append({"type": words[0], "y": words[1], "x": words[2], "args": list(words[3:12]),
                        "contents": contents, "creatures": creatures})
    monsters = [_creature(*_contained(reader, 0x12, 0x10, 0x0E), x_word=None, y_word=None) for _ in range(reader.u16())]
    return {"width": width, "height": height, "walls": walls, "flags": flags, "items": items, "sides": sides,
            "objects": objects, "monsters": monsters, "consumed": reader.at, "size": len(data)}


def _creature(record, carried, x_word, y_word):
    words = list(struct.unpack("<%dh" % (len(record) // 2), record))
    result = {"type": words[0], "record": words, "carried": carried}
    if x_word is not None:
        result["x"], result["y"] = words[x_word], words[y_word]
    return result


def empty_cell():
    return {"flags": 0, "flags2": 0, "walls": 0, "sides": [NO_VALUE] * 4}


def maze_cells(maze):
    """The grid exactly as the original loader initialises walls, byte0 and sides, before any script runs."""
    width, height = maze["width"], maze["height"]
    cells = [[empty_cell() for _ in range(width)] for _ in range(height)]
    for y in range(height):
        for x in range(width):
            cell = cells[y][x]
            cell["walls"] = maze["walls"][y * width + x]
            cell["flags"] = maze["flags"][y * width + x] & ~VISITED
            if x == width - 1 or y == height - 1:
                cell["flags"] = BOUNDARY
    for side in maze["sides"]:
        x, y, direction = side["x"], side["y"], side["dir"]
        if 0 <= x < width and 0 <= y < height and 0 <= direction < 4:
            cells[y][x]["sides"][direction] = NO_VALUE if side["type"] == 3 else side["type"]
    return cells


def unpack_grid(raw, width, height):
    cells = []
    for y in range(height):
        row = []
        for x in range(width):
            c = raw[(y * width + x) * CELL_SIZE:(y * width + x + 1) * CELL_SIZE]
            row.append({"flags": c[0], "flags2": c[1], "walls": c[2],
                        "sides": list(struct.unpack("4b", c[3:7])), "code": struct.unpack_from("<h", c, 7)[0],
                        "words": list(struct.unpack("<6h", c[9:21]))})
        cells.append(row)
    return cells


def parse_save_level(data):
    """savegame\\<level>.SAV: u16 2, "1.05", u16 height, u16 width, grid, then object and creature tables."""
    reader = _Reader(data)
    tag, version = reader.u16(), reader.take(5)
    if tag != 2 or version[:4] != b"1.05":
        raise ValueError("unsupported level save")
    height, width = reader.u16(), reader.u16()
    grid = reader.take(width * height * CELL_SIZE)
    reader.take(0x12C0)
    reader.u16()
    reader.take(0x16C8)
    records = reader.take(reader.u16() * OBJECT_SIZE)
    return {"width": width, "height": height, "cells": unpack_grid(grid, width, height),
            "objects": [records[i:i + OBJECT_SIZE] for i in range(0, len(records), OBJECT_SIZE)]}


def parse_journal_map(data, level):
    """savegame\\bmap.dat: what the journal remembers of one level; None when nothing was recorded."""
    if len(data) != BMAP_SIZE:
        raise ValueError("unexpected journal map size %d" % len(data))
    if not 0 <= level < BMAP_LEVELS or data[level] != 0:
        return None
    at = BMAP_PAGES + level * BMAP_PAGE
    width, height = struct.unpack_from("<HH", data, at)
    if not (0 < width <= STRIDE_LIMIT and 0 < height <= STRIDE_LIMIT):
        return None
    cells = [[tuple(data[at + 4 + y * STRIDE_LIMIT * 3 + x * 3:at + 7 + y * STRIDE_LIMIT * 3 + x * 3])
              for x in range(width)] for y in range(height)]
    notes_at = BMAP_NOTES + level * 0x50
    notes = [(data[notes_at + i * 2], data[notes_at + i * 2 + 1]) for i in range(40)]
    return {"width": width, "height": height, "explored": [[c[0] & VISITED != 0 for c in r] for r in cells],
            "features": [[c[0] for c in r] for r in cells], "walls": [[c[1] for c in r] for r in cells],
            "notes": [n for n in notes if n != (0xFF, 0xFF)]}


class Snapshot:
    """The SKMEM001 guest dump written by the Alt+F8 capture; pages that were all zero are absent."""

    def __init__(self, path):
        if os.path.isdir(path):
            path = os.path.join(path, "memory.bin")
        with open(path, "rb") as stream:
            data = stream.read()
        if data[:8] != b"SKMEM001":
            raise ValueError("%s is not a guest memory dump" % path)
        self.path, self.pages, at = path, {}, 8
        while at + 8 <= len(data):
            va, length = struct.unpack_from("<II", data, at)
            if length != 4096 or va & 0xFFF or at + 8 + length > len(data):
                raise ValueError("corrupt page record at 0x%X" % at)
            self.pages[va] = data[at + 8:at + 8 + length]
            at += 8 + length

    def read(self, va, n):
        out = bytearray()
        while len(out) < n:
            at = va + len(out)
            offset = at & 0xFFF
            chunk = min(n - len(out), 4096 - offset)
            page = self.pages.get(at - offset)
            out += page[offset:offset + chunk] if page else bytes(chunk)
        return bytes(out)

    def s16(self, va):
        return struct.unpack("<h", self.read(va, 2))[0]

    def u32(self, va):
        return struct.unpack("<I", self.read(va, 4))[0]


def player_state(memory):
    turn, phase = memory.s16(TURN_DELTA), memory.s16(TURN_PHASE)
    return {"level": memory.s16(PLAYER_LEVEL), "x": memory.s16(PLAYER_X), "y": memory.s16(PLAYER_Y),
            "dir": memory.s16(PLAYER_DIR), "heading": heading(memory.s16(PLAYER_DIR), turn, phase)}


def heading(direction, turn_delta, turn_phase):
    """Degrees clockwise from north, following the original eight-step turn animation while one is running."""
    base = (360 - direction * 90) % 360
    if turn_delta == 0 or not 1 <= turn_phase <= 8:
        return float(base)
    frame = turn_phase - 1
    if turn_delta > 0:
        return (base - 90.0 * (frame + 1) / 8) % 360
    return (base + 90.0 * (8 - frame - 1) / 8) % 360


def snapshot_level(memory):
    width, height = memory.s16(MAP_WIDTH), memory.s16(MAP_HEIGHT)
    if not (0 < width <= STRIDE_LIMIT and 0 < height <= STRIDE_LIMIT):
        raise ValueError("no level is loaded in this snapshot")
    raw = memory.read(memory.u32(GRID_POINTER), width * height * CELL_SIZE)
    return {"width": width, "height": height, "cells": unpack_grid(raw, width, height)}


def can_step(cells, x, y, direction, openable=()):
    """Wall test of the original forward move, plus the closed doors listed in `openable` as (x, y, direction);
    objects, creatures and cell scripts can still refuse the step."""
    nx, ny = x + DX[direction], y + DY[direction]
    if not (0 <= y < len(cells) and 0 <= x < len(cells[0])):
        return False
    if not (0 <= ny < len(cells) and 0 <= nx < len(cells[0])):
        return False
    return not cells[y][x]["walls"] & WALL_BIT[direction] or (x, y, direction) in openable


def shortest_path(cells, start, goal, allowed=None, openable=()):
    """Breadth-first route; `allowed` limits it to cells the player may be told about."""
    permitted = (lambda cell: True) if allowed is None else (lambda cell: cell in allowed)
    if not permitted(start) or not permitted(goal):
        return None
    came, frontier = {start: None}, [start]
    while frontier and goal not in came:
        following = []
        for x, y in frontier:
            for direction in range(4):
                step = (x + DX[direction], y + DY[direction])
                if step not in came and can_step(cells, x, y, direction, openable) and permitted(step):
                    came[step] = (x, y)
                    following.append(step)
        frontier = following
    if goal not in came:
        return None
    path = [goal]
    while came[path[-1]] is not None:
        path.append(came[path[-1]])
    return path[::-1]


def explored_cells(cells):
    return {(x, y) for y, row in enumerate(cells) for x, c in enumerate(row) if c["flags"] & VISITED}


def text_map(cells, player=None, visible=None, route=()):
    width, height = len(cells[0]), len(cells)
    canvas = [[" "] * (width * 2 + 1) for _ in range(height * 2 + 1)]
    for y in range(height):
        for x in range(width):
            if visible is not None and (x, y) not in visible:
                continue
            cell = cells[y][x]
            cx, cy = x * 2 + 1, y * 2 + 1
            canvas[cy][cx] = "#" if cell["flags"] & BOUNDARY else "*" if (x, y) in route else "."
            for direction in range(4):
                ex, ey = cx + DX[direction], cy + DY[direction]
                if cell["walls"] & WALL_BIT[direction]:
                    canvas[ey][ex] = "-" if DY[direction] else "|"
                elif cell["walls"] & MARK_BIT[direction]:
                    canvas[ey][ex] = ":"
            for ox, oy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                canvas[cy + oy][cx + ox] = "+"
    if player:
        canvas[player["y"] * 2 + 1][player["x"] * 2 + 1] = "^<v>"[player["dir"]]
    return "\n".join("".join(row).rstrip() for row in canvas) + "\n"


def png_map(path, cells, player=None, visible=None, route=(), scale=18):
    from PIL import Image, ImageDraw
    width, height = len(cells[0]), len(cells)
    image = Image.new("RGB", (width * scale + 1, height * scale + 1), (24, 24, 28))
    draw = ImageDraw.Draw(image)
    shown = [(x, y) for y in range(height) for x in range(width) if visible is None or (x, y) in visible]
    for x, y in shown:
        cell = cells[y][x]
        fill = (52, 44, 44) if cell["flags"] & BOUNDARY else (196, 184, 150) if cell["flags"] & VISITED else (96, 96, 104)
        draw.rectangle([x * scale, y * scale, (x + 1) * scale, (y + 1) * scale], fill=fill)
        if (x, y) in route:
            draw.ellipse([x * scale + 7, y * scale + 7, (x + 1) * scale - 7, (y + 1) * scale - 7], fill=(40, 120, 220))
        if any(side != NO_VALUE for side in cell["sides"]):
            draw.point((x * scale + scale // 2, y * scale + scale // 2), fill=(0, 0, 0))
    for x, y in shown:
        cell = cells[y][x]
        left, top, right, bottom = x * scale, y * scale, (x + 1) * scale, (y + 1) * scale
        edges = ((left, top, right, top), (left, top, left, bottom), (left, bottom, right, bottom), (right, top, right, bottom))
        for direction in range(4):
            if cell["walls"] & WALL_BIT[direction]:
                marked = cell["walls"] & MARK_BIT[direction]
                draw.line(edges[direction], fill=(200, 80, 40) if marked else (10, 10, 10), width=3)
            elif cell["walls"] & MARK_BIT[direction]:
                draw.line(edges[direction], fill=(60, 180, 90), width=2)
            if cell["sides"][direction] != NO_VALUE:
                x0, y0, x1, y1 = edges[direction]
                mx, my = (x0 + x1) // 2 - DX[direction] * 3, (y0 + y1) // 2 - DY[direction] * 3
                draw.rectangle([mx - 1, my - 1, mx + 1, my + 1], fill=(230, 40, 200))
    if player:
        cx, cy = player["x"] * scale + scale // 2, player["y"] * scale + scale // 2
        d, r = player["dir"], scale // 2 - 2
        tip = (cx + DX[d] * r, cy + DY[d] * r)
        base = [(cx - DX[d] * r // 2 + DY[d] * r, cy - DY[d] * r // 2 + DX[d] * r),
                (cx - DX[d] * r // 2 - DY[d] * r, cy - DY[d] * r // 2 - DX[d] * r)]
        draw.polygon([tip] + base, fill=(220, 30, 30))
    image.save(path)


def export_level(out, level, source, cells, player=None, explored=None, extra=None, reveal_all=True, route=()):
    os.makedirs(out, exist_ok=True)
    stem = os.path.join(out, "%02d_%s_%s%s" % (level, LEVEL_NAMES[level], source, "" if reveal_all else "_explored"))
    visible = None if reveal_all else (explored if explored is not None else explored_cells(cells))
    document = {"level": level, "name": LEVEL_NAMES[level], "source": source, "width": len(cells[0]),
                "height": len(cells), "origin": "top-left, x east, y south", "directions": DIR_NAMES,
                "player": player, "cells": [dict(cell, x=x, y=y) for y, row in enumerate(cells)
                                            for x, cell in enumerate(row) if visible is None or (x, y) in visible]}
    document.update(extra or {})
    with open(stem + ".json", "w", encoding="utf-8") as stream:
        json.dump(document, stream, separators=(",", ":"))
    with open(stem + ".txt", "w", encoding="utf-8") as stream:
        stream.write(text_map(cells, player, visible, route))
    png_map(stem + ".png", cells, player, visible, route)
    return stem


def _inside_repository(path):
    root = os.path.realpath(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    target = os.path.realpath(path)
    return os.path.normcase(target + os.sep).startswith(os.path.normcase(root + os.sep))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", default=default_game_dir(), help="installed game folder (read only)")
    parser.add_argument("--out", required=True, help="output folder outside the repository")
    parser.add_argument("--explored-only", action="store_true", help="export only cells the save marks as visited")
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--level", type=int, help="level index from the CD resources")
    source.add_argument("--all-levels", action="store_true")
    source.add_argument("--save", help="a <level>.SAV file; needs --level-of")
    source.add_argument("--snapshot", help="memory.bin or a scene_capture_N folder")
    parser.add_argument("--level-of", type=int, help="level index of --save")
    args = parser.parse_args(argv)
    if _inside_repository(args.out):
        parser.error("--out must be outside the repository: exported maps are proprietary game data")

    if args.snapshot:
        memory = Snapshot(args.snapshot)
        grid, player = snapshot_level(memory), player_state(memory)
        print(export_level(args.out, player["level"], "snapshot", grid["cells"], player,
                           reveal_all=not args.explored_only))
    elif args.save:
        if args.level_of is None:
            parser.error("--save needs --level-of")
        with open(args.save, "rb") as stream:
            saved = parse_save_level(stream.read())
        print(export_level(args.out, args.level_of, "save", saved["cells"], reveal_all=not args.explored_only))
    else:
        if args.explored_only:
            parser.error("a maze resource carries no exploration state")
        levels = range(len(LEVEL_NAMES)) if args.all_levels else [args.level]
        for level in levels:
            try:
                maze = parse_maze(maze_bytes(args.game, level))
            except (FileNotFoundError, KeyError) as error:
                if not args.all_levels:
                    raise
                print("level %d: no maze (%s)" % (level, error), file=sys.stderr)
                continue
            extra = {key: maze[key] for key in ("sides", "objects", "monsters", "items", "consumed", "size")}
            print(export_level(args.out, level, "maze", maze_cells(maze), extra=extra))
    return 0


if __name__ == "__main__":
    sys.exit(main())
