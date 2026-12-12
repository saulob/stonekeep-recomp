#!/usr/bin/env python3
"""Compares the pixels the graphics tests read back on Windows (Direct3D 11) and Linux (Vulkan).

Each folder holds <group>.list and <name>.raw files written under STONEKEEP_SCENE_DUMP (tests/pixel_dump.h).
"""
from __future__ import annotations

import argparse
import json
import pathlib
import re
import struct
import sys

GROUPS = ("scene", "video")
NAME = re.compile(r"^(scene|video)_[0-9]+$")
CHUNK = 1 << 14
# The share of one picture each kind of difference beyond one rounding step may cover.
TIE_SHARE = 2e-4
STACKED_SHARE = 1e-4


def distance(a: bytes, i: int, b: bytes, j: int) -> int:
    return max(abs(a[i] - b[j]), abs(a[i + 1] - b[j + 1]), abs(a[i + 2] - b[j + 2]))


def beside(a: bytes, width: int, b: bytes, i: int, tolerance: int) -> bool:
    """True when the Linux pixel is what Direct3D put next to it: a pixel centre on the line between two texels."""
    height = len(a) // 4 // width
    y, x = divmod(i // 4, width)
    return any(distance(a, 4 * (ny * width + nx), b, i) <= tolerance
               for ny in range(max(y - 1, 0), min(y + 2, height))
               for nx in range(max(x - 1, 0), min(x + 2, width)) if (nx, ny) != (x, y))


def compare(a: bytes, b: bytes, width: int, tolerance: int) -> dict:
    """Differing pixels by kind; alpha is not part of the picture."""
    found = {"rounding": 0, "tie": 0, "stacked": 0, "unexplained": 0, "worst": 0}
    for start in range(0, len(a), CHUNK):
        if a[start:start + CHUNK] == b[start:start + CHUNK]:
            continue
        for i in range(start, min(start + CHUNK, len(a)), 4):
            if a[i:i + 3] == b[i:i + 3]:
                continue
            step = distance(a, i, b, i)
            found["worst"] = max(found["worst"], step)
            if step <= tolerance:
                found["rounding"] += 1
            elif beside(a, width, b, i, tolerance):
                found["tie"] += 1
            elif step <= tolerance + 1:
                found["stacked"] += 1
            else:
                found["unexplained"] += 1
    return found


def names(folder: pathlib.Path, group: str) -> list[str]:
    listed = (folder / f"{group}.list").read_text(encoding="ascii").split()
    if not listed or not all(NAME.match(name) for name in listed):
        raise ValueError(f"{folder / (group + '.list')} names no pictures")
    return listed


def picture(path: pathlib.Path) -> tuple[tuple[int, int], bytes]:
    data = path.read_bytes()
    width, height = struct.unpack_from("<ii", data)
    if width <= 0 or height <= 0 or len(data) != 8 + width * height * 4:
        raise ValueError(f"{path} is not a whole picture")
    return (width, height), data[8:]


def parity(windows: pathlib.Path, linux: pathlib.Path, tolerance: int) -> dict:
    report = {"tolerance": tolerance, "pictures": 0, "identical": 0, "total_pixels": 0, "rounding": 0, "tie": 0,
              "stacked": 0, "unexplained": 0, "worst": 0, "failures": []}
    for group in GROUPS:
        ours, theirs = names(windows, group), names(linux, group)
        if ours != theirs:
            report["failures"].append(f"{group}: {len(ours)} pictures on Windows, {len(theirs)} on Linux")
            continue
        for name in ours:
            size, a = picture(windows / f"{name}.raw")
            other, b = picture(linux / f"{name}.raw")
            report["pictures"] += 1
            if size != other:
                report["failures"].append(f"{name}: {size} on Windows, {other} on Linux")
                continue
            found = compare(a, b, size[0], tolerance)
            total = size[0] * size[1]
            report["total_pixels"] += total
            report["identical"] += found["worst"] == 0
            report["worst"] = max(report["worst"], found["worst"])
            for kind in ("rounding", "tie", "stacked", "unexplained"):
                report[kind] += found[kind]
            if found["unexplained"] or found["tie"] > total * TIE_SHARE or found["stacked"] > total * STACKED_SHARE:
                report["failures"].append(f"{name}: {size[0]}x{size[1]}, {found}")
    return report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("windows", type=pathlib.Path)
    parser.add_argument("linux", type=pathlib.Path)
    parser.add_argument("--tolerance", type=int, default=1, help="colour levels counted as one rounding step")
    parser.add_argument("--out", type=pathlib.Path, help="write the report as JSON")
    args = parser.parse_args()
    try:
        report = parity(args.windows, args.linux, args.tolerance)
    except (OSError, ValueError, struct.error) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 2
    if args.out:
        args.out.write_text(json.dumps(report, indent=1) + "\n", encoding="utf-8")
    for failure in report["failures"]:
        print(f"FAIL {failure}")
    print(f"scene parity: {report['pictures']} pictures, {report['identical']} identical; of {report['total_pixels']} pixels "
          f"{report['rounding']} differ by one rounding step, {report['tie']} are texel-edge ties, {report['stacked']} stack two "
          f"steps, {report['unexplained']} are unexplained; {len(report['failures'])} failures")
    return 1 if report["failures"] else 0


if __name__ == "__main__":
    sys.exit(main())
