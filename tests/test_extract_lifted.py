"""tools/extract_lifted.py must copy every routine a test needs, including those reached only by computed jumps."""
import os
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import extract_lifted  # noqa: E402

GEN = os.path.join(ROOT, "src", "recomp", "gen")
CREATURE_DRAW = [0x4201E0, 0x419DB0, 0x419340, 0x41EDC0, 0x416B90, 0x419820]
JUMP_TABLES = {0x419340: [0x419398, 0x41939F, 0x4193B6, 0x4193CC],
               0x419DB0: [0x419E9F, 0x419EA6, 0x419EAD, 0x419EB4],
               0x41EDC0: [0x41EDD8, 0x41EDE6, 0x41EDDE, 0x41EDEE]}


@unittest.skipUnless(os.path.exists(os.path.join(GEN, "recomp_dispatch.c")), "the generated recompilation is not here")
class ClosureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.routines = extract_lifted.dispatch_addresses(GEN)
        cls.picture = extract_lifted.image(GEN)
        cls.closed = extract_lifted.close_over_indirect_targets(GEN, extract_lifted.extract(GEN, CREATURE_DRAW))

    def targets(self, address, span):
        return extract_lifted.indirect_targets(GEN, address, span, self.routines, self.picture)

    def test_a_jump_table_gives_every_entry_it_holds(self):
        found = extract_lifted.extract(GEN, list(JUMP_TABLES))
        for address, entries in JUMP_TABLES.items():
            self.assertTrue(set(entries) <= set(self.targets(address, found[address])), hex(address))

    def test_the_closure_holds_what_the_tables_and_tail_jumps_reach(self):
        for entries in JUMP_TABLES.values():
            self.assertTrue(set(entries) <= set(self.closed), [hex(a) for a in entries if a not in self.closed])
        self.assertTrue({0x4193F7, 0x4193FC, 0x419811, 0x416510} <= set(self.closed))

    def test_nothing_the_closure_holds_reaches_a_routine_outside_it(self):
        for address, span in self.closed.items():
            missing = [hex(target) for target in self.targets(address, span) if target not in self.closed]
            self.assertEqual([], missing, hex(address))

    def test_a_computed_jump_without_a_readable_table_is_an_error(self):
        span = ["void sub_00400000(void) {", "    { _itail_tgt = (uint32_t)(eax); goto _ljump; }", "}"]
        with self.assertRaises(SystemExit):
            self.targets(0x400000, span)

    def test_a_jump_to_something_that_is_not_a_routine_is_an_error(self):
        span = ["void sub_00400000(void) {", "    RECOMP_ITAIL(0x00400003u);", "}"]
        with self.assertRaises(SystemExit):
            self.targets(0x400000, span)

    def test_the_lookup_is_sorted_and_names_every_routine_copied(self):
        text = "\n".join(extract_lifted.lookup_function("lookup", self.closed))
        positions = [text.index("{ 0x%08Xu, sub_%08X }" % (a, a)) for a in sorted(self.closed)]
        self.assertEqual(positions, sorted(positions))

    def test_the_tool_writes_the_closure_and_the_lookup(self):
        with tempfile.TemporaryDirectory(prefix="Sem extracao ") as folder:
            out = os.path.join(folder, "copy.c")
            argv = ["extract_lifted.py", "--gen", GEN, "--out", out, "--close", "--lookup", "lookup", "419340"]
            saved, sys.argv = sys.argv, argv
            try:
                self.assertEqual(0, extract_lifted.main())
            finally:
                sys.argv = saved
            with open(out, encoding="utf-8") as handle:
                text = handle.read()
        self.assertIn("recomp_func_t lookup(uint32_t va)", text)
        self.assertIn("void sub_00419398(void) {", text)


