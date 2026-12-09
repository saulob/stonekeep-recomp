"""Door locks under the original code: each floor's MAZ grid with the cell codes its init sets, then, for every door side,
the authorisation the door routine 0x41CE8B asks of the party's cell callback (phase 0x0F) with the cell's lock word +9 set
to -1 (locked) and to 1 (what a matching key leaves). The executable is never started."""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.dirname(HERE)]

import capstone  # noqa: E402
import emu_core  # noqa: E402
import sk_emu  # noqa: E402
import sk_maps  # noqa: E402

DOOR_ROUTINE, AUTHORISE_CALL, CURRENT_CALLBACK = 0x41CE8B, 0x41CEC2, 0x699DF4
LEVEL_INITS = 0x4EF10E
SET_CODE = 0x42DFBA
LEVEL_HANDLER = 0x699DDC
FLOOR_MUSIC, MUSIC_PLAYING = 0x4EE9AE, 0x699D58
PHASE_MAY_OPEN = 0x0F
LOCK_WORD = 9
LOCK_WORDS = (-1, 0, 1)  # locked, the MAZ default, what a matching key leaves
STACK_SPAN = 0x10000
PROBE_LIMITS = emu_core.Limits(instructions=400000, timeout_ms=5000)
GEOMETRY_LIMITS = emu_core.Limits(instructions=1000000, timeout_ms=5000)

PLAIN, WORD_LOCK, NEVER, CONDITION, UNDETERMINED = "plain", "word_lock", "never", "condition", "undetermined"


def init_codes(target, level, limit=8000):
    """The (x, y) -> code pairs a floor's init sets with immediate arguments, how many it sets otherwise, and the level
    handler it installs."""
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    address = target.machine.u32(LEVEL_INITS + 4 * level)
    registers, codes, other, handler = {}, {}, 0, None
    for _ in range(limit):
        ins = next(md.disasm(target.machine.read(address, 16), address, count=1), None)
        if ins is None:
            break
        address += ins.size
        operands = ins.op_str.split(", ")
        if ins.mnemonic == "mov" and operands[0] in ("eax", "ebx", "ecx", "edx"):
            source = operands[1]
            registers[operands[0]] = (int(source, 16) if source.startswith("0x") or source.isdigit()
                                      else registers.get(source))
        elif ins.mnemonic == "mov" and operands[0] == "dword ptr [0x%x]" % LEVEL_HANDLER:
            handler = int(operands[1], 16)
        elif ins.mnemonic == "xor" and len(operands) == 2 and operands[0] == operands[1]:
            registers[operands[0]] = 0
        elif ins.mnemonic == "call":
            if ins.op_str == "0x%x" % SET_CODE:
                x, y, code = registers.get("edx"), registers.get("eax"), registers.get("ebx")
                if None in (x, y, code):
                    other += 1
                else:
                    codes[(x, y)] = code
            registers = {}
        elif ins.mnemonic == "ret":
            break
    return codes, other, handler


class Floor:
    """Original MAZ geometry with the init's codes. Geometry-only stops before items and needs no capture."""

    def __init__(self, snapshot, level, exe=None, game=None, *, geometry_only=False):
        self.level = level
        self.target = target = sk_emu.Stonekeep(exe, snapshot)
        target.stub_group_file(sk_maps.maze_bytes(game or sk_maps.default_game_dir(), level))
        self.grid = target.allocate(sk_maps.STRIDE_LIMIT * (sk_maps.STRIDE_LIMIT + 1) * sk_maps.CELL_SIZE)
        machine = target.machine
        machine.write32(sk_maps.GRID_POINTER, self.grid)
        name = target.allocate(16)
        machine.write(name, (sk_maps.LEVEL_NAMES[level] + ".MAZ").encode() + b"\0")
        stop = 0x45DC59 if geometry_only else sk_emu.MAZE_OBJECTS
        if geometry_only:
            machine.limits = GEOMETRY_LIMITS
        result = target.call(sk_emu.MAZE_LOADER, name, stops=(stop,))
        if result.status != "stopped":
            raise emu_core.EmulationError("level %d: MAZ loader %s %s" % (level, result.status, result.detail))
        machine.write16(sk_maps.PLAYER_LEVEL, level)
        machine.limits = PROBE_LIMITS
        self.width, self.height = machine.u16(sk_maps.MAP_WIDTH), machine.u16(sk_maps.MAP_HEIGHT)
        self.codes, self.unresolved_codes, handler = init_codes(target, level)
        if handler:
            machine.write32(LEVEL_HANDLER, handler)
        # The music words as they stand on this floor, so the generic cell handler does not start a song.
        machine.write(MUSIC_PLAYING, machine.read(FLOOR_MUSIC + 4 * level, 4))
        for (x, y), code in self.codes.items():
            if 0 <= x < self.width and 0 <= y < self.height:
                machine.write16(self.cell(x, y) + 7, code)
        self.cells = sk_maps.unpack_grid(machine.read(self.grid, self.width * self.height * sk_maps.CELL_SIZE),
                                         self.width, self.height)
        target.machine.stub(sk_emu.DOS_KBHIT, "dos_kbhit", lambda m: 0,
                            "INT 21h AH=0Bh (check input status); 0 means no key is waiting")

    def cell(self, x, y):
        return self.grid + (y * self.width + x) * sk_maps.CELL_SIZE

    def callback(self, code):
        return self.target.machine.u32(sk_emu.CELL_CALLBACKS + 4 * code)

    def ask(self, x, y, direction, lock_word):
        """The phase 0x0F answer of (x, y)'s callback for the party there facing `direction`: (answer or None, writes
        outside the stack, result). Every byte it writes is put back."""
        machine, target = self.target.machine, self.target
        saved = [(a, machine.read(a, 2)) for a in (sk_maps.PLAYER_X, sk_maps.PLAYER_Y, sk_maps.PLAYER_DIR)]
        saved.append((self.cell(x, y) + LOCK_WORD, machine.read(self.cell(x, y) + LOCK_WORD, 2)))
        for (address, _), value in zip(saved, (x, y, direction, lock_word & 0xFFFF)):
            machine.write16(address, value)
        callback = self.callback(self.cells[y][x]["code"])
        machine.write32(CURRENT_CALLBACK, callback)
        result = target.call(callback, PHASE_MAY_OPEN, trace=emu_core.Trace(calls=True))
        machine.undo(result)
        for address, data in saved:
            machine.write(address, data)
        low = target.stack_top - STACK_SPAN
        writes = sorted(a for a in result.changes if not low <= a <= target.stack_top + 0x100)
        answer = result.registers["eax"] & 0xFFFF if result.status == "returned" else None
        return answer, writes, result


