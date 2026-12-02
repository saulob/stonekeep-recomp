#!/usr/bin/env python3
"""Renders packaging/icons/app-icon.svg into app-icon-<size>.png and app-icon.ico in the same folder.

Catherine Full Body's tools/make-app-icon.py, rasterizing with rsvg-convert (MSYS2 mingw-w64-clang-x86_64-librsvg)
instead of a browser. Developer tool: the generated files are committed, so building the port needs no SVG converter.
Refuses to run when the SVG does not use the launcher accent and action edge (src/launcher/main.cpp).
--check only verifies the committed ICO and PNGs.

  py -3 tools/make-app-icon.py
  py -3 tools/make-app-icon.py --check
"""
import argparse
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
ICONS = ROOT / "packaging" / "icons"
PNG_SIZES = (16, 24, 32, 48, 64, 128, 256, 512)
ICO_SIZES = (16, 24, 32, 48, 64, 128, 256)
PNG_SIGNATURE = bytes([0x89]) + b"PNG" + bytes([0x0D, 0x0A, 0x1A, 0x0A])
RSVG = ("rsvg-convert", "C:/msys64/clang64/bin/rsvg-convert.exe")


def launcher_colours():
    source = (ROOT / "src" / "launcher" / "main.cpp").read_text(encoding="utf-8")
    colours = []
    for name in ("kAccent", "kActionEdge"):
        match = re.search(name + r"\(([0-9.]+)f, ([0-9.]+)f, ([0-9.]+)f", source)
        if not match:
            sys.exit(f"{name} not found in src/launcher/main.cpp")
        colours.append("#" + "".join(f"{round(float(v) * 255):02X}" for v in match.groups()))
    return colours[0], colours[1]


def near(pixel, colour, tolerance=40):
    return all(abs(pixel[i] - int(colour[1 + 2 * i:3 + 2 * i], 16)) <= tolerance for i in range(3))


def find_rsvg():
    for candidate in RSVG:
        found = shutil.which(candidate) or (candidate if pathlib.Path(candidate).exists() else None)
        if found:
            return found
    sys.exit("rsvg-convert not found: install mingw-w64-clang-x86_64-librsvg")


def render(rsvg, svg_path, size, work):
    out = work / f"{size}.png"
    subprocess.run([rsvg, "-w", str(size), "-h", str(size), "-f", "png", "-o", str(out), str(svg_path)], check=True)
    png = out.read_bytes()
    width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", png[16:29])
    if (width, height, depth, color, interlace) != (size, size, 8, 6, 0):
        sys.exit(f"{size}px render is not an 8-bit RGBA {size}x{size} PNG")
    return png


def check_colours(rows, accent, edge):
    """The 256 px icon must show the launcher accent and its action edge and nothing teal."""
    problems = []
    pixels = [row[i:i + 4] for row in rows for i in range(0, len(row), 4) if row[i + 3] == 255]
    for name, colour in (("accent", accent), ("action edge", edge)):
        if not any(near(pixel, colour) for pixel in pixels):
            problems.append(f"app-icon-256.png has no {name} pixels ({colour})")
    if any(pixel[2] > pixel[0] + 40 and pixel[1] > pixel[0] + 40 for pixel in pixels):
        problems.append("app-icon-256.png has teal or cyan pixels")
    return problems


