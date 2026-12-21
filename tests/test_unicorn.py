"""Headless checks of the development-only Unicorn tools; run them with the research environment's Python
(tools/setup.ps1 -Research). Engine tests need only Unicorn; the others read the
installed game (STONEKEEP_GAME) and Alt+F8 captures (STONEKEEP_SCENE_CAPTURES) and are skipped without them.
Nothing is written outside temporary folders."""
import contextlib
import importlib.metadata
import io
import json
import os
import re
import struct
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tools", "unicorn"), os.path.join(ROOT, "tools")]

try:
    import emu_core
    import setup_env
    import sk_diff
    import sk_emu
    import sk_maps
    import sk_sprites
except ImportError as error:
    raise unittest.SkipTest("use the research environment (tools/setup.ps1 -Research): %s" % error)

CODE, STACK, STACK_TOP = 0x100000, 0x200000, 0x200F00
GAME = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
EXE = sk_maps.game_exe(GAME)
HAS_GAME = os.path.isfile(EXE)


def capture_folders():
    return [d for d in sk_maps.capture_folders(os.environ.get("STONEKEEP_SCENE_CAPTURES"))
            if os.path.isfile(os.path.join(d, "memory.bin"))]


def run(code, limits=None, **options):
    machine = emu_core.Machine(limits)
    machine.map("code", CODE, emu_core.PAGE, "rx", bytes.fromhex(code))
    machine.map("stack", STACK, emu_core.PAGE, "rw")
    return machine, machine.call(CODE, stack_top=STACK_TOP, **options)


class EngineTests(unittest.TestCase):
    def test_registers_stack_and_return(self):
        # mov eax, [esp+4] ; add eax, ecx ; ret 4
        _, result = run("8B442404 01C8 C20400", registers={"ecx": 5}, stack=[37])
        self.assertEqual("returned", result.status)
        self.assertEqual(42, result.registers["eax"])
        self.assertEqual(STACK_TOP, result.registers["esp"])

    def test_same_input_gives_the_same_result(self):
        first, second = (run("A300002000 C3", registers={"eax": 7})[1] for _ in range(2))
        self.assertEqual(first.to_dict(), second.to_dict())
        self.assertEqual("0x00200000", json.loads(first.to_json())["changes"][0]["address"])

    def test_instruction_limit_stops_after_that_many_instructions(self):
        # inc eax ; jmp back
        _, result = run("40 EBFD", emu_core.Limits(instructions=1001))
        self.assertEqual(("instruction_limit", 501), (result.status, result.registers["eax"]))
        _, result = run("40" * 50 + "C3", emu_core.Limits(instructions=10))
        self.assertEqual(("instruction_limit", 10), (result.status, result.registers["eax"]))
        self.assertGreater(result.block_instructions, 10)

    def test_each_repeated_string_step_counts_as_an_instruction(self):
        _, result = run("F3AA C3", emu_core.Limits(instructions=100), registers={"ecx": 1000, "edi": STACK})
        self.assertEqual(("instruction_limit", 900), (result.status, result.registers["ecx"]))

    def test_block_limit(self):
        _, result = run("40 EBFD", emu_core.Limits(blocks=5))
        self.assertEqual(("block_limit", 5, 5), (result.status, result.executed_blocks, result.registers["eax"]))

    def test_timeout(self):
        _, result = run("EBFE", emu_core.Limits(instructions=0xFFFFFFF0, blocks=0x7FFFFFFF, timeout_ms=50))
        self.assertEqual("timeout", result.status)

    def test_written_and_demand_mapped_memory_are_bounded(self):
        _, result = run("F3AA C3", emu_core.Limits(written_bytes=256), registers={"ecx": 0x800, "edi": STACK})
        self.assertEqual("memory_limit", result.status)
        self.assertLess(len(result.written), 300)
        machine = emu_core.Machine(emu_core.Limits(mapped_bytes=3 * emu_core.PAGE))
        machine.map("code", CODE, emu_core.PAGE, "rx", bytes.fromhex("A100003000C3"))
        machine.map("stack", STACK, emu_core.PAGE, "rw")
        machine.authorise({0x300000: bytes(emu_core.PAGE)})
        self.assertEqual("memory_limit", machine.call(CODE, stack_top=STACK_TOP).status)

    def test_a_zero_limit_cannot_mean_unlimited(self):
        for name in vars(emu_core.Limits()):
            with self.assertRaises(emu_core.EmulationError, msg=name):
                emu_core.Limits(**{name: 0})

    def test_invalid_accesses_stop_the_run(self):
        for code in ("A100100000 C3", "C7050000100001000000 C3", "FF2500002000"):
            _, result = run(code)
            self.assertEqual("invalid_access", result.status, code)
            self.assertFalse(result.complete)

    def test_unknown_externals_and_unsupported_instructions(self):
        for code, status in (("CD21", "unknown_external"), ("EC C3", "unknown_external"),
                             ("0F0B", "unsupported_instruction"), ("F4", "unsupported_instruction")):
            self.assertEqual(status, run(code)[1].status, code)

    def test_memory_limit_and_overlap_are_refused(self):
        machine = emu_core.Machine(emu_core.Limits(mapped_bytes=4 * emu_core.PAGE))
        machine.map("one", CODE, emu_core.PAGE)
        with self.assertRaises(emu_core.EmulationError):
            machine.map("again", CODE, emu_core.PAGE)
        with self.assertRaises(emu_core.EmulationError):
            machine.map("big", STACK, 4 * emu_core.PAGE)
        with self.assertRaises(emu_core.EmulationError):
            machine.read(0x300000, 4)

    def test_authorised_pages_appear_only_when_touched(self):
        machine = emu_core.Machine()
        machine.map("code", CODE, emu_core.PAGE, "rx", bytes.fromhex("A100003000C3"))
        machine.map("stack", STACK, emu_core.PAGE, "rw")
        machine.authorise({0x300000: b"\x2A" + bytes(emu_core.PAGE - 1)})
        result = machine.call(CODE, stack_top=STACK_TOP)
        self.assertEqual((0x2A, [0x300000]), (result.registers["eax"], result.demand_pages))

    def test_stubs_need_evidence_are_reported_and_fail_closed(self):
        machine = emu_core.Machine()
        machine.map("code", CODE, emu_core.PAGE, "rx", bytes.fromhex("E8FB0F0000 C3"))
        machine.map("stack", STACK, emu_core.PAGE, "rw")
        with self.assertRaises(emu_core.EmulationError):
            machine.stub(CODE + 0x1000, "x", lambda m: 0, "")
        machine.stub(CODE + 0x1000, "answer", lambda m: 9, "test double")
        machine.map("far", CODE + 0x1000, emu_core.PAGE, "rx", b"\xC3")
        result = machine.call(CODE, stack_top=STACK_TOP)
        self.assertEqual(("returned", 9, True), (result.status, result.registers["eax"],
                                                 result.to_dict()["depends_on_stubs"]))
        machine.stub(CODE + 0x1000, "broken", lambda m: 1 // 0, "test double")
        self.assertEqual("stub_error", machine.call(CODE, stack_top=STACK_TOP).status)


class EnvironmentTests(unittest.TestCase):
    def test_setup_refuses_anything_but_a_dedicated_folder(self):
        with tempfile.TemporaryDirectory() as directory:
            occupied = os.path.join(directory, "occupied")
            with open(occupied, "w", encoding="ascii"):
                pass
            for path in ("", " ", ".", "..", os.path.join(directory, ".."), ROOT, os.path.dirname(ROOT),
                         os.path.join(ROOT, ".git", "venv"), os.path.join(ROOT, ".claude"),
                         os.path.join(ROOT, "build"), os.path.join(ROOT, "tools", "venv"), directory, occupied):
                with self.assertRaises(ValueError, msg=repr(path)):
                    setup_env.checked_target(path)
            for name in ("new", "empty", "existing"):
                path = os.path.join(directory, name)
                if name != "new":
                    os.mkdir(path)
                if name == "existing":
                    with open(os.path.join(path, "pyvenv.cfg"), "w", encoding="ascii"):
                        pass
                self.assertEqual(os.path.realpath(path), setup_env.checked_target(path))
        self.assertTrue(setup_env.checked_target(setup_env.DEFAULT))

    def test_requirements_pin_the_research_versions(self):
        lines = []
        for path in (setup_env.REQUIREMENTS, os.path.join(ROOT, "tools", "requirements.txt")):
            with open(path, encoding="utf-8") as stream:
                lines += stream.read().split()
        for pin in ("unicorn==2.1.4", "capstone==5.0.7", "../requirements.txt"):
            self.assertIn(pin, lines)

    @unittest.skipUnless(sys.prefix != sys.base_prefix, "not running in a virtual environment")
    def test_the_environment_holds_the_pins(self):
        for name, version in (("unicorn", "2.1.4"), ("capstone", "5.0.7")):
            self.assertEqual(version, importlib.metadata.version(name), name)


class SeparationTests(unittest.TestCase):
    def test_unicorn_stays_out_of_the_game(self):
        for name in ("tools/requirements.txt", "tools/build.ps1", "CMakeLists.txt"):
            with open(os.path.join(ROOT, name), encoding="utf-8", errors="replace") as stream:
                text = stream.read().lower()
            if name == "CMakeLists.txt":
                text = re.sub(r"\S*_unicorn\b", "", text)
            self.assertNotIn("unicorn", text, name)

    def test_exports_are_refused_inside_the_repository(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            sk_maps.main(["--out", os.path.join(ROOT, "build", "maps"), "--level", "1"])


@unittest.skipUnless(HAS_GAME, "no installed game")
class GameTests(unittest.TestCase):
    def test_other_executables_are_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "SK.EXE")
            with open(EXE, "rb") as stream:
                data = bytearray(stream.read())
            data[-1] ^= 1
            with open(path, "wb") as stream:
                stream.write(data)
            with self.assertRaisesRegex(emu_core.EmulationError, "unsupported SK.EXE"):
                sk_emu.Stonekeep(path)

    def test_segments_follow_the_executable(self):
        target = sk_emu.Stonekeep(EXE)
        regions = {r.name: r for r in target.machine.regions}
        self.assertEqual((0x400000, "rx"), (regions["object1"].start, regions["object1"].perms))
        self.assertEqual("rw", regions["object3"].perms)
        self.assertEqual("object3", target.machine.region_of(target.stack_top).name)
        self.assertEqual("invalid_access", target.call(0x4E0000).status)

    def test_original_name_hash_matches_the_group_directory(self):
        with open(sk_maps._find(GAME, "CD", "DATA", "GROUP15"), "rb") as stream:
            data = stream.read()
        target = sk_emu.Stonekeep(EXE)
        count = struct.unpack_from("<H", data)[0]
        for index in range(count):
            entry = data[2 + index * 22:24 + index * 22]
            target.machine.write(sk_emu.SCRATCH, entry[:13].split(b"\0")[0] + b"\0")
            result = target.call(sk_diff.XOR_HASH, sk_emu.SCRATCH)
            self.assertEqual(("returned", entry[13]), (result.status, result.registers["eax"] & 0xFF))
        self.assertGreater(count, 0)

    def test_every_floor_resource_is_consumed_exactly(self):
        for level in range(1, len(sk_maps.LEVEL_NAMES)):
            maze = sk_maps.parse_maze(sk_maps.maze_bytes(GAME, level))
            self.assertEqual(maze["size"], maze["consumed"], sk_maps.LEVEL_NAMES[level])

    def test_map_export_writes_inspectable_files(self):
        with tempfile.TemporaryDirectory() as directory:
            cells = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(GAME, 1)))
            stem = sk_maps.export_level(directory, 1, "maze", cells)
            with open(stem + ".json", encoding="utf-8") as stream:
                self.assertEqual(len(cells) * len(cells[0]), len(json.load(stream)["cells"]))
            self.assertTrue(os.path.getsize(stem + ".png") and os.path.getsize(stem + ".txt"))


