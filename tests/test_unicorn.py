"""Headless checks of the development-only Unicorn tools; run them with the research environment's Python
(tools/setup.ps1 -Research). Engine tests need only Unicorn; the others read the
installed game (STONEKEEP_GAME) and Alt+F8 captures (STONEKEEP_SCENE_CAPTURES) and are skipped without them.
Nothing is written outside temporary folders."""
import contextlib
import importlib.metadata
import io
import json
import os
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
EXE = os.path.join(GAME, "SK.EXE")
HAS_GAME = os.path.isfile(EXE)


def capture_folders():
    root = os.environ.get("STONEKEEP_SCENE_CAPTURES")
    if not root or not os.path.isdir(root):
        return []
    return sorted(os.path.join(root, d) for d in os.listdir(root)
                  if d.startswith("scene_capture_") and os.path.isfile(os.path.join(root, d, "memory.bin")))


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
        for name in ("tools/requirements.txt", "build.ps1", "CMakeLists.txt"):
            with open(os.path.join(ROOT, name), encoding="utf-8", errors="replace") as stream:
                self.assertNotIn("unicorn", stream.read().lower(), name)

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


if __name__ == "__main__":
    unittest.main()
