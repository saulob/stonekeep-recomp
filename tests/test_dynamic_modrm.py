import os
import sys
import unittest
from types import SimpleNamespace

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from stonekeep.dynamic_modrm import DYNAMIC_RANGE, dynamic_modrm_lines  # noqa: E402


def instruction(address, data):
    return SimpleNamespace(address=address, bytes=bytes(data), mnemonic="mov", op_str="")


class DynamicModrmTests(unittest.TestCase):
    def test_byte_move_reads_its_modrm_from_memory(self):
        text = "\n".join(dynamic_modrm_lines(instruction(0x4B0890, [0x8A, 0xC3])))
        self.assertIn("MEM8(0x004B0891u)", text)
        self.assertIn("case 3: _v = LO8(ebx)", text)
        self.assertIn("case 4: SET_HI8(eax, _v)", text)

    def test_word_move_reads_the_byte_after_the_prefix_and_opcode(self):
        text = "\n".join(dynamic_modrm_lines(instruction(0x4AFF98, [0x66, 0x8B, 0xC3])))
        self.assertIn("MEM8(0x004AFF9Au)", text)
        self.assertIn("case 6: _v = LO16(esi)", text)
        self.assertIn("case 7: SET_LO16(edi, _v)", text)

    def test_other_instructions_and_other_addresses_are_untouched(self):
        self.assertIsNone(dynamic_modrm_lines(instruction(0x4B0890, [0x89, 0xC3])))
        self.assertIsNone(dynamic_modrm_lines(instruction(0x4B0890, [0x8A, 0x03])))
        self.assertIsNone(dynamic_modrm_lines(instruction(DYNAMIC_RANGE[0] - 1, [0x8A, 0xC3])))
        self.assertIsNone(dynamic_modrm_lines(instruction(DYNAMIC_RANGE[1], [0x66, 0x8B, 0xC3])))

    def test_the_range_covers_the_sites_the_decoder_patches(self):
        for address in (0x4AFF9A, 0x4B0891, 0x4B153F):
            self.assertTrue(DYNAMIC_RANGE[0] <= address < DYNAMIC_RANGE[1], hex(address))


if __name__ == "__main__":
    unittest.main()
