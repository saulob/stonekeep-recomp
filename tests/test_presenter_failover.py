"""The Windows presenter's recovery from a lost Direct3D 11 device and its GDI fallback, checked from the sources."""
import unittest
from pathlib import Path

from source_text import SourceText

ROOT = Path(__file__).resolve().parent.parent


def read(*parts):
    return SourceText(ROOT.joinpath(*parts).read_bytes().decode("utf-8").replace("\r\n", "\n"), "/".join(map(str, parts)))


class DeviceLossTests(unittest.TestCase):
    def setUp(self):
        self.d3d = read("src", "runtime", "present", "present_d3d.c")

    def test_a_lost_device_is_released_so_the_next_frame_creates_it_again(self):
        body = self.d3d[self.d3d.index("static int device_lost(HRESULT hr)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("DXGI_ERROR_DEVICE_REMOVED", body)
        self.assertIn("DXGI_ERROR_DEVICE_RESET", body)
        self.assertIn("release_all();", body)
        self.assertNotIn("d.failed = 1", body)

    def test_present_and_resize_results_are_checked(self):
        self.assertIn("device_lost(IDXGISwapChain_Present(", self.d3d)
        resize = self.d3d[self.d3d.index("IDXGISwapChain_ResizeBuffers"):]
        self.assertLess(resize.index("device_lost(hr)"), resize.index("IDXGISwapChain_GetBuffer"))

    def test_the_gdi_fallback_detaches_the_swap_chain(self):
        win = read("src", "runtime", "present", "present_win.c")
        draw = win[win.index("static void draw(void)"):]
        draw = draw[:draw.index("\n}\n")]
        self.assertLess(draw.index("g_present.gdi = 1;"), draw.index("present_d3d_release();"))
        self.assertLess(draw.index("present_d3d_release();"), draw.index("gdi_draw();"))


if __name__ == "__main__":
    unittest.main()
