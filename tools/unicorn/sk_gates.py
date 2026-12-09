"""Walls the original code opens for an action, run under Unicorn on a floor's MAZ grid with the cell codes its init sets: a key
used on a lock (cell phase 0x13), a pushed wall (phase 3), a wall struck (phase 0x12C), and the cells that move the party when
it walks forward (warps). Each result says how it was obtained. The executable is never started. src/runtime/gates.c holds
the proven gates; tests/test_gates.py checks them against this."""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.dirname(HERE)]

import sk_doors  # noqa: E402
import sk_emu  # noqa: E402
import sk_maps  # noqa: E402

HAND, ITEMS, ITEM_SIZE, BACKPACK, ITEM_NEXT, NO_ITEM, LIST_END = 0x69C6A8, 0x67E2E0, 0x2F, 0x69C69C, 0x18, -5, -4
PHASE_USE, PHASE_PUSH, PHASE_ENTER, PHASE_STRIKE = 0x13, 3, 2, 0x12C
WALL_MOVING = 0x69C468
ATTACKER, ATTACK_ITEMS, DAMAGE = 0x69C42A, 0x6624B4, 0x69C516  # set by the melee routine before phase 0x12C (0x437A90)
TELEPORT, LEVEL_CHANGE = 0x42C643, 0x492BA6  # (eax y, edx x, ebx facing); 0x492BA6 also ecx floor left, stack[0] floor reached
PASSAGE_CODES = {53: 0x8, 54: 0x4, 55: 0x1, 56: 0x2, 57: 0xC, 58: 0x3, 59: 0xF, 161: 0x8, 162: 0x1}
MESSAGE_TEXT = 0x48C9B2
SCRATCH_ITEM = 5
FIELD5 = 0x0B  # field 5 of 0x42C14D's table

EXECUTED, SYNTHETIC, STATIC, UNVALIDATED = "original routine executed", "proven synthetic state", "static inference", "not yet validated"


def floor_of(snapshot, level, exe, game, *, geometry_only=False):
    floor = sk_doors.Floor(snapshot, level, exe, game, geometry_only=geometry_only)
    # 0x48C9B2 only shows a message string (it ends with `ret 4` after a text call); no cell field depends on it.
    machine = floor.target.machine
    machine.stub(MESSAGE_TEXT, "message_text", lambda machine: None,
                 "shows a text message; no map cell is read after it in the key lock (static)", pop=4)
    machine.stub(0x40338B, "turn_view", lambda machine: None, "view state before the push animation; writes no cell", pop=0)
    machine.stub(0x4734D0, "push_animation", lambda machine: machine.write16(WALL_MOVING, 1),
                 "the push animation; its one effect on the cells' code is [0x69C468] = 1 (0x473550)", pop=0)
    machine.stub(0x420DA0, "redraw", lambda machine: None, "sets two redraw flags (0x69C3D2, 0x69C3D4)", pop=0)
    machine.stub(0x485325, "ambient_sound", lambda machine: None,
                 "positional ambient sound: the party's distance to a source, then a sound start; writes no cell", pop=4)
    machine.stub(0x42D454, "area_change", lambda machine: None,
                 "the floor's area table 0x4EF0B2 against 0x699D58: loads what the area entered uses (creature set, song); "
                 "called after the cell callback has written its walls", pop=0)
    machine.stub(0x424297, "screen_effect", lambda machine: None,
                 "draws a full-screen effect (0x469B72 over 320x200); saves ebx..edi, writes no cell or party word", pop=0)
    machine.stub(0x424037, "fade", lambda machine: None, "sets the fade words 0x69C4B2..0x69C4B8 and 0x69C3C6 only", pop=0)
    machine.stub(0x471E93, "palette_out", lambda machine: None, "palette fade on port 0x3C8; ends with ret 8", pop=8)
    machine.stub(0x471EC3, "palette_in", lambda machine: None, "palette fade back on port 0x3C8", pop=0)
    return floor


def walls(floor, x, y):
    return floor.target.machine.read(floor.cell(x, y) + 2, 1)[0]


def _stand(floor, x, y, direction):
    machine = floor.target.machine
    for address, value in zip((sk_maps.PLAYER_X, sk_maps.PLAYER_Y, sk_maps.PLAYER_DIR), (x, y, direction)):
        machine.write16(address, value)
    machine.write32(sk_doors.CURRENT_CALLBACK, floor.callback(floor.cells[y][x]["code"]))


def use_key(floor, x, y, direction, key_type, edge):
    """The party at (x, y) facing `direction` holds an item of `key_type` and the cell's use phase runs. `edge` is
    (x, y, dir): the walls of its two cells before and after. The key item is a scratch record that is cleared again."""
    machine = floor.target.machine
    ex, ey, ed = edge
    nx, ny = ex + sk_maps.DX[ed], ey + sk_maps.DY[ed]
    saved_hand = machine.read(HAND, 2)
    record = ITEMS + SCRATCH_ITEM * ITEM_SIZE
    saved_item = machine.read(record, ITEM_SIZE)
    machine.write(record, bytes(ITEM_SIZE))
    machine.write16(record, key_type)
    machine.write16(HAND, SCRATCH_ITEM)
    before = (walls(floor, ex, ey), walls(floor, nx, ny))
    _stand(floor, x, y, direction)
    result = floor.target.call(floor.callback(floor.cells[y][x]["code"]), PHASE_USE)
    after = (walls(floor, ex, ey), walls(floor, nx, ny))
    machine.undo(result)
    machine.write(record, saved_item)
    machine.write(HAND, saved_hand)
    return {"before": before, "after": after, "status": result.status, "how": EXECUTED}


