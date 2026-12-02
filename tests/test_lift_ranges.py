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

from capstone import Cs, CS_ARCH_X86, CS_MODE_32  # noqa: E402

import run_lift  # noqa: E402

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


if __name__ == "__main__":
    unittest.main()
