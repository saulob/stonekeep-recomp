"""Stonekeep target for emu_core: loads the fingerprinted SK.EXE with the recompiler's own LE loader, optionally
overlays an Alt+F8 memory snapshot, and runs isolated original functions. The executable is never started."""
import argparse
import hashlib
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
ROOT = os.path.dirname(TOOLS)
sys.path[:0] = [HERE, TOOLS, os.path.join(ROOT, "third_party", "pcrecomp", "tools", "le")]

import emu_core  # noqa: E402
import sk_maps  # noqa: E402
from le_parse import OBJ_EXEC, OBJ_WRITE, LEImage  # noqa: E402
from run_lift import KNOWN_SHA256, LOAD_BASE  # noqa: E402

SCRATCH, SCRATCH_SIZE = 0x0E000000, 0x40000
STACK_HEADROOM = 0x100
FLAT_SELECTOR, SAVED_DATA_SELECTOR = 0x10, 0x4A8AC5
WATCOM_ARGUMENTS = ("eax", "edx", "ebx", "ecx")

SHIFT_F8_FLAG, SHIFT_F8, SHIFT_F8_DRAW = 0x69C532, 0x42F8FD, 0x42F957
MAZE_LOADER, MAZE_OBJECTS = 0x45D86F, 0x45E21B
GROUP_OPEN, GROUP_READ, ENGINE_ALLOC = 0x41BBF0, 0x41C080, 0x45EC22
CELL_AT = 0x42C0D9


def default_exe():
    return os.path.join(sk_maps.default_game_dir(), "SK.EXE")


class Stonekeep:
    def __init__(self, exe=None, snapshot=None, limits=None):
        with open(exe or default_exe(), "rb") as stream:
            data = stream.read()
        digest = hashlib.sha256(data).hexdigest()
        if digest != KNOWN_SHA256:
            raise emu_core.EmulationError("unsupported SK.EXE (SHA-256 %s)" % digest)
        loader = LEImage(data)
        self.image, self.base, self.objects, _ = loader.build(LOAD_BASE)
        self.stack_top = loader.stack(self.objects) - STACK_HEADROOM
        self.machine = emu_core.Machine(limits)
        for obj in self.objects:
            perms = "r" + ("w" if obj["flags"] & OBJ_WRITE else "") + ("x" if obj["flags"] & OBJ_EXEC else "")
            start = obj["addr"]
            self.machine.map("object%d" % obj["index"], start, obj["vsize"], perms,
                             bytes(self.image[start - self.base:start - self.base + obj["vsize"]]))
        self.machine.map("scratch", SCRATCH, SCRATCH_SIZE, "rw")
        self.scratch = SCRATCH
        self.snapshot, self.patched_code_pages = None, []
        selectors = [FLAT_SELECTOR]
        if snapshot:
            self.load_snapshot(snapshot)
            saved = self.machine.u16(SAVED_DATA_SELECTOR)
            if saved and saved != FLAT_SELECTOR:
                selectors.insert(0, saved)
        self.machine.write16(SAVED_DATA_SELECTOR, selectors[0])
        self.machine.flat_segments(selectors)

    def load_snapshot(self, path):
        """The image takes the captured contents, including the words the game itself writes into its code object
        (reported in patched_code_pages); pages outside the image are only authorised and appear when touched."""
        self.snapshot = sk_maps.Snapshot(path)
        outside = {}
        for address, page in self.snapshot.pages.items():
            region = self.machine.region_of(address)
            if region is None:
                outside[address] = page
            elif region.name.startswith("object"):
                if "x" in region.perms and bytes(self.machine.uc.mem_read(address, len(page))) != page:
                    self.patched_code_pages.append(address)
                self.machine.uc.mem_write(address, page)
        for obj in self.objects:
            if obj["flags"] & OBJ_EXEC:
                continue
            for address in range(obj["addr"], obj["addr"] + obj["vsize"], emu_core.PAGE):
                if address not in self.snapshot.pages:
                    self.machine.uc.mem_write(address, bytes(emu_core.PAGE))
        self.machine.authorise(outside, "snapshot")

    def allocate(self, size):
        address = self.scratch
        self.scratch += (size + 15) & ~15
        if self.scratch > SCRATCH + SCRATCH_SIZE:
            raise emu_core.EmulationError("scratch memory exhausted")
        return address

    def call(self, function, *arguments, **options):
        """Watcom register convention: eax, edx, ebx, ecx, then the stack (popped by the callee)."""
        registers = dict(zip(WATCOM_ARGUMENTS, arguments))
        registers.update(options.pop("registers", {}))
        options.setdefault("stack", arguments[len(WATCOM_ARGUMENTS):])
        options.setdefault("stack_top", self.stack_top)
        return self.machine.call(function, registers, **options)

    def string(self, address, limit=128):
        return self.machine.read(address, limit).split(b"\0")[0].decode("latin1")

    def stub_group_file(self, resource):
        """Serve one resource to the original loader in place of the group-file layer."""
        position = [0]

        def open_resource(machine):
            position[0] = 0
            return 0x5AFE0001

        def read_resource(machine):
            size, count = machine.reg("edx"), machine.reg("ebx")
            chunk = resource[position[0]:position[0] + size * count]
            if len(chunk) != size * count:
                raise emu_core.EmulationError("read past the end of the resource")
            position[0] += len(chunk)
            machine.write(machine.reg("eax"), chunk)
            return count

        def allocate(machine):
            return self.allocate(machine.reg("eax"))

        self.machine.stub(GROUP_OPEN, "group_open", open_resource,
                          "eax=name, edx=mode; the caller only passes the result back to group_read/close")
        self.machine.stub(GROUP_READ, "group_read", read_resource,
                          "0x41C080 forwards (eax=buffer, edx=size, ebx=count) to the CRT fread of the open group")
        self.machine.stub(ENGINE_ALLOC, "engine_alloc", allocate,
                          "0x45EC22 returns a block of eax bytes from the CRT allocator")
        return position