def push_wall(floor, x, y, direction):
    """The party at (x, y) facing `direction` pushes: the cell's own wall bit before and after phase 3. The animation that
    follows waits for the game's timer, so the neighbour's bit is not reached under emulation."""
    machine = floor.target.machine
    before = walls(floor, x, y)
    _stand(floor, x, y, direction)
    result = floor.target.call(floor.callback(floor.cells[y][x]["code"]), PHASE_PUSH)
    after = walls(floor, x, y)
    machine.undo(result)
    return {"before": before, "after": after, "status": result.status, "how": EXECUTED}


def step_allowed(floor, x, y, direction):
    """The original forward step 0x4726E3: it reads the wall bit of the party's own cell only."""
    machine = floor.target.machine
    _stand(floor, x, y, direction)
    result = floor.target.call(sk_emu.FORWARD_STEP, 1,
                               stops=(sk_emu.STEP_ALLOWED, sk_emu.STEP_BLOCKED))
    machine.undo(result)
    return result.stop == sk_emu.STEP_ALLOWED if result.status == "stopped" else None


def passage(floor, x, y, direction):
    """The forward key against a pushed wall: phase 3 of the party's cell, the step, then phase 2 of the cell reached.
    Returns (crossed, walls of both cells before, walls after); everything the calls wrote is undone."""
    machine = floor.target.machine
    nx, ny = x + sk_maps.DX[direction], y + sk_maps.DY[direction]
    saved = [(a, machine.read(a, 2)) for a in (sk_maps.PLAYER_X, sk_maps.PLAYER_Y, sk_maps.PLAYER_DIR, WALL_MOVING)]
    before = (walls(floor, x, y), walls(floor, nx, ny))
    results = []
    try:
        machine.write16(WALL_MOVING, 0)
        _stand(floor, x, y, direction)
        results.append(floor.target.call(floor.callback(floor.cells[y][x]["code"]), PHASE_PUSH))
        crossed = results[-1].status == "returned" and bool(results[-1].registers["eax"] & 0xFFFF)
        crossed = crossed and step_allowed(floor, x, y, direction)
        if crossed:
            _stand(floor, nx, ny, direction)
            results.append(floor.target.call(floor.callback(floor.cells[ny][nx]["code"]), PHASE_ENTER))
            crossed = results[-1].status == "returned"
        after = (walls(floor, x, y), walls(floor, nx, ny))
    finally:
        for result in reversed(results):
            machine.undo(result)
        for address, data in saved:
            machine.write(address, data)
    return bool(crossed), before, after


def carry(floor, types):
    """The party holds types[0] in hand and the rest in the backpack, as scratch item records; returns what to put back."""
    machine = floor.target.machine
    indexes = list(range(SCRATCH_ITEM, SCRATCH_ITEM + len(types)))
    saved = [(a, machine.read(a, 2)) for a in (HAND, BACKPACK)]
    saved += [(ITEMS + i * ITEM_SIZE, machine.read(ITEMS + i * ITEM_SIZE, ITEM_SIZE)) for i in indexes]
    for i, kind in zip(indexes, types):
        machine.write(ITEMS + i * ITEM_SIZE, bytes(ITEM_SIZE))
        machine.write16(ITEMS + i * ITEM_SIZE, kind)
    rest = indexes[1:]
    machine.write16(HAND, (indexes[0] if indexes else NO_ITEM) & 0xFFFF)
    machine.write16(BACKPACK, (rest[0] if rest else LIST_END) & 0xFFFF)
    for i, index in enumerate(rest):
        machine.write16(ITEMS + index * ITEM_SIZE + ITEM_NEXT, (rest[i + 1] if i + 1 < len(rest) else LIST_END) & 0xFFFF)
    return saved


def _put_back(machine, saved):
    for address, data in reversed(saved):
        machine.write(address, data)


def _moved_to(floor, result):
    if result.status != "stopped":
        return None if result.status == "returned" else {"undetermined": "%s %s" % (result.status, result.detail)}
    registers = {k: v & 0xFFFF for k, v in result.registers.items()}
    where = {"x": registers["edx"], "y": registers["eax"], "dir": registers["ebx"], "level": floor.level}
    if result.stop == LEVEL_CHANGE:
        where["level"] = floor.target.machine.u16(result.registers["esp"] + 4)
    return where