@unittest.skipUnless(HAS_GAME and capture_folders(), "no installed game or captures")
class CaptureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.capture = capture_folders()[-1]

    def test_shift_f8_reads_the_captured_player(self):
        target = sk_emu.Stonekeep(EXE, self.capture)
        text, result = sk_emu.shift_f8(target)
        player = sk_maps.player_state(target.snapshot)
        self.assertEqual("stopped", result.status)
        self.assertEqual("%s X%d Y%d %d" % (sk_maps.DIR_NAMES[player["dir"]], player["x"], player["y"],
                                           player["level"]), text)

    def test_original_loader_agrees_with_the_decoder_on_two_floors(self):
        for level in (1, 15):
            cells, result, _ = sk_emu.original_maze_cells(level, self.capture, GAME, EXE)
            self.assertEqual("stopped", result.status, result.detail)
            decoded = sk_maps.maze_cells(sk_maps.parse_maze(sk_maps.maze_bytes(GAME, level)))
            self.assertEqual([], sk_emu.compare_cells(cells, decoded)[:5])

    def test_original_forward_step_obeys_the_wall_bits(self):
        navigator = sk_emu.Navigator(sk_emu.Stonekeep(EXE, self.capture))
        for x, y in sorted(sk_maps.explored_cells(navigator.cells)):
            for direction in range(4):
                blocked = bool(navigator.cells[y][x]["walls"] & sk_maps.WALL_BIT[direction])
                self.assertEqual(not blocked, navigator.wall_allows(x, y, direction), (x, y, direction))

    def test_isolated_call_records_reads_and_exports(self):
        target = sk_emu.Stonekeep(EXE, self.capture)
        pointer = sk_maps.GRID_POINTER
        result = target.call(sk_emu.CELL_AT, 1, 2, trace=emu_core.Trace(reads=((pointer, pointer + 4),)))
        grid = target.snapshot.u32(pointer)
        width = target.snapshot.s16(sk_maps.MAP_WIDTH)
        self.assertEqual(("returned", grid + (width + 2) * sk_maps.CELL_SIZE),
                         (result.status, result.registers["eax"]))
        self.assertEqual("read", json.loads(result.to_json())["accesses"][0]["kind"])

    @unittest.skipUnless(sk_diff.find_compiler() and os.path.isdir(sk_diff.GENERATED), "no compiler or lifted code")
    def test_differential_agrees_and_notices_a_planted_difference(self):
        target = sk_emu.Stonekeep(EXE, self.capture)
        cases = [sk_diff.Case(sk_diff.CELL_GET, (2, y, 3)) for y in range(1, 8)]
        with tempfile.TemporaryDirectory(prefix="skdiff-") as directory:
            executable, warnings, _ = sk_diff.build_host([sk_diff.CELL_GET], directory)
            pages = sk_diff.guest_pages(target)
            same = sk_diff.run_lifted(executable, target, pages, cases, directory)
            width = target.snapshot.s16(sk_maps.MAP_WIDTH)
            wall = target.snapshot.u32(sk_maps.GRID_POINTER) + (3 * width + 3) * sk_maps.CELL_SIZE + 2
            altered = [sk_diff.Case(c.function, c.arguments, [(wall, bytes([target.machine.read(wall, 1)[0] ^ 1]))])
                       for c in cases]
            planted = sk_diff.run_lifted(executable, target, pages, altered, directory)
        self.assertEqual([], warnings)
        originals = [sk_diff.run_original(target, case) for case in cases]
        clean = [sk_diff.compare(c, *o, lifted) for c, o, lifted in zip(cases, originals, same)]
        self.assertEqual([], [r for r in clean if r["contract"]])
        dirty = [sk_diff.compare(c, *o, lifted) for c, o, lifted in zip(cases, originals, planted)]
        self.assertEqual(1, sum(bool(r["contract"]) for r in dirty))

    def test_generated_sprite_code_draws_the_captured_pixels(self):
        for folder in capture_folders():
            path = os.path.join(folder, "blits.bin")
            blits = [b for b in sk_sprites.read_blits(path) if b.source_complete] if os.path.isfile(path) else []
            if blits:
                break
        else:
            self.skipTest("no captured blit with complete input")
        replayer = sk_sprites.Replayer(os.path.join(folder, "memory.bin"), EXE)
        blit = max(blits, key=lambda b: len(b.stores))
        report = replayer.replay(blit)
        self.assertTrue(report["match"], report)
        self.assertEqual(report, replayer.replay(blit))
        address, pixel = blit.reads[0]
        altered = bytearray(blit.source)
        altered[address - blit.source_va] = pixel ^ 0x55
        blit.source = bytes(altered)
        self.assertFalse(replayer.replay(blit)["match"])