def shift_f8(target):
    """The original coordinate read-out, run up to its draw call."""
    target.machine.write16(SHIFT_F8_FLAG, 1)
    result = target.call(SHIFT_F8, stops=(SHIFT_F8_DRAW,))
    text = target.string(result.registers["eax"]) if result.status == "stopped" else None
    return text, result


def original_maze_cells(level, snapshot, game=None, exe=None, limits=None):
    """Run the original MAZ loader up to its object section and read the grid it built. The snapshot of any
    running level supplies the item tables the loader's floor-item section needs."""
    target = Stonekeep(exe, snapshot, limits)
    resource = sk_maps.maze_bytes(game or sk_maps.default_game_dir(), level)
    position = target.stub_group_file(resource)
    grid = target.allocate(sk_maps.STRIDE_LIMIT * (sk_maps.STRIDE_LIMIT + 1) * sk_maps.CELL_SIZE)
    target.machine.write32(sk_maps.GRID_POINTER, grid)
    name = target.allocate(16)
    target.machine.write(name, (sk_maps.LEVEL_NAMES[level] + ".MAZ").encode() + b"\0")
    result = target.call(MAZE_LOADER, name, stops=(MAZE_OBJECTS,))
    if result.status != "stopped":
        return None, result, position[0]
    width, height = target.machine.u16(sk_maps.MAP_WIDTH), target.machine.u16(sk_maps.MAP_HEIGHT)
    cells = sk_maps.unpack_grid(target.machine.read(grid, width * height * sk_maps.CELL_SIZE), width, height)
    return cells, result, position[0]


def compare_cells(expected, actual, keys=("flags", "walls", "sides")):
    differences = []
    if len(expected) != len(actual) or len(expected[0]) != len(actual[0]):
        return [("size", (len(expected[0]), len(expected)), (len(actual[0]), len(actual)))]
    for y, row in enumerate(expected):
        for x, cell in enumerate(row):
            for key in keys:
                if cell[key] != actual[y][x][key]:
                    differences.append(((x, y, key), cell[key], actual[y][x][key]))
    return differences


CELL_CALLBACKS = 0x4EF16A
FORWARD_STEP, STEP_ALLOWED, STEP_BLOCKED = 0x4726E3, 0x472750, 0x472874
LEVEL_TRANSITION = 0x492BA6
PHASE_AFTER_STEP, PHASE_MAY_OPEN = 2, 0x0F
DOS_KBHIT = 0x4A71A7