@unittest.skipUnless(os.path.exists(os.path.join(GEN, "recomp_dispatch.c")), "the generated recompilation is not here")
class FollowTests(unittest.TestCase):
    """--follow, for tests/save_flow_tests.cpp: the save 0x408CEE down to int 21h."""

    FOPEN, FWRITE, EMPTY_SLOT, COPY, PICTURE = 0x430B5E, 0x430B84, 0x408C57, 0x44B723, 0x40F150

    @classmethod
    def setUpClass(cls):
        cls.found = extract_lifted.follow_calls(GEN, [0x408CEE], {cls.PICTURE})
        cls.text = {address: "\n".join(span) for address, span in cls.found.items()}

    def test_direct_calls_are_followed_down_to_the_interrupt(self):
        self.assertTrue({0x408CEE, self.FOPEN, self.FWRITE, self.EMPTY_SLOT, self.COPY} <= set(self.found))
        self.assertTrue(any("recomp_int(0x21)" in text for text in self.text.values()))

    def test_a_routine_passed_as_a_callback_is_followed(self):
        sprintf, put_character = 0x4A7177, 0x4A7164
        self.assertIn("ecx = 0x%08Xu;" % put_character, self.text[sprintf])
        self.assertIn(put_character, self.found)

    def test_only_the_stops_are_left_to_the_test(self):
        called = {int(name, 16) for text in self.text.values() for name in extract_lifted.DIRECT.findall(text)}
        self.assertEqual(called - set(self.found), {self.PICTURE})

    def test_the_host_hook_around_the_save_is_kept(self):
        self.assertIn("void sub_00408CEE(void) { sk_menu_save_slot(sub_00408CEE_lifted); }", self.text[0x408CEE])

    def test_every_host_hook_a_copy_calls_is_declared_before_it(self):
        text = "\n".join(extract_lifted.extract(GEN, [0x409DC1])[0x409DC1])
        self.assertIn("sk_menu_save_result();", text)
        self.assertLess(text.index("void sk_menu_save_result(void);"), text.index("void sub_00409DC1"))

    def test_the_tool_writes_the_traps_and_a_sorted_table(self):
        with tempfile.TemporaryDirectory(prefix="Sem seguir ") as folder:
            out = os.path.join(folder, "copy.c")
            done = subprocess.run([sys.executable, "-B", os.path.join(ROOT, "tools", "extract_lifted.py"), "--gen", GEN, "--out", out, "--follow",
                                   "--table", "routines", "--stop", "40F150", "--trap", "44B723", "408CEE"], capture_output=True, text=True, timeout=60)
            self.assertEqual(0, done.returncode, done.stderr)
            with open(out, encoding="utf-8") as handle:
                text = handle.read()
        self.assertIn("void sub_0044B723(void) { lifted_trap(0x0044B723u); }", text)
        self.assertNotIn("sub_0040F150 }", text)
        self.assertIn("const uint32_t routines_count", text)
        table = [int(address, 16) for address in extract_lifted.DISPATCH_ENTRY.findall(text)]
        self.assertEqual(table, sorted(set(table)))
        self.assertIn(0x44B723, table)

    def test_the_routines_of_a_table_in_the_data_are_followed(self):
        floors, end = 0x4EF10E, 0x4A86A2
        found = extract_lifted.follow_calls(GEN, [end], set(), extract_lifted.table_list("%X:3" % floors))
        routines = extract_lifted.dispatch_addresses(GEN)
        entries = extract_lifted.table_of(floors, 3, 4, routines, extract_lifted.image(GEN))
        self.assertTrue(entries and set(entries) <= set(found))
        self.assertEqual([(0x4F1E36, 167, 46), (floors, 23, 4)], extract_lifted.table_list("4F1E36:167:46,4EF10E:23"))

    def test_a_table_that_holds_something_else_is_an_error(self):
        with self.assertRaises(SystemExit):
            extract_lifted.follow_calls(GEN, [0x4A86A2], set(), [(0x4EF10E, 600, 4)])

    def test_a_root_that_is_no_routine_is_an_error(self):
        with self.assertRaises(SystemExit):
            extract_lifted.follow_calls(GEN, [0x408CEF], set())


def custom_commands(cmake):
    blocks = []
    for match in re.finditer(r"add_custom_command\(", cmake):
        depth, end = 1, match.end()
        while depth:
            depth += {"(": 1, ")": -1}.get(cmake[end], 0)
            end += 1
        if "extract_lifted.py" in cmake[match.end():end]:
            blocks.append(cmake[match.end():end - 1])
    return blocks


