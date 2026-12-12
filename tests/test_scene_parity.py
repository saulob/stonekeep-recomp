"""tools/scene_parity.py on synthetic pictures."""
from __future__ import annotations

import pathlib
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
import scene_parity  # noqa: E402


def write(folder: pathlib.Path, pictures: dict[str, list[int]]) -> None:
    folder.mkdir()
    for group in scene_parity.GROUPS:
        listed = [name for name in pictures if name.startswith(group)]
        (folder / f"{group}.list").write_bytes("".join(f"{name}\n" for name in listed).encode("ascii"))
    for name, pixels in pictures.items():
        (folder / f"{name}.raw").write_bytes(struct.pack("<ii", len(pixels), 1) + struct.pack(f"<{len(pixels)}I", *pixels))


class SceneParity(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = pathlib.Path(temporary.name)

    def run_parity(self, ours, theirs, tolerance=1):
        write(self.root / "windows", ours)
        write(self.root / "linux", theirs)
        return scene_parity.parity(self.root / "windows", self.root / "linux", tolerance)

    def test_one_level_is_accepted_and_alpha_is_ignored(self):
        report = self.run_parity({"scene_0": [0x102030, 0xFF000000], "video_1": [0x808080]},
                                 {"scene_0": [0x112030, 0x00000000], "video_1": [0x808080]})
        self.assertEqual(report["failures"], [])
        self.assertEqual((report["pictures"], report["identical"], report["rounding"], report["worst"]), (2, 1, 1, 1))

    def test_a_far_colour_fails(self):
        report = self.run_parity({"scene_0": [0x102030], "video_1": [0]}, {"scene_0": [0x102040], "video_1": [0]})
        self.assertEqual((report["unexplained"], len(report["failures"])), (1, 1))

    def test_a_neighbouring_texel_is_a_tie_only_while_rare(self):
        row = [0x0000FF] * 5000 + [0xFF0000] * 5000
        moved = list(row)
        moved[5000] = 0x0000FF
        report = self.run_parity({"scene_0": row, "video_1": [0]}, {"scene_0": moved, "video_1": [0]})
        self.assertEqual((report["tie"], report["failures"]), (1, []))
        stripes = [0x0000FF if x & 1 else 0xFF0000 for x in range(10000)]
        shifted = stripes[1:] + stripes[:1]
        write(self.root / "a", {"scene_0": stripes, "video_1": [0]})
        write(self.root / "b", {"scene_0": shifted, "video_1": [0]})
        self.assertEqual(len(scene_parity.parity(self.root / "a", self.root / "b", 1)["failures"]), 1)

    def test_a_missing_picture_fails(self):
        report = self.run_parity({"scene_0": [0], "video_1": [0]}, {"scene_0": [0], "video_2": [0]})
        self.assertEqual(len(report["failures"]), 1)

    def test_a_truncated_picture_is_refused(self):
        self.run_parity({"scene_0": [0], "video_1": [0]}, {"scene_0": [0], "video_1": [0]})
        (self.root / "linux" / "scene_0.raw").write_bytes(struct.pack("<ii", 4, 4))
        with self.assertRaises(ValueError):
            scene_parity.parity(self.root / "windows", self.root / "linux", 1)


if __name__ == "__main__":
    unittest.main()