class Navigator:
    """Asks the original movement, door and cell-script code about the level a snapshot has loaded. Every probe
    is undone; an answer the code cannot reach without something outside the sandbox is None."""

    def __init__(self, target):
        self.target = target
        self.level = sk_maps.snapshot_level(target.snapshot)
        self.cells = self.level["cells"]
        target.machine.stub(DOS_KBHIT, "dos_kbhit", lambda machine: 0,
                            "INT 21h AH=0Bh (check input status); 0 means no key is waiting")

    def _probe(self, function, x, y, direction, *arguments, **options):
        machine = self.target.machine
        saved = [(a, machine.read(a, 2)) for a in (sk_maps.PLAYER_X, sk_maps.PLAYER_Y, sk_maps.PLAYER_DIR)]
        for (address, _), value in zip(saved, (x, y, direction)):
            machine.write16(address, value)
        result = self.target.call(function, *arguments, trace=emu_core.Trace(calls=False), **options)
        machine.undo(result)
        for address, data in saved:
            machine.write(address, data)
        return result

    def callback(self, x, y):
        return self.target.machine.u32(CELL_CALLBACKS + 4 * self.cells[y][x]["code"])

    def wall_allows(self, x, y, direction):
        result = self._probe(FORWARD_STEP, x, y, direction, 1, stops=(STEP_ALLOWED, STEP_BLOCKED))
        return result.stop == STEP_ALLOWED if result.status == "stopped" else None

    def door_opens(self, x, y, direction):
        result = self._probe(self.callback(x, y), x, y, direction, PHASE_MAY_OPEN)
        return bool(result.registers["eax"] & 0xFFFF) if result.status == "returned" else None

    def transition(self, x, y, direction):
        """Where the cell's script sends a player who has just stepped here facing `direction`."""
        result = self._probe(self.callback(x, y), x, y, direction, PHASE_AFTER_STEP, stops=(LEVEL_TRANSITION,))
        if result.status == "stopped":
            registers = {k: v & 0xFFFF for k, v in result.registers.items()}
            return {"x": registers["edx"], "y": registers["eax"], "dir": registers["ebx"], "level": registers["ecx"]}
        return None if result.status == "returned" else {"undetermined": result.detail}

    def doors(self):
        found = []
        for y, row in enumerate(self.cells):
            for x, cell in enumerate(row):
                for direction in range(4):
                    if cell["walls"] & sk_maps.MARK_BIT[direction]:
                        closed = bool(cell["walls"] & sk_maps.WALL_BIT[direction])
                        found.append({"x": x, "y": y, "dir": direction, "closed": closed,
                                      "opens": self.door_opens(x, y, direction)})
        return found

    def transitions(self):
        found = []
        for y, row in enumerate(self.cells):
            for x, cell in enumerate(row):
                for direction in range(4) if cell["code"] else ():
                    outcome = self.transition(x, y, direction)
                    if outcome:
                        found.append({"x": x, "y": y, "dir": direction, "code": cell["code"], "to": outcome})
        return found


def navigation_report(snapshot, exe=None, goal=None, reveal_all=False):
    target = Stonekeep(exe, snapshot)
    navigator = Navigator(target)
    player = sk_maps.player_state(target.snapshot)
    explored = sk_maps.explored_cells(navigator.cells)
    doors = navigator.doors()
    openable = {(d["x"], d["y"], d["dir"]) for d in doors if d["opens"]}
    mismatches = []
    for y, row in enumerate(navigator.cells[:-1]):
        for x in range(len(row) - 1):
            for direction in range(4):
                allowed = navigator.wall_allows(x, y, direction)
                if allowed != (not row[x]["walls"] & sk_maps.WALL_BIT[direction]):
                    mismatches.append((x, y, direction, allowed))
    report = {"player": player, "width": navigator.level["width"], "height": navigator.level["height"],
              "explored": sorted(explored), "doors": doors, "transitions": navigator.transitions(),
              "movement_checked": 4 * (len(navigator.cells) - 1) * (len(navigator.cells[0]) - 1),
              "movement_mismatches": mismatches}
    if goal:
        allowed = None if reveal_all else explored
        start = (player["x"], player["y"])
        report["goal"] = goal
        report["route_open_only"] = sk_maps.shortest_path(navigator.cells, start, goal, allowed)
        report["route_through_openable_doors"] = sk_maps.shortest_path(navigator.cells, start, goal, allowed,
                                                                       openable)
    return report, navigator


def _point(text):
    x, _, y = text.partition(",")
    return int(x), int(y)


def _number(text):
    return int(text, 0)


def _assignment(text):
    name, _, value = text.partition("=")
    if name not in emu_core.REGISTERS:
        raise argparse.ArgumentTypeError("unknown register %r" % name)
    return name, _number(value)