def warp(floor, x, y, direction, types=()):
    """The forward key's phase 3 at (x, y) facing `direction` with `types` carried: where the party is sent, or None."""
    machine = floor.target.machine
    saved = carry(floor, list(types))
    saved += [(a, machine.read(a, 2)) for a in (sk_maps.PLAYER_X, sk_maps.PLAYER_Y, sk_maps.PLAYER_DIR)]
    try:
        _stand(floor, x, y, direction)
        result = floor.target.call(floor.callback(floor.cells[y][x]["code"]), PHASE_PUSH, stops=(TELEPORT, LEVEL_CHANGE))
        where = _moved_to(floor, result)
        machine.undo(result)
        return where
    finally:
        _put_back(machine, saved)


def push_and_enter(floor, x, y, direction, push=True):
    """The forward key at (x, y) facing `direction` (phase 3, unless `push` is false) and phase 2 of the cell ahead: where the
    party is sent, or None."""
    machine = floor.target.machine
    nx, ny = x + sk_maps.DX[direction], y + sk_maps.DY[direction]
    saved = [(a, machine.read(a, 2)) for a in (sk_maps.PLAYER_X, sk_maps.PLAYER_Y, sk_maps.PLAYER_DIR)]
    results = []
    try:
        if push:
            _stand(floor, x, y, direction)
            results.append(floor.target.call(floor.callback(floor.cells[y][x]["code"]), PHASE_PUSH))
        _stand(floor, nx, ny, direction)
        results.append(floor.target.call(floor.callback(floor.cells[ny][nx]["code"]), PHASE_ENTER, stops=(TELEPORT, LEVEL_CHANGE)))
        return _moved_to(floor, results[-1])
    finally:
        for result in reversed(results):
            machine.undo(result)
        _put_back(machine, saved)


def strike(floor, x, y, direction, weapon, damage, hit_points=None):
    """Phase 0x12C at (x, y) facing `direction`, the first member striking with `weapon` for `damage`: the walls of the cell
    and of the one ahead before and after, and the cell's field 5 after. `hit_points` sets field 5 first."""
    machine = floor.target.machine
    nx, ny = x + sk_maps.DX[direction], y + sk_maps.DY[direction]
    field5 = floor.cell(x, y) + FIELD5
    saved = carry(floor, [weapon])
    saved += [(a, machine.read(a, 2)) for a in (ATTACKER, ATTACK_ITEMS, DAMAGE, field5)]
    try:
        machine.write16(ATTACKER, 0)
        machine.write16(ATTACK_ITEMS, SCRATCH_ITEM)
        machine.write16(DAMAGE, damage)
        if hit_points is not None:
            machine.write16(field5, hit_points)
        before = (walls(floor, x, y), walls(floor, nx, ny))
        _stand(floor, x, y, direction)
        result = floor.target.call(floor.callback(floor.cells[y][x]["code"]), PHASE_STRIKE)
        after = (walls(floor, x, y), walls(floor, nx, ny))
        left = machine.u16(field5)
        machine.undo(result)
        return {"before": before, "after": after, "hit_points": left, "status": result.status, "how": EXECUTED}
    finally:
        _put_back(machine, saved)


def components(floor, passable_doors=True):
    """Regions of walkable cells joined by open sides (and closed doors when allowed), from the grid as it stands."""
    width, height = floor.width, floor.height

    def walkable(x, y):
        if not (0 <= x < width and 0 <= y < height):
            return False
        c = floor.cells[y][x]
        w = walls(floor, x, y)
        return not c["flags"] & sk_maps.BOUNDARY and ((w & 0x0F) != 0x0F or w & 0xF0)

    def side(x, y, d):
        w = walls(floor, x, y)
        blocked, door = w & sk_maps.WALL_BIT[d], w & (sk_maps.WALL_BIT[d] << 4)
        return "wall" if blocked and not door else "door" if blocked else "open"

    seen, count = {}, 0
    for y in range(height):
        for x in range(width):
            if (x, y) in seen or not walkable(x, y):
                continue
            count += 1
            seen[(x, y)] = count
            stack = [(x, y)]
            while stack:
                cx, cy = stack.pop()
                for d in range(4):
                    nx, ny = cx + sk_maps.DX[d], cy + sk_maps.DY[d]
                    if (nx, ny) in seen or not walkable(nx, ny):
                        continue
                    kinds = (side(cx, cy, d), side(nx, ny, (d + 2) & 3))
                    if "wall" in kinds or ("door" in kinds and not passable_doors):
                        continue
                    seen[(nx, ny)] = count
                    stack.append((nx, ny))
    return seen


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshot", required=True, help="any in-game capture; supplies the item and global tables")
    parser.add_argument("--exe", default=os.path.join(sk_maps.default_game_dir(), "SK.EXE"))
    parser.add_argument("--game", default=sk_maps.default_game_dir())
    args = parser.parse_args(argv)
    floor = floor_of(args.snapshot, 2, args.exe, args.game)
    regions = components(floor)
    print(json.dumps({"start": regions.get((2, 7)), "runecaster": regions.get((11, 14)), "carrier": regions.get((21, 5))}))
    for key in (158, 159):
        print("key", key, use_key(floor, 6, 19, 2, key, (4, 19, 3)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
