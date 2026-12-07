"""Facts about the mouse cursor, checked on real Alt+F8 captures (stonekeep_NNN/scene_capture_N folders, or scene_capture_N from before the logs were numbered) when STONEKEEP_SCENE_CAPTURES names
the folder that holds them; skipped otherwise. The captures are read, never written."""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools"))
import sk_maps  # noqa: E402

CANVAS, CANVAS_SIZE, HOTSPOT = 0x5040D0, 50, 10
DRAWN, SURFACE, LAST_X, LAST_Y = 0x4E3874, 0x4E3878, 0x504A98, 0x504A94
VGA = 0xA0000
FLIP_X, FLIP_Y, UNDER, BACKBUFFER = 0x503700, 0x503704, 0x503708, 0x663070


def capture_folders():
    return sk_maps.capture_folders(os.environ.get("STONEKEEP_SCENE_CAPTURES"))


class Memory:
    def __init__(self, path):
        data = open(path, "rb").read()
        if data[:8] != b"SKMEM001":
            raise ValueError("not a guest memory dump")
        self.pages = {}
        at = 8
        while at + 8 <= len(data):
            va, length = struct.unpack_from("<II", data, at)
            self.pages[va] = data[at + 8:at + 8 + length]
            at += 8 + length

    def read(self, va, n):
        out = bytearray()
        for i in range(n):
            page = self.pages.get((va + i) & ~0xFFF)
            out.append(page[(va + i) & 0xFFF] if page else 0)
        return bytes(out)

    def u32(self, va):
        return struct.unpack("<I", self.read(va, 4))[0]

    def u16(self, va):
        return struct.unpack("<H", self.read(va, 2))[0]


def screen_indices(folder):
    palette = open(os.path.join(folder, "palette.bin"), "rb").read()
    index_of = {}
    for i in range(255, -1, -1):
        index_of[tuple(palette[i * 3:i * 3 + 3])] = i
    bmp = open(os.path.join(folder, "original.bmp"), "rb").read()
    offset = struct.unpack_from("<I", bmp, 10)[0]
    width, height = struct.unpack_from("<ii", bmp, 18)
    row = (width * 3 + 3) & ~3
    pixels = []
    for y in range(height):
        line = bmp[offset + (height - 1 - y) * row:offset + (height - 1 - y) * row + width * 3]
        pixels.append([index_of[(line[x * 3 + 2], line[x * 3 + 1], line[x * 3])] for x in range(width)])
    return pixels


@unittest.skipUnless(capture_folders(), "STONEKEEP_SCENE_CAPTURES is not set")
class CursorCaptureTests(unittest.TestCase):
    def test_the_game_draws_its_cursor_canvas_onto_the_screen_at_the_hotspot(self):
        shapes = 0
        for folder in capture_folders():
            memory = Memory(os.path.join(folder, "memory.bin"))
            self.assertEqual(memory.u32(SURFACE), VGA, folder)
            canvas = memory.read(CANVAS, CANVAS_SIZE * CANVAS_SIZE)
            if not memory.u16(DRAWN) or not any(canvas):
                continue
            screen = screen_indices(folder)
            x, y = memory.u32(LAST_X), memory.u32(LAST_Y)
            covered = same = 0
            for cy in range(CANVAS_SIZE):
                for cx in range(CANVAS_SIZE):
                    value = canvas[cy * CANVAS_SIZE + cx]
                    sx, sy = x - HOTSPOT + cx, y - HOTSPOT + cy
                    if value and 0 <= sx < 320 and 0 <= sy < 200:
                        covered += 1
                        same += screen[sy][sx] == value
            self.assertGreater(covered, 0, folder)
            self.assertEqual(same, covered, folder)
            shapes += 1
        self.assertGreater(shapes, 0)

    def test_the_presented_picture_holds_the_cursor_over_the_pixels_the_game_saved(self):
        shapes = 0
        for folder in capture_folders():
            memory = Memory(os.path.join(folder, "memory.bin"))
            canvas = memory.read(CANVAS, CANVAS_SIZE * CANVAS_SIZE)
            if not any(canvas):
                continue
            x, y = memory.u32(FLIP_X), memory.u32(FLIP_Y)
            left, right = max(x - HOTSPOT, 0), min(x - HOTSPOT + CANVAS_SIZE, 320)
            top, bottom = max(y - HOTSPOT, 0), min(y - HOTSPOT + CANVAS_SIZE, 200)
            saved = memory.read(UNDER, (right - left) * (bottom - top))
            picture = memory.read(BACKBUFFER, 320 * 200)
            wrong = 0
            for sy in range(top, bottom):
                for sx in range(left, right):
                    value = canvas[(sy - y + HOTSPOT) * CANVAS_SIZE + sx - x + HOTSPOT]
                    wrong += picture[sy * 320 + sx] != (value or saved[(sy - top) * (right - left) + sx - left])
            self.assertEqual(wrong, 0, folder)
            shapes += 1
        self.assertGreater(shapes, 0)


def blit_store_checks(folder):
    """(mask, stores whose source byte was captured, mismatches with the mask, mismatches without it) per blit."""
    with open(os.path.join(folder, "blits.bin"), "rb") as stream:
        data = stream.read()
    if data[:8] != b"SKBLIT04":
        return []
    memory = Memory(os.path.join(folder, "memory.bin"))
    at, checks = 8, []
    while at + 28 + 0x40 + 0xC0 <= len(data):
        width, height = struct.unpack_from("<2I", data, at + 20)
        descriptor = struct.unpack_from("<16I", data, at + 28)
        at += 28 + 0x40 + 0xC0 + 2 * width * height
        (count,) = struct.unpack_from("<I", data, at)
        at += 4
        stores = [struct.unpack_from("<IIBBBx", data, at + i * 12) for i in range(count)]
        at += count * 12
        area = descriptor[6] * descriptor[7]
        source = data[at:at + area] if area <= 320 * 200 else b""
        at += len(source)
        lut = memory.read(descriptor[10] & ~0xFF, 256)
        mask = descriptor[12] & 0xFF or 0xFF
        known = [(source[s[0] - descriptor[0]], s[3]) for s in stores if 0 <= s[0] - descriptor[0] < len(source)]
        checks.append((mask, len(known), sum(lut[raw & mask] != out for raw, out in known), sum(lut[raw] != out for raw, out in known)))
    return checks


@unittest.skipUnless(capture_folders(), "STONEKEEP_SCENE_CAPTURES is not set")
class SpriteMaskCaptureTests(unittest.TestCase):
    def test_every_recorded_store_is_the_lookup_of_the_masked_source_pixel(self):
        blits = 0
        for folder in capture_folders():
            for mask, count, wrong, _ in blit_store_checks(folder):
                self.assertEqual(wrong, 0, "%s: a blit with mask %02X" % (folder, mask))
                blits += 1
        self.assertGreater(blits, 0)

    def test_the_lookup_without_the_mask_is_wrong_for_the_blits_that_have_one(self):
        masked = [c for folder in capture_folders() for c in blit_store_checks(folder) if c[0] != 0xFF]
        if not masked:
            self.skipTest("no captured blit has a pixel mask")
        self.assertTrue(any(unmasked > 0 for _, _, _, unmasked in masked))


if __name__ == "__main__":
    unittest.main()