DAMAGE_ROUTINE, PARTY_RECORDS, RECORD_SIZE = 0x4367A0, 0x69A1E0, 0x4CF
HEALTH_OFFSET, MAX_HEALTH_OFFSET, DRAKE_ID = 0x145, 0x147, 7
SPEECH_BUSY = 0x6386AC
ITEM_CHECK, RANDOM, MESSAGE, DEATH_SOUND = 0x45B06F, 0x4A70B6, 0x48C984, 0x46FB7D
COMPANION_DEATH, FARLI_ID = 0x479397, 8
STACK_ARGUMENT_CALLEES = {0x4751C3: 4}


@unittest.skipUnless(HAS_GAME and capture_folders(), "no installed game or captures")
class DamageRoutineTests(unittest.TestCase):
    """0x4367A0, the only place a party member's health drops, against the host's Infinite Health override
    (infinite_health.c: lend the routine the damage, run it, put the health back)."""

    @classmethod
    def setUpClass(cls):
        cls.capture = capture_folders()[-1]

    def party(self, slot):
        return PARTY_RECORDS + slot * RECORD_SIZE

    def run_hit(self, slot, damage, protected, *, item_cancels=False, record=None, health=None):
        target = sk_emu.Stonekeep(EXE, self.capture)
        machine, calls = target.machine, []
        base = self.party(slot)
        if record is not None:
            machine.write16(base, record)
        if health is not None:
            machine.write16(base + HEALTH_OFFSET, health)
        for index in range(-8, 8):  # a character's pain voice waits for the one that speaks: no voice to stub
            machine.write16(SPEECH_BUSY + 2 * index, 1)
        for address in range(DAMAGE_ROUTINE, 0x4369FC):
            instruction = machine.instruction_at(address)
            if instruction is None or instruction.mnemonic != "call" or not instruction.op_str.startswith("0x"):
                continue
            callee = int(instruction.op_str, 16)

            def handler(m, callee=callee):
                calls.append((callee, m.reg("eax") & 0xFFFF))
                if callee == ITEM_CHECK:
                    return 1 if item_cancels else 0
                if callee == RANDOM:
                    return 0
                return 0

            machine.stub(callee, "callee_%X" % callee, handler,
                         "a side effect of the hit (sound, message, display), recorded and not run",
                         STACK_ARGUMENT_CALLEES.get(callee, 0))
        before = machine.u16(base + HEALTH_OFFSET)
        if protected:
            machine.write16(base + HEALTH_OFFSET, before + damage)
        result = target.call(DAMAGE_ROUTINE, slot, damage)
        self.assertEqual("returned", result.status, result.detail)
        after = machine.u16(base + HEALTH_OFFSET)
        if protected:
            machine.write16(base + HEALTH_OFFSET, before)
            after = before
        return before, after, calls, machine.u16(base + MAX_HEALTH_OFFSET), machine.u16(base)

    def test_the_captured_party_has_drake_in_slot_zero(self):
        machine = sk_emu.Stonekeep(EXE, self.capture).machine
        self.assertEqual(DRAKE_ID, machine.u16(PARTY_RECORDS))
        self.assertGreater(machine.u16(PARTY_RECORDS + HEALTH_OFFSET), 0)

    def test_the_original_subtracts_clamps_and_kills(self):
        before, after, calls, maximum, _ = self.run_hit(0, 5, False)
        self.assertEqual(before - 5, after)
        self.assertGreaterEqual(maximum, before)
        self.assertTrue(any(c == 0x45AF9F for c, _ in calls), "the reactions to a hit run")
        before, after, calls, _, _ = self.run_hit(0, 0, False)
        self.assertEqual(before, after)
        self.assertEqual([], [c for c, _ in calls if c == 0x45AF9F], "damage 0 leaves early, with no reaction")
        _, after, calls, _, _ = self.run_hit(0, 1000, False)
        self.assertEqual(0, after)
        self.assertIn((DEATH_SOUND, 0x66), calls)
        self.assertTrue(any(c == MESSAGE and a in (0xF5, 0xF6) for c, a in calls), "Drake's death cry")

    def test_the_override_keeps_health_and_every_reaction(self):
        _, _, plain, _, _ = self.run_hit(0, 5, False)
        before, after, calls, maximum, _ = self.run_hit(0, 5, True)
        self.assertEqual(before, after)
        self.assertEqual(plain, calls, "the same calls in the same order as an unprotected hit")
        self.assertGreaterEqual(maximum, before)

    def test_the_override_holds_against_lethal_damage(self):
        _, _, plain, _, _ = self.run_hit(0, 5, True)
        before, after, calls, _, _ = self.run_hit(0, 30000, True)
        self.assertEqual(before, after)
        self.assertNotIn((DEATH_SOUND, 0x66), calls, "Drake does not die")
        self.assertEqual(plain, calls, "a lethal hit reacts like any other")
        before, after, calls, _, _ = self.run_hit(0, before, True)
        self.assertEqual(before, after, "damage equal to his health does not kill either")

    def test_the_item_that_cancels_a_hit_needs_the_health_put_back(self):
        before, after, _, _, _ = self.run_hit(0, 9, False, item_cancels=True)
        self.assertEqual(before, after)
        before, after, _, _, _ = self.run_hit(0, 9, True, item_cancels=True)
        self.assertEqual(before, after, "the loan is returned even when the routine took none of it")

    def test_a_companion_in_another_slot_takes_the_damage(self):
        # With Infinite Ally Health off the host lends nothing: slot 1 runs the routine as it is.
        before, after, _, _, record = self.run_hit(1, 15, False, record=FARLI_ID, health=40)
        self.assertEqual(FARLI_ID, record)
        self.assertEqual(25, after)
        _, after, calls, _, _ = self.run_hit(1, 100, False, record=FARLI_ID, health=40)
        self.assertEqual(0, after)
        self.assertIn(COMPANION_DEATH, [c for c, _ in calls], "a companion at 0 health falls")

    def test_a_protected_companion_keeps_health_and_every_reaction(self):
        _, _, plain, _, _ = self.run_hit(1, 5, False, record=FARLI_ID, health=40)
        before, after, calls, maximum, _ = self.run_hit(1, 5, True, record=FARLI_ID, health=40)
        self.assertEqual(before, after)
        self.assertEqual(plain, calls, "the same calls in the same order as an unprotected hit")
        self.assertGreaterEqual(maximum, before)

    def test_a_protected_companion_holds_against_lethal_damage(self):
        _, _, plain, _, _ = self.run_hit(1, 5, True, record=FARLI_ID, health=40)
        before, after, calls, _, _ = self.run_hit(1, 30000, True, record=FARLI_ID, health=40)
        self.assertEqual(before, after)
        self.assertNotIn(COMPANION_DEATH, [c for c, _ in calls], "Farli does not fall")
        self.assertEqual(plain, calls, "a lethal hit reacts like any other")
        before, after, calls, _, _ = self.run_hit(1, 40, True, record=FARLI_ID, health=40)
        self.assertEqual(before, after, "damage equal to her health does not kill either")
        self.assertNotIn(COMPANION_DEATH, [c for c, _ in calls])

    def test_the_item_that_cancels_a_hit_needs_the_companions_health_put_back(self):
        before, after, _, _, _ = self.run_hit(1, 9, True, item_cancels=True, record=FARLI_ID, health=40)
        self.assertEqual(before, after, "the loan is returned even when the routine took none of it")


