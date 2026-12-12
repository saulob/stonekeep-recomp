"""Regression tests for the function-range sanitizer in tools/run_lift.py.

The disassembler's function catalog is a set of entry points, not a partition.
In a switch dispatcher the catalog clamps a function at the next entry, and
that entry can be an arm of the same body.  Lifting the arm as a function of
its own emitted an unresolved tail call that left ebp zero and leaked the
guest stack; Stonekeep then drew a null ``lastpc`` sprite descriptor.  The
sanitizer must keep every address dispatchable but only let a real entry cut
a body.
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools"))

try:
    from capstone import Cs, CS_ARCH_X86, CS_MODE_32  # noqa: E402
    import run_lift  # noqa: E402
except ImportError as error:
    raise unittest.SkipTest("the lifter needs capstone (tools/requirements.txt): %s" % error)

BASE = 0x1000
END = 0x1020


def _catalog(entries):
    """entries: (address, end, [(block_start, block_end), ...])"""
    return {
        "functions": [
            {
                "address": address,
                "end": end,
                "entry_kind": "start",
                "calls_to": [],
                "blocks": [
                    {"start": s, "end": e, "instructions": []} for s, e in blocks
                ],
            }
            for address, end, blocks in entries
        ]
    }


class SanitizeRangesTest(unittest.TestCase):
    def setUp(self):
        # 0x1000: nop; 0x1001: nop; ... 0x100f: ret
        self.code = bytes([0x90] * 15 + [0xC3] + [0x90] * 15 + [0xC3])
        self.md = Cs(CS_ARCH_X86, CS_MODE_32)

    def sanitize(self, catalog, seeds, entry):
        return run_lift.sanitize_function_ranges(
            self.md, self.code, BASE, END, catalog, set(seeds), entry
        )

    def test_interior_start_does_not_cut_the_body(self):
        # 0x1008 is a label inside 0x1000's body; the catalog makes it a start.
        cat = _catalog([
            (0x1000, 0x1008, [(0x1000, 0x1010)]),
            (0x1008, 0x1010, [(0x1008, 0x1010)]),
            (0x1010, 0x1020, [(0x1010, 0x1020)]),
        ])
        spans, known, merged = self.sanitize(cat, {0x1000, 0x1010}, 0x1000)
        self.assertEqual(spans[0x1000], 0x1010, "the body must reach its own ret")
        self.assertEqual(known, {0x1000, 0x1010})
        self.assertEqual(merged, 1)
        self.assertIn(0x1008, spans, "an interior label stays dispatchable")

    def test_jump_table_arm_is_part_of_the_body(self):
        # 0x1004 is reached by a jmp in 0x1000's own CFG, but is not a seed or
        # a call target.  The catalog calls it a start; it must not cut.
        cat = _catalog([
            (0x1000, 0x1004, [(0x1000, 0x1010)]),
            (0x1004, 0x1010, [(0x1004, 0x1010)]),
            (0x1010, 0x1020, [(0x1010, 0x1020)]),
        ])
        spans, known, merged = self.sanitize(cat, {0x1000, 0x1010}, 0x1000)
        self.assertEqual(spans[0x1000], 0x1010)
        self.assertNotIn(0x1004, known)
        self.assertEqual(merged, 1)

    def test_protected_start_inside_the_body_does_not_truncate_it(self):
        # A direct call target (or seed) that lives in the middle of a body is
        # still dispatchable, but it cannot end the enclosing body early.
        cat = _catalog([
            (0x1000, 0x1008, [(0x1000, 0x1010)]),
            (0x1010, 0x1020, [(0x1010, 0x1020)]),
        ])
        cat["functions"][1]["calls_to"] = [0x1008]
        spans, known, merged = self.sanitize(cat, {0x1000, 0x1010}, 0x1000)
        self.assertEqual(spans[0x1000], 0x1010)
        self.assertEqual(known, {0x1000, 0x1010})

    def test_real_next_function_still_cuts(self):
        cat = _catalog([
            (0x1000, 0x1010, [(0x1000, 0x1010)]),
            (0x1010, 0x1020, [(0x1010, 0x1020)]),
        ])
        spans, known, merged = self.sanitize(cat, {0x1000, 0x1010}, 0x1000)
        self.assertEqual(spans[0x1000], 0x1010)
        self.assertEqual(spans[0x1010], 0x1020)
        self.assertEqual(known, {0x1000, 0x1010})
        self.assertEqual(merged, 0)


class CallHookTests(unittest.TestCase):
    """Unlock All Doors answers the door callback's call at 0x41CEC2 before `test ax, ax` reads it."""
    BODY = ("void sub_0041CE8B(void) {\n"
            "    /* 0x0041CEC2: call dword ptr [0x699df4] */\n"
            "    RECOMP_ICALL(addr);\n"
            "    RECOMP_FLAGS_IN();\n"
            "    /* 0x0041CEC8: test ax, ax */\n"
            "}\n")

    def test_the_door_hook_runs_after_the_call_returns(self):
        applied = set()
        body = run_lift.apply_call_hooks(self.BODY, applied)
        self.assertEqual({0x41CEC2}, applied)
        self.assertEqual("sk_door_authorize", run_lift.CALL_HOOKS[0x41CEC2])
        self.assertTrue(body.startswith("void sk_door_authorize(void);\n"))
        flags, hook, test = (body.index(s) for s in ("RECOMP_FLAGS_IN();", "RECOMP_REGS_OUT(); sk_door_authorize(); "
                                                     "RECOMP_REGS_IN();", "0x0041CEC8: test ax, ax"))
        self.assertLess(flags, hook)
        self.assertLess(hook, test)

    def test_a_label_between_call_and_result_is_refused(self):
        body = self.BODY.replace("    RECOMP_FLAGS_IN();", "L_0041CEC8:\n    RECOMP_FLAGS_IN();")
        with self.assertRaises(RuntimeError):
            run_lift.apply_call_hooks(body, set())

    def test_other_functions_are_untouched(self):
        applied = set()
        self.assertEqual("void f(void) {}\n", run_lift.apply_call_hooks("void f(void) {}\n", applied))
        self.assertEqual(set(), applied)


if __name__ == "__main__":
    unittest.main()