def expand(text, variables):
    for _ in range(8):
        text = re.sub(r"\$\{(\w+)\}", lambda m: variables.get(m.group(1), m.group(0)), text)
    return text


@unittest.skipUnless(os.path.exists(os.path.join(GEN, "recomp_dispatch.c")), "the generated recompilation is not here")
class CMakeContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as handle:
            cls.cmake = handle.read()
        cls.blocks = custom_commands(cls.cmake)

    def variables(self, binary):
        found = {"CMAKE_SOURCE_DIR": ROOT, "CMAKE_BINARY_DIR": binary, "Python3_EXECUTABLE": sys.executable}
        for name, value in re.findall(r'^\s*set\((\w+) "([^"]*)"', self.cmake, re.M):
            found.setdefault(name, value)
        return found

    def command(self, block, binary):
        variables = self.variables(binary)
        words = re.findall(r'"[^"]*"|[^\s()]+', block.split("COMMAND", 1)[1].split("DEPENDS", 1)[0])
        return [expand(word.strip('"'), variables) for word in words], variables

    def test_every_consumer_is_found(self):
        self.assertEqual(7, len(self.blocks))

    def test_each_command_runs_through_the_tool_and_writes_its_declared_output(self):
        with tempfile.TemporaryDirectory(prefix="Sem cmake ") as folder:
            binary = os.path.realpath(folder)
            for block in self.blocks:
                words, variables = self.command(block, binary)
                declared = expand(re.search(r"OUTPUT\s+\"([^\"]+)\"", block).group(1), variables)
                self.assertTrue(declared.startswith(binary + os.sep) or declared.startswith(binary + "/"), declared)
                self.assertNotIn("${", " ".join(words))
                self.assertEqual(1, words.count("--out"), declared)
                self.assertEqual(declared, words[words.index("--out") + 1])
                self.assertNotEqual(0, os.path.getsize(self.run_tool(words, declared)))

    def run_tool(self, words, declared):
        done = subprocess.run(words, capture_output=True, text=True, timeout=120)
        self.assertEqual(0, done.returncode, done.stderr)
        self.assertTrue(os.path.isfile(declared), declared)
        return declared

    def test_a_command_that_reads_the_image_or_the_dispatch_depends_on_both(self):
        for block in self.blocks:
            depends = block.split("DEPENDS", 1)[1]
            if "--close" in block or "--follow" in block:
                self.assertIn("image_data.c", depends)
            self.assertIn("STONEKEEP_LIFTED_SOURCES", depends)
            self.assertIn("tools/extract_lifted.py", depends)

    def test_the_flow_target_links_the_lookup_the_command_generates(self):
        names = re.findall(r"--lookup\s+(\w+)", self.cmake)
        self.assertEqual(["npc_lifted_lookup"], names)
        with open(os.path.join(ROOT, "tests", "npc_animation_tests.cpp"), encoding="utf-8") as handle:
            self.assertIn("recomp_func_t npc_lifted_lookup(uint32_t va);", handle.read())

    def test_the_old_arguments_still_work_without_the_new_ones(self):
        with tempfile.TemporaryDirectory(prefix="Sem antigo ") as folder:
            out = os.path.join(folder, "old.c")
            done = subprocess.run([sys.executable, "-B", os.path.join(ROOT, "tools", "extract_lifted.py"), "--gen", GEN,
                                   "--out", out, "4367A0"], capture_output=True, text=True, timeout=60)
            self.assertEqual(0, done.returncode, done.stderr)
            with open(out, encoding="utf-8") as handle:
                text = handle.read()
        self.assertIn("sub_004367A0", text)
        self.assertNotIn("_table[]", text)

    def test_a_missing_out_is_a_usage_error(self):
        done = subprocess.run([sys.executable, "-B", os.path.join(ROOT, "tools", "extract_lifted.py"), "--gen", GEN,
                               "--close", "4367A0"], capture_output=True, text=True, timeout=60)
        self.assertEqual(2, done.returncode)
        self.assertIn("--out", done.stderr)


if __name__ == "__main__":
    unittest.main()