ACTORS, ACTOR_SIZE, PENDING, ACTOR_HEALTH = 0x6771F8, 0x111, 0x62, 0x46
MONSTER_DAMAGE, QUEUE_DAMAGE, HIT_SOUND, REACTION, SHARGA = 0x4156C2, 0x4359B0, 0x484B41, 0x468510, 8


def scaled(factor, damage, pending):
    """sk_damage_scaled (damage_multiplier.c)."""
    if damage <= 0 or factor <= 1:
        return damage
    return min(damage * factor, 32767 - max(pending, 0))


@unittest.skipUnless(HAS_GAME and capture_folders(), "no installed game or captures")
class MonsterDamageTests(unittest.TestCase):
    """0x4156C2 (armor, then 0x4359B0 queues the damage on the creature) against the host's Damage Multiplier
    (damage_multiplier.c scales the argument of 0x4359B0 and nothing else)."""

    @classmethod
    def setUpClass(cls):
        cls.capture = capture_folders()[-1]
        machine = sk_emu.Stonekeep(EXE, cls.capture).machine
        cls.sharga = next((i for i in range(0x60)
                           if machine.u16(ACTORS + i * ACTOR_SIZE) == SHARGA and machine.u16(ACTORS + i * ACTOR_SIZE + ACTOR_HEALTH) > 0), None)
        if cls.sharga is None:
            raise unittest.SkipTest("the capture holds no Sharga")

    def target(self):
        target = sk_emu.Stonekeep(EXE, self.capture)
        target.machine.stub(HIT_SOUND, "hit_sound", lambda m: 0, "a sound, not the damage", 0)
        return target

    def strike(self, components, *, queue=False):
        target = self.target()
        machine, queued = target.machine, []
        if queue:
            def handler(m):
                queued.append((m.reg("eax") & 0xFFFF, m.reg("edx") & 0xFFFF))
                return 0
            machine.stub(QUEUE_DAMAGE, "queue", handler, "records what 0x4359B0 is asked, to run it with another amount", 0)
        else:
            machine.stub(REACTION, "reaction", lambda m: 0, "the creature's visual reaction", 0)
        base = ACTORS + self.sharga * ACTOR_SIZE
        result = target.call(MONSTER_DAMAGE, self.sharga, 0, 0, 0, *components, 1, 1)
        self.assertEqual("returned", result.status, result.detail)
        return result.registers["eax"] & 0xFFFF, machine.u16(base + PENDING), machine.u16(base + ACTOR_HEALTH), queued

    def test_a_weak_hit_is_absorbed_by_the_armor(self):
        for components in ((2, 0, 0), (4, 0, 0)):
            returned, pending, health, _ = self.strike(components)
            self.assertEqual((0, 0), (returned, pending), "bare hands do nothing to a Sharga's armor")
            self.assertGreater(health, 0)

    def test_a_strong_hit_queues_the_damage_after_armor(self):
        returned, pending, health, _ = self.strike((20, 0, 0))
        self.assertGreater(returned, 0)
        self.assertLess(returned, 20, "the armor took its share")
        self.assertEqual(returned, pending)
        self.assertEqual(returned, self.strike((20, 0, 0))[1], "the same hit, the same result")

    def test_the_health_is_not_touched_by_the_hit_only_queued(self):
        _, pending, health, _ = self.strike((40, 0, 0))
        machine = self.target().machine
        self.assertEqual(machine.u16(ACTORS + self.sharga * ACTOR_SIZE + ACTOR_HEALTH), health)
        self.assertGreater(pending, 0)

    def test_the_routine_returns_the_unscaled_sum_whatever_the_queue_is_given(self):
        returned, _, _, queued = self.strike((20, 0, 0), queue=True)
        self.assertEqual([(self.sharga, returned)], queued, "0x4359B0 is asked once, with the final damage")
        self.assertGreater(returned, 0)
        plain = self.strike((20, 0, 0))[0]
        self.assertEqual(plain, returned, "the same sum whether or not the queue is stubbed")

    def test_scaling_the_queued_amount_matches_the_hosts_arithmetic(self):
        for factor in (1, 2, 4, 6, 10, 100):
            for components in ((20, 0, 0), (40, 0, 0)):
                damage = self.strike(components)[0]
                target = self.target()
                machine = target.machine
                machine.stub(REACTION, "reaction", lambda m: 0, "the creature's visual reaction", 0)
                result = target.call(QUEUE_DAMAGE, self.sharga, scaled(factor, damage, 0))
                self.assertEqual("returned", result.status, result.detail)
                pending = machine.u16(ACTORS + self.sharga * ACTOR_SIZE + PENDING)
                self.assertEqual(damage * factor, pending, "x%d of %d" % (factor, damage))
                self.assertLess(pending, 0x8000, "never negative as the tick reads it")

    def test_a_hundred_times_a_huge_hit_saturates_and_stays_positive(self):
        target = self.target()
        machine = target.machine
        machine.stub(REACTION, "reaction", lambda m: 0, "the creature's visual reaction", 0)
        result = target.call(QUEUE_DAMAGE, self.sharga, scaled(100, 5000, 0))
        self.assertEqual("returned", result.status, result.detail)
        self.assertEqual(32767, machine.u16(ACTORS + self.sharga * ACTOR_SIZE + PENDING))

    def test_zero_is_never_made_positive(self):
        target = self.target()
        machine = target.machine
        machine.stub(REACTION, "reaction", lambda m: 0, "the creature's visual reaction", 0)
        target.call(QUEUE_DAMAGE, self.sharga, scaled(100, 0, 0))
        self.assertEqual(0, machine.u16(ACTORS + self.sharga * ACTOR_SIZE + PENDING))

    def test_the_effect_record_stores_its_owner_where_the_host_reads_it(self):
        machine = self.target().machine
        owner_slot, owner_kind = machine.instruction_at(0x4656E2), machine.instruction_at(0x4656EA)
        self.assertEqual("mov", owner_slot.mnemonic)
        self.assertIn("+ 0x51]", owner_slot.op_str)
        self.assertEqual("mov", owner_kind.mnemonic)
        self.assertIn("+ 0x4f]", owner_kind.op_str)

    def test_the_melee_routine_calls_the_damage_routine(self):
        machine = self.target().machine
        call = machine.instruction_at(0x415691)
        self.assertEqual(("call", "0x4156c2"), (call.mnemonic, call.op_str))