def _range(text):
    start, _, size = text.partition(":")
    return _number(start), _number(start) + _number(size or "4")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=default_exe())
    parser.add_argument("--game", default=sk_maps.default_game_dir())
    commands = parser.add_subparsers(dest="command", required=True)

    run = commands.add_parser("call", help="run one original function")
    run.add_argument("address", type=_number)
    run.add_argument("--snapshot", help="memory.bin or a scene_capture_N folder")
    run.add_argument("--reg", type=_assignment, action="append", default=[], help="eax=1")
    run.add_argument("--stack", type=_number, action="append", default=[])
    run.add_argument("--poke", action="append", default=[], help="address=hexbytes, applied before the call")
    run.add_argument("--stop", type=_number, action="append", default=[])
    run.add_argument("--watch-read", type=_range, action="append", default=[], help="address[:size]")
    run.add_argument("--watch-write", type=_range, action="append", default=[], help="address[:size]")
    run.add_argument("--blocks", action="store_true")
    run.add_argument("--instructions", action="store_true")
    run.add_argument("--max-instructions", type=_number, default=emu_core.Limits.instructions)
    run.add_argument("--max-blocks", type=_number, default=emu_core.Limits.blocks)
    run.add_argument("--timeout-ms", type=_number, default=emu_core.Limits.timeout_ms)
    run.add_argument("--out", help="write the structured result here instead of stdout")

    nav = commands.add_parser("shift-f8", help="run the original coordinate read-out on snapshots")
    nav.add_argument("snapshots", nargs="+")

    route = commands.add_parser("navigation", help="original movement, door and transition answers for a snapshot")
    route.add_argument("--snapshot", required=True)
    route.add_argument("--goal", type=_point, help="x,y: also search a route from the player")
    route.add_argument("--reveal-all", action="store_true", help="let the route cross unexplored cells")
    route.add_argument("--out", help="folder outside the repository for the report and map images")

    maze = commands.add_parser("maze-check", help="original MAZ loader against sk_maps on real levels")
    maze.add_argument("--snapshot", required=True, help="any in-game capture; supplies the item tables")
    maze.add_argument("levels", type=int, nargs="*")
    args = parser.parse_args(argv)

    if args.command == "call":
        try:
            limits = emu_core.Limits(instructions=args.max_instructions, timeout_ms=args.timeout_ms,
                                     blocks=args.max_blocks)
        except emu_core.EmulationError as error:
            parser.error(str(error))
        target = Stonekeep(args.exe, args.snapshot, limits)
        for poke in args.poke:
            address, _, data = poke.partition("=")
            target.machine.write(_number(address), bytes.fromhex(data))
        trace = emu_core.Trace(blocks=args.blocks, instructions=args.instructions,
                               reads=tuple(args.watch_read), writes=tuple(args.watch_write))
        result = target.call(args.address, registers=dict(args.reg), stack=args.stack, stops=args.stop, trace=trace)
        if args.out:
            with open(args.out, "w", encoding="utf-8") as stream:
                stream.write(result.to_json())
            print(result.status, result.detail)
        else:
            print(result.to_json())
        return 0 if result.complete else 1

    if args.command == "navigation":
        if args.out and sk_maps._inside_repository(args.out):
            parser.error("--out must be outside the repository: it holds proprietary map data")
        report, navigator = navigation_report(args.snapshot, args.exe, args.goal, args.reveal_all)
        if args.out:
            player = report["player"]
            path = report.get("route_through_openable_doors") or ()
            for reveal in (True, False):
                sk_maps.export_level(args.out, player["level"], "navigation", navigator.cells, player,
                                     extra={k: report[k] for k in ("doors", "transitions")}, reveal_all=reveal,
                                     route=set(path))
            with open(os.path.join(args.out, "navigation.json"), "w", encoding="utf-8") as stream:
                json.dump(report, stream, indent=1)
        else:
            print(json.dumps(report))
        locked = [d for d in report["doors"] if d["opens"] is False]
        print("movement %d checked, %d mismatches; %d door sides (%d refuse); %d transition answers; route %s"
              % (report["movement_checked"], len(report["movement_mismatches"]), len(report["doors"]), len(locked),
                 len(report["transitions"]), report.get("route_through_openable_doors", "not asked")),
              file=sys.stderr)
        return 1 if report["movement_mismatches"] else 0

    failures = 0
    if args.command == "shift-f8":
        for path in args.snapshots:
            target = Stonekeep(args.exe, path)
            text, result = shift_f8(target)
            player = sk_maps.player_state(target.snapshot)
            expected = "%s X%d Y%d %d" % (sk_maps.DIR_NAMES[player["dir"]], player["x"], player["y"], player["level"])
            ok = text == expected
            failures += not ok
            print("%s: %r %s (%s, %d block instructions)" % (path, text, "matches" if ok else "expected %r" % expected,
                                                           result.status, result.block_instructions))
    else:
        for level in args.levels or range(1, len(sk_maps.LEVEL_NAMES)):
            cells, result, consumed = original_maze_cells(level, args.snapshot, args.game, args.exe)
            if cells is None:
                failures += 1
                print("level %d: %s %s" % (level, result.status, result.detail))
                continue
            decoded = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(args.game, level)))
            differences = compare_cells(cells, decoded)
            failures += bool(differences)
            print("level %2d %-8s %2dx%-2d cells=%-4d differences=%d consumed=%d stubs=%d %s"
                  % (level, sk_maps.LEVEL_NAMES[level], len(cells[0]), len(cells), len(cells) * len(cells[0]),
                     len(differences), consumed, len(result.stubs), differences[:3] or ""))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