def classify(answers):
    """What stops a door side, from its (answer, writes, result) for each lock word in LOCK_WORDS."""
    if any(a is None for a, _, _ in answers):
        return UNDETERMINED
    locked, cleared, keyed = (bool(a) for a, _, _ in answers)
    pure = not any(w for _, w, _ in answers)
    if locked and cleared and keyed:
        return PLAIN
    if pure and not locked and cleared and keyed:
        return WORD_LOCK
    if pure and not (locked or cleared or keyed):
        return NEVER
    return CONDITION


def door_sides(floor):
    for y, row in enumerate(floor.cells):
        for x, cell in enumerate(row):
            for direction in range(4):
                if cell["walls"] & sk_maps.MARK_BIT[direction]:
                    yield x, y, direction, bool(cell["walls"] & sk_maps.WALL_BIT[direction])


def audit_floor(floor):
    sides = []
    for x, y, direction, closed in door_sides(floor):
        code = floor.cells[y][x]["code"]
        answers = [floor.ask(x, y, direction, word) for word in LOCK_WORDS]
        sides.append({"level": floor.level, "x": x, "y": y, "dir": direction, "closed": closed, "code": code,
                      "callback": "0x%08X" % floor.callback(code), "kind": classify(answers),
                      "answers": [a for a, _, _ in answers], "writes": [len(w) for _, w, _ in answers],
                      "detail": next((r.detail for _, _, r in answers if r.detail), "")})
    return sides


def lock_codes(sides):
    """Codes every one of whose door sides is a pure lock-word refusal: the cheat may answer for them."""
    kinds = {}
    for side in sides:
        if side["code"]:
            kinds.setdefault(side["code"], set()).add(side["kind"])
    return sorted(code for code, k in kinds.items() if k == {WORD_LOCK})


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshot", required=True, help="any in-game capture; supplies the item and global tables")
    parser.add_argument("--exe", default=sk_emu.default_exe())
    parser.add_argument("--game", default=sk_maps.default_game_dir())
    parser.add_argument("--out", help="JSON report, outside the repository")
    parser.add_argument("levels", type=int, nargs="*")
    args = parser.parse_args(argv)
    if args.out and sk_maps._inside_repository(args.out):
        parser.error("--out must be outside the repository: it holds proprietary map data")
    sides = []
    for level in args.levels or range(1, len(sk_maps.LEVEL_NAMES)):
        floor = Floor(args.snapshot, level, args.exe, args.game)
        found = audit_floor(floor)
        sides += found
        count = {}
        for side in found:
            if side["closed"]:
                count[side["kind"]] = count.get(side["kind"], 0) + 1
        print("level %2d %-8s codes %3d (+%d not immediate) closed door sides %s"
              % (level, sk_maps.LEVEL_NAMES[level], len(floor.codes), floor.unresolved_codes,
                 " ".join("%s=%d" % kv for kv in sorted(count.items()))), flush=True)
    codes = lock_codes(sides)
    print("lock-word codes:", " ".join(str(c) for c in codes))
    if args.out:
        with open(args.out, "w", encoding="utf-8") as stream:
            json.dump({"sides": sides, "lock_codes": codes}, stream, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