PARTY_HANDS, ITEM_TYPES, ITEM_STRIDE, RANDOM_SEED = 0x69A2E5, 0x4ED785, 0x1C, 0x4F8EBC
MELEE_SWING, MELEE_COMPONENTS, STARTER_WEAPON, FIST_ID = 0x415607, 0x41554E, 62, -1000 & 0xFFFF


@unittest.skipUnless(HAS_GAME and capture_folders(), "no installed game or captures")
class UnarmedDamageTests(unittest.TestCase):
    """Unarmed Damage against the original: the swing's components (0x41554E) for the empty hand and for Drake's starting
    weapon, what a Sharga's armor leaves of each (0x4156C2), and the punches that kill a 40 HP Sharga when the host
    swaps the hand's record for the weapon's in that one call and raises a punch armor absorbs to 1 (damage_multiplier.c)."""

    @classmethod
    def setUpClass(cls):
        cls.shargas = []
        for folder in capture_folders():
            snapshot = sk_maps.Snapshot(folder)
            for index in range(0x60):
                base = ACTORS + index * ACTOR_SIZE
                if snapshot.s16(base) == SHARGA and 0 < snapshot.s16(base + ACTOR_HEALTH) and snapshot.s16(base + 0xD3) in (29, 38, 39):
                    cls.shargas.append((folder, index, snapshot.s16(base + ACTOR_HEALTH), snapshot.s16(base + 0xD3)))
        if not cls.shargas:
            raise unittest.SkipTest("the captures hold no Sharga")
        machine = sk_emu.Stonekeep(EXE, cls.shargas[0][0]).machine
        cls.starter = next(ITEM_TYPES + i * ITEM_STRIDE for i in range(256)
                           if machine.u16(ITEM_TYPES + i * ITEM_STRIDE) == STARTER_WEAPON)

    def target(self, folder):
        target = sk_emu.Stonekeep(EXE, folder)
        target.machine.stub(HIT_SOUND, "hit_sound", lambda m: 0, "a sound, not the damage", 0)
        return target

    def components(self, target, hand, record, seed):
        machine, buffer = target.machine, target.allocate(16)
        pointer = PARTY_HANDS + 4 * hand
        held = machine.u32(pointer)
        machine.write32(pointer, record)
        machine.write32(RANDOM_SEED, seed)
        result = target.call(MELEE_COMPONENTS, 0, hand, buffer, buffer + 2, buffer + 4)
        machine.write32(pointer, held)
        self.assertEqual("returned", result.status, result.detail)
        return tuple(machine.u16(buffer + 2 * i) for i in range(3))

    def test_the_fist_and_the_starting_weapon_have_the_same_power_in_different_components(self):
        machine = self.target(self.shargas[0][0]).machine
        fist, starter = ITEM_TYPES, self.starter
        self.assertEqual(FIST_ID, machine.u16(fist))
        self.assertEqual((4, 1, 1), (machine.u16(fist + 4), machine.u16(fist + 6), machine.u16(fist + 8)), "max, min, class of the fist")
        self.assertEqual((4, 1, 1), (machine.u16(starter + 4), machine.u16(starter + 6), machine.u16(starter + 8)),
                         "max, min, class of the starting weapon")
        self.assertEqual((100, 0, 0), tuple(machine.u16(fist + 0xA + 2 * i) for i in range(3)))
        self.assertEqual((0, 0, 100), tuple(machine.u16(starter + 0xA + 2 * i) for i in range(3)))

    def test_the_same_roll_gives_the_fists_power_to_the_weapons_third_component(self):
        target = self.target(self.shargas[0][0])
        for seed in range(0, 3000, 331):
            for hand in (0, 1):
                a, b, c = self.components(target, hand, ITEM_TYPES, seed)
                x, y, z = self.components(target, hand, self.starter, seed)
                self.assertEqual((a, 0, 0), (a, b, c), "the fist is all component 1")
                self.assertEqual((0, 0, a), (x, y, z), "the weapon's power sits in component 3, the roll being the same")
                self.assertTrue(1 <= a <= 5, a)

    def test_the_swings_stack_arguments_are_the_components_in_order(self):
        target = self.target(self.shargas[0][0])
        machine, seen = target.machine, []

        def record(m):
            esp = m.reg("esp")
            seen.append((m.reg("eax") & 0xFFFF, m.reg("edx") & 0xFFFF, [m.u32(esp + 4 + 4 * i) & 0xFFFF for i in range(5)]))
            return 0

        machine.stub(MONSTER_DAMAGE, "damage", record, "records the arguments only", 0x14)
        for seed in (0, 5, 77, 1234):
            machine.write32(RANDOM_SEED, seed)
            result = target.call(MELEE_SWING, 0, 1, self.shargas[0][1], 0, 0, 0)
            self.assertEqual("returned", result.status, result.detail)
            fist = self.components(target, 1, ITEM_TYPES, seed)
            self.assertEqual(list(fist) + [1, 1], seen[-1][2], "components, damage type 1, sound class 1")
            self.assertEqual((self.shargas[0][1], 0), seen[-1][:2])

    def test_the_swing_calls_the_damage_routine_once_and_returns_the_callers_registers(self):
        """The contract the overrides keep: one 0x4156C2 and one 0x4359B0 per swing, the stack and esi, edi and ebp as the
        caller left them (the dummy return address the lifted ret pops is the lifted ABI's, not the original's)."""
        target = self.target(self.shargas[0][0])
        machine, calls = target.machine, []
        machine.stub(MONSTER_DAMAGE, "damage", lambda m: calls.append(m.reg("edx") & 0xFFFF) or 0, "records the call", 0x14)
        registers = {"esi": 0x11111111, "edi": 0x22222222, "ebp": 0x33333333}
        for seed in (0, 5, 77, 1234):
            machine.write32(RANDOM_SEED, seed)
            calls.clear()
            result = target.call(MELEE_SWING, 0, 1, self.shargas[0][1], 0, 0, 0, registers=registers)
            self.assertEqual("returned", result.status, result.detail)
            self.assertEqual(1, len(calls), "the swing asks the creature's damage routine once")
            for name, value in registers.items():
                self.assertEqual(value, result.registers[name], name)

    def armored(self, folder, index, components):
        target = self.target(folder)
        machine = target.machine
        machine.stub(REACTION, "reaction", lambda m: 0, "the creature's visual reaction", 0)
        result = target.call(MONSTER_DAMAGE, index, 0, 0, 0, *components, 1, 1)
        self.assertEqual("returned", result.status, result.detail)
        return result.registers["eax"] & 0xFFFF, machine.u16(ACTORS + index * ACTOR_SIZE + PENDING)

    def test_a_sharga_absorbs_every_punch_and_lets_the_weapons_component_through(self):
        expected = {29: [0, 0, 1, 2], 39: [0, 1, 2, 3], 38: [0, 0, 0, 0]}
        checked = set()
        for folder, index, health, armor_class in self.shargas:
            for power in range(1, 5):
                self.assertEqual((0, 0), self.armored(folder, index, (power, 0, 0)), "a punch, class %d" % armor_class)
            got = [self.armored(folder, index, (0, 0, power))[0] for power in range(1, 5)]
            self.assertEqual(expected[armor_class], got, "the weapon's component against class %d" % armor_class)
            checked.add(armor_class)
        self.assertTrue(checked, "no Sharga of a measured class in the captures")

    def punches_to_kill(self, folder, index, factor, cheat, limit=400):
        """The host's order of work over the original routines: the weapon's components from one roll of 0x41554E, the
        game's armor, a punch that armor leaves at 0 raised to 1, the multiplier once, then the pending word."""
        target = self.target(folder)
        machine = target.machine
        base = ACTORS + index * ACTOR_SIZE
        queued = []
        machine.stub(QUEUE_DAMAGE, "queue", lambda m: queued.append(m.reg("edx") & 0xFFFF) or 0, "the host applies the amount", 0)
        health, pending = machine.u16(base + ACTOR_HEALTH), 0
        for punch in range(1, limit + 1):
            hand, seed = punch & 1, machine.u32(RANDOM_SEED)
            comps = self.components(target, hand, self.starter if cheat else ITEM_TYPES, seed)
            queued.clear()
            result = target.call(MONSTER_DAMAGE, index, 0, 0, 0, *comps, 1, 1)
            self.assertEqual("returned", result.status, result.detail)
            damage = queued[-1] if queued else 0
            if cheat and sum(comps) > 0 and damage < 1:
                damage = 1
            pending += scaled(factor, damage, pending)
            if health - pending <= 0:
                return punch
        return None

    def test_a_forty_hp_sharga_falls_to_punches_only_with_unarmed_damage(self):
        sharga = next((s for s in self.shargas if s[2] == 40), None)
        if sharga is None:
            self.skipTest("no 40 HP Sharga in the captures")
        folder, index = sharga[:2]
        self.assertIsNone(self.punches_to_kill(folder, index, 1, False, 45), "Off: 45 punches do not scratch it")
        counts = {factor: self.punches_to_kill(folder, index, factor, True) for factor in (1, 2, 4, 6, 10, 100)}
        for factor, punches in counts.items():
            self.assertIsNotNone(punches, "x%d kills it" % factor)
        self.assertLessEqual(counts[1], 40, "at 1x every punch deals at least 1, so 40 punches at most")
        self.assertGreater(counts[1], 10)
        self.assertEqual(sorted(counts.values(), reverse=True), [counts[f] for f in (1, 2, 4, 6, 10, 100)],
                         "a higher multiplier never needs more punches")
        self.assertEqual(1, counts[100], "100x of the minimum of 1 is 100, more than its 40 HP")
        self.assertIsNone(self.punches_to_kill(folder, index, 100, False, 45), "Off at x100: the multiplier alone changes nothing")