def rgba_pixels(png):
    width, height = struct.unpack(">II", png[16:24])
    data, pos = b"", 8
    while pos < len(png):
        length, kind = struct.unpack(">I4s", png[pos:pos + 8])
        if kind == b"IDAT":
            data += png[pos + 8:pos + 8 + length]
        pos += 12 + length
    raw, stride = zlib.decompress(data), width * 4
    rows, prev = [], bytearray(stride)
    for y in range(height):
        kind, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            left = line[x - 4] if x >= 4 else 0
            up = prev[x]
            corner = prev[x - 4] if x >= 4 else 0
            if kind == 1:
                line[x] = (line[x] + left) & 255
            elif kind == 2:
                line[x] = (line[x] + up) & 255
            elif kind == 3:
                line[x] = (line[x] + (left + up) // 2) & 255
            elif kind == 4:
                p = left + up - corner
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                line[x] = (line[x] + (left if pa <= pb and pa <= pc else up if pb <= pc else corner)) & 255
        rows.append(line)
        prev = line
    return rows


def dib_frame(png):
    rows = rgba_pixels(png)
    size = len(rows)
    pixels, mask = b"", b""
    for line in reversed(rows):
        pixels += b"".join(bytes((line[i + 2], line[i + 1], line[i], line[i + 3])) for i in range(0, size * 4, 4))
        bits = "".join("1" if line[i + 3] == 0 else "0" for i in range(0, size * 4, 4)).ljust((size + 31) // 32 * 32, "0")
        mask += int(bits, 2).to_bytes(len(bits) // 8, "big")
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(pixels) + len(mask), 0, 0, 0, 0)
    return header + pixels + mask


def build_ico(pngs):
    frames = [(size, pngs[size] if size == 256 else dib_frame(pngs[size])) for size in ICO_SIZES]
    out = struct.pack("<HHH", 0, 1, len(frames))
    offset = 6 + 16 * len(frames)
    for size, data in frames:
        out += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    return out + b"".join(data for _, data in frames)


def alpha_range(rows, offset):
    values = [line[i] for line in rows for i in range(offset, len(line), 4)]
    return min(values), max(values)


def verify():
    """Checks the committed ICO (7 frames, sizes, 32-bit with alpha) and PNGs. Returns the problems found."""
    problems = []
    ico = (ICONS / "app-icon.ico").read_bytes()
    reserved, kind, count = struct.unpack("<HHH", ico[:6])
    if (reserved, kind) != (0, 1):
        problems.append("app-icon.ico is not an icon file")
    if count != len(ICO_SIZES):
        problems.append(f"app-icon.ico has {count} frames, expected {len(ICO_SIZES)}")
    for index in range(min(count, len(ICO_SIZES))):
        width, height, _, _, planes, bits, length, offset = struct.unpack("<BBBBHHII", ico[6 + 16 * index:22 + 16 * index])
        width, height = width or 256, height or 256
        data = ico[offset:offset + length]
        expected = ICO_SIZES[index]
        if (width, height) != (expected, expected):
            problems.append(f"frame {index} is {width}x{height}, expected {expected}x{expected}")
        if bits != 32:
            problems.append(f"frame {expected} directory says {bits} bits")
        if data[:8] == PNG_SIGNATURE:
            depth, color = struct.unpack(">BB", data[24:26])
            if (depth, color) != (8, 6):
                problems.append(f"frame {expected} PNG is not 8-bit RGBA")
            low, high = alpha_range(rgba_pixels(data), 3)
            frame = "PNG 8-bit RGBA"
        else:
            header = struct.unpack("<IiiHHI", data[:20])
            if (header[0], header[1], header[2], header[4]) != (40, expected, expected * 2, 32):
                problems.append(f"frame {expected} DIB header is not 32-bit {expected}x{expected}")
            pixels = data[40:40 + expected * expected * 4]
            low, high = min(pixels[3::4]), max(pixels[3::4])
            frame = "DIB 32-bit BGRA"
        if low != 0 or high != 255:
            problems.append(f"frame {expected} alpha runs {low}..{high}: expected transparent corners and opaque pixels")
        print(f"  {expected:>3}x{expected:<3} {frame}, alpha {low}..{high}")
    for size in PNG_SIZES:
        png = (ICONS / f"app-icon-{size}.png").read_bytes()
        width, height, depth, color = struct.unpack(">IIBB", png[16:26])
        if (width, height, depth, color) != (size, size, 8, 6):
            problems.append(f"app-icon-{size}.png is not an 8-bit RGBA {size}x{size} PNG")
    print(f"  {len(PNG_SIZES)} PNGs checked")
    accent, edge = launcher_colours()
    problems += check_colours(rgba_pixels((ICONS / "app-icon-256.png").read_bytes()), accent, edge)
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="only verify the committed ICO and PNGs")
    args = parser.parse_args()
    if args.check:
        problems = verify()
        sys.exit("\n".join(problems) if problems else 0)
    rsvg = find_rsvg()
    svg = (ICONS / "app-icon.svg").read_bytes()
    for colour in launcher_colours():
        if colour.lower() not in svg.decode("utf-8").lower():
            sys.exit(f"app-icon.svg does not use the launcher colour {colour}")
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as work:
        pngs = {size: render(rsvg, ICONS / "app-icon.svg", size, pathlib.Path(work)) for size in PNG_SIZES}
    for size, png in pngs.items():
        (ICONS / f"app-icon-{size}.png").write_bytes(png)
    (ICONS / "app-icon.ico").write_bytes(build_ico(pngs))
    print(f"Wrote {len(pngs)} PNGs and app-icon.ico ({', '.join(map(str, ICO_SIZES))}) to {ICONS}")
    problems = verify()
    if problems:
        sys.exit("\n".join(problems))


if __name__ == "__main__":
    main()