EFFECT_VOLUME, MOUSE_TABLE, MOUSE_SETTING, SFX_SETTING = 0x470715, 0x4E541B, 0x69C6A6, 0x69C6C2


@unittest.skipUnless(HAS_GAME and capture_folders(), "no installed game or captures")
class OptionsCurveTests(unittest.TestCase):
    """The curves the host follows, read from the original: Sound FX scales each effect by n / 9, Mouse Sensitivity is the
    game's mickeys-per-8-pixels table."""

    @classmethod
    def setUpClass(cls):
        cls.capture = capture_folders()[-1]

    def test_the_original_scales_an_effect_by_the_setting_over_nine(self):
        target = sk_emu.Stonekeep(EXE, self.capture)
        sample = target.allocate(0x80)
        target.machine.write16(sample + 0x47, 0)  # no global scale: the base 0x100
        for setting in range(10):
            target.machine.write16(SFX_SETTING, setting)
            result = target.call(EFFECT_VOLUME, sample, 0x4000)
            self.assertEqual("returned", result.status, result.detail)
            self.assertEqual(0x4000 * setting // 9, result.registers["eax"], setting)

    def test_the_mouse_table_is_the_games_mickeys_per_eight_pixels(self):
        machine = sk_emu.Stonekeep(EXE, self.capture).machine
        table = list(machine.read(MOUSE_TABLE, 10))
        self.assertEqual([200, 180, 160, 140, 120, 100, 90, 80, 70, 50], table)
        self.assertEqual([50, 55, 62, 71, 83, 100, 111, 125, 142, 200], [10000 // ratio for ratio in table])


class JournalPickupTests(unittest.TestCase):
    """What picking up the diary (item type 41) does in SK.EXE: the case at 0x4239B8 of the floor-item click handler sets the
    word at 0x69C6AC, frees the item's record and takes it off its cell, so the party never holds it. The words saved and
    loaded by the game include 0x69C6AC, and a new game clears it."""
    ITEMS, RECORD, TYPE_NONE = 0x67E2E0, 0x2F, -1
    FLAG, HAND, BACKPACK, COUNT, CELL_ITEMS = 0x69C6AC, 0x69C6A8, 0x69C69C, 0x69C584, 0x0D
    PICKUP_CASE, HANDLER_EXIT, ITEM_SOUND = 0x4239B8, 0x4236F7, 0x48507D
    SAVE_WORD, LOAD_WORD, NEW_GAME_CLEAR = 0x44C9D1, 0x44C0A2, 0x49A046

    @classmethod
    def setUpClass(cls):
        cls.capture = None
        for folder in capture_folders():
            snapshot = sk_maps.Snapshot(os.path.join(folder, "memory.bin"))
            if snapshot.s16(cls.FLAG) == 0 and snapshot.s16(0x69C6A0) == 1:
                for index in range(2000):
                    if snapshot.s16(cls.ITEMS + index * cls.RECORD) == 41:
                        cls.capture, cls.diary = os.path.join(folder, "memory.bin"), index
                        return
        raise unittest.SkipTest("no capture of level 1 with the diary still on the floor")

    def word(self, machine, address):
        value = machine.u16(address)
        return value - 0x10000 if value & 0x8000 else value

    def pick_up(self):
        target = sk_emu.Stonekeep(EXE, self.capture)
        machine = target.machine
        machine.stub(self.ITEM_SOUND, "item_sound", lambda m: None,
                     "loads the item's pickup sample from the sound library; writes no item or party state")
        record = self.ITEMS + self.diary * self.RECORD
        y, x = self.word(machine, record + 6), self.word(machine, record + 8)
        frame = [0] * 13
        frame[10], frame[11], frame[12] = x, self.diary, y
        before = {name: self.word(machine, address) for name, address in
                  (("flag", self.FLAG), ("hand", self.HAND), ("backpack", self.BACKPACK), ("count", self.COUNT))}
        result = machine.call(self.PICKUP_CASE, {}, stack=frame, stops=(self.HANDLER_EXIT,), stack_top=target.stack_top)
        self.assertEqual("stopped", result.status, result.detail)
        return machine, before, (x, y), result

    def test_the_diary_lies_on_its_cell_before_the_pickup(self):
        target = sk_emu.Stonekeep(EXE, self.capture)
        machine = target.machine
        record = self.ITEMS + self.diary * self.RECORD
        self.assertEqual((5, 10), (self.word(machine, record + 6), self.word(machine, record + 8)))
        self.assertEqual(0, self.word(machine, self.FLAG))

    def test_the_pickup_sets_the_flag_and_frees_the_record(self):
        machine, before, _, _ = self.pick_up()
        record = self.ITEMS + self.diary * self.RECORD
        self.assertEqual(1, self.word(machine, self.FLAG))
        self.assertEqual(self.TYPE_NONE, self.word(machine, record))
        self.assertEqual(before["count"] - 1, self.word(machine, self.COUNT))

    def test_the_party_never_holds_it(self):
        machine, before, _, _ = self.pick_up()
        self.assertEqual(before["hand"], self.word(machine, self.HAND))
        self.assertEqual(before["backpack"], self.word(machine, self.BACKPACK))
        self.assertFalse([i for i in range(2000) if self.word(machine, self.ITEMS + i * self.RECORD) == 41])

    def test_it_leaves_its_cell(self):
        machine, _, (x, y), _ = self.pick_up()
        grid = int.from_bytes(machine.read(sk_maps.GRID_POINTER, 4), "little")
        width = self.word(machine, sk_maps.MAP_WIDTH)
        head = self.word(machine, grid + (y * width + x) * sk_maps.CELL_SIZE + self.CELL_ITEMS)
        self.assertNotEqual(self.diary, head)

    def test_the_flag_is_one_of_the_words_saved_loaded_and_cleared(self):
        machine = sk_emu.Stonekeep(EXE, self.capture).machine
        flag = bytes.fromhex("BAACC66900")  # mov edx, 0x69C6AC
        self.assertEqual(b"\xBB\x02\x00\x00\x00" + flag, machine.read(self.SAVE_WORD, 10))
        self.assertEqual(b"\xBB\x02\x00\x00\x00" + flag, machine.read(self.LOAD_WORD, 10))
        self.assertEqual(bytes.fromhex("31C9") + bytes.fromhex("66890DACC66900"), machine.read(self.NEW_GAME_CLEAR, 9))


def policy_lock_codes():
    import re
    with open(os.path.join(ROOT, "src", "runtime", "door_policy.c"), encoding="utf-8") as stream:
        body = re.search(r"k_lock_codes\[\]\s*=\s*\{([^}]*)\}", stream.read()).group(1)
    return [int(code) for code in body.replace(",", " ").split()]


@unittest.skipUnless(HAS_GAME, "no installed game")
class DoorUnlockTests(unittest.TestCase):
    """Unlock All Doors (door_unlock.c) against the door routine 0x41CE8B on level01's key door at (14, 10), facing
    south toward Afri's orb: the hook turns the callback's lock-word refusal at 0x41CEC2 into a yes and nothing else."""
    ROUTINE, AFTER_ASK, OPENS, REFUSES, WALLS_DONE = 0x41CE8B, 0x41CEC8, 0x41CFA7, 0x41CED1, 0x41D060
    CURRENT_CALLBACK, ROUTINE_SCRATCH, SOUTH = 0x699DF4, 0x650D9A, 2

    @classmethod
    def setUpClass(cls):
        import sk_doors
        cls.sk_doors = sk_doors
        cls.capture = next((f for f in capture_folders()
                            if sk_maps.Snapshot(os.path.join(f, "memory.bin")).s16(sk_maps.PLAYER_LEVEL) == 1), None)
        if cls.capture is None:
            raise unittest.SkipTest("no capture of level 1")
        cls.codes = policy_lock_codes()

    def party_at(self, x, y, direction, lock):
        target = sk_emu.Stonekeep(EXE, self.capture)
        machine = target.machine
        machine.stub(sk_emu.DOS_KBHIT, "dos_kbhit", lambda m: 0, "INT 21h AH=0Bh; 0 means no key waiting")
        for address, value in ((sk_maps.PLAYER_X, x), (sk_maps.PLAYER_Y, y), (sk_maps.PLAYER_DIR, direction)):
            machine.write16(address, value)
        cell = self.cell(machine, x, y)
        machine.write16(cell + 9, lock & 0xFFFF)
        code = machine.u16(cell + 7)
        machine.write32(self.CURRENT_CALLBACK, machine.u32(sk_emu.CELL_CALLBACKS + 4 * code))
        return target, machine, code

    def cell(self, machine, x, y):
        return machine.u32(sk_maps.GRID_POINTER) + (y * machine.u16(sk_maps.MAP_WIDTH) + x) * sk_maps.CELL_SIZE

    def walls(self, machine):
        return machine.read(self.cell(machine, 14, 10) + 2, 1)[0], machine.read(self.cell(machine, 14, 11) + 2, 1)[0]

    def hook(self, machine, code, lock, answer, x, y, direction):
        """door_unlock.c's rule, from the guest as it stands at 0x41CEC2."""
        walls = machine.read(self.cell(machine, x, y) + 2, 1)[0]
        closed = walls & sk_maps.WALL_BIT[direction] and walls & sk_maps.MARK_BIT[direction]
        own = machine.u32(self.CURRENT_CALLBACK) == machine.u32(sk_emu.CELL_CALLBACKS + 4 * code)
        return 1 if not answer and closed and own and code in self.codes and lock == -1 else answer

    def open_door(self, lock, cheat):
        target, machine, code = self.party_at(14, 10, self.SOUTH, lock)
        asked = target.call(self.ROUTINE, stops=(self.AFTER_ASK,))
        self.assertEqual("stopped", asked.status, asked.detail)
        asked.heap = [a for a in asked.changes if not 0 <= target.stack_top + 0x100 - a < 0x10100]
        registers = dict(asked.registers)
        answer = registers["eax"] & 0xFFFF
        if cheat:
            registers["eax"] = (registers["eax"] & 0xFFFF0000) | self.hook(machine, code, lock, answer, 14, 10, self.SOUTH)
        decided = machine.call(self.AFTER_ASK, registers, stops=(self.OPENS, self.REFUSES), stack_top=target.stack_top)
        self.assertEqual("stopped", decided.status, decided.detail)
        before = self.walls(machine)
        if decided.stop == self.OPENS:
            done = machine.call(self.OPENS, dict(decided.registers), stops=(self.WALLS_DONE,), stack_top=target.stack_top)
            self.assertEqual("stopped", done.status, done.detail)
        return code, answer, asked, decided.stop, before, self.walls(machine), machine

    def test_the_policy_list_is_sorted_and_names_level01s_key_doors(self):
        self.assertEqual(sorted(set(self.codes)), self.codes)
        self.assertEqual(32, len(self.codes))
        self.assertTrue({100, 101}.issubset(self.codes))
        self.assertFalse({0, 87, 97, 209, 211, 212, 231, 415} & set(self.codes))

    def test_the_original_refuses_the_locked_door(self):
        code, answer, _, stop, before, after, _ = self.open_door(-1, cheat=False)
        self.assertEqual((100, 0, self.REFUSES), (code, answer, stop))
        self.assertEqual(before, after)

    def test_the_used_key_opens_it_and_the_cheat_leaves_that_alone(self):
        for cheat in (False, True):
            _, answer, _, stop, before, after, _ = self.open_door(1, cheat)
            self.assertEqual((1, self.OPENS), (answer, stop))
            self.assertEqual((0x47, 0x8B), before)
            self.assertEqual((0x43, 0x83), after, "both cells lose the door's wall bit and keep its mark")

    def test_the_cheat_takes_the_keys_own_opening_path(self):
        _, answer, asked, stop, before, after, machine = self.open_door(-1, cheat=True)
        self.assertEqual((0, self.OPENS), (answer, stop))
        self.assertEqual(((0x47, 0x8B), (0x43, 0x83)), (before, after))
        self.assertEqual(0xFFFF, machine.u16(self.cell(machine, 14, 10) + 9), "the lock word stays locked")
        self.assertTrue(all(self.ROUTINE_SCRATCH <= a < self.ROUTINE_SCRATCH + 2 for a in asked.heap),
                        "asking writes only the stack and the word the routine clears first: %s" % asked.heap)

    def test_level01_audit_matches_the_policy(self):
        floor = self.sk_doors.Floor(os.path.join(self.capture, "memory.bin"), 1, EXE, GAME)
        sides = self.sk_doors.audit_floor(floor)
        kinds = {}
        for side in sides:
            kinds.setdefault(side["code"], set()).add(side["kind"])
        self.assertEqual({self.sk_doors.NEVER}, kinds[97], "the door south of (14, 6) never opens by hand")
        self.assertEqual({self.sk_doors.CONDITION}, kinds[87], "the stairway door waits for its story event")
        self.assertEqual({self.sk_doors.WORD_LOCK}, kinds[100])
        for code in self.sk_doors.lock_codes(sides):
            self.assertIn(code, self.codes)
        for code in set(kinds) & set(self.codes):
            self.assertEqual({self.sk_doors.WORD_LOCK}, kinds[code], code)
        self.assertNotIn(self.sk_doors.WORD_LOCK, kinds.get(0, set()), "code 0 is never a lock")

    @unittest.skipUnless(os.environ.get("STONEKEEP_DOOR_AUDIT"), "set STONEKEEP_DOOR_AUDIT=1 for every floor (minutes)")
    def test_every_floor_audit_gives_exactly_the_policy(self):
        sides = []
        for level in range(1, len(sk_maps.LEVEL_NAMES)):
            sides += self.sk_doors.audit_floor(self.sk_doors.Floor(os.path.join(self.capture, "memory.bin"), level, EXE, GAME))
        self.assertEqual(self.codes, self.sk_doors.lock_codes(sides))


if __name__ == "__main__":
    unittest.main()
