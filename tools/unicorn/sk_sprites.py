"""Replays the sprite blits of an Alt+F8 capture through the original blitter, where the drawing code the game
generates at run time executes as real x86, and compares pixels and stores with what the recompiled build drew."""
import argparse
import collections
import json
import os
import struct
from dataclasses import dataclass

import emu_core
import sk_emu

DRAW = 0x419DB0
VARIANTS = (0x419420, 0x419670, 0x419820, 0x4199E0, 0x419BB0)
ENGINE_FREE = 0x45EB68
BUILD_FIXED_ROUTINES = 0x4190D0
BLIT_BUFFER_POINTER, BLIT_BUFFER_BYTES, FIXED_BUFFER_BYTES = 0x4E48F4, 0x7BCC, 0x1F7F
CODE, CODE_BYTES, FIXED_OFFSET = 0x0D000000, 0xA000, 0x8000
GLOBALS = 0x60A0E0
FIXED_ROUTINE_POINTERS = (0x60A158, 0x60A16C, 0x60A170)
BACKBUFFER, SCREEN_W, SCREEN_H = 0x663070, 320, 200
# The ranges the recompiled runtime replaces with its executor's opcodes (src/runtime/sprite_code.c).
TEMPLATES = ((0x418500, 0x69), (0x4E48F0, 2))
RECORD_HEADER, DESCRIPTOR_BYTES, GLOBALS_BYTES, STORE_BYTES = 28, 0x40, 0xC0, 12


@dataclass
class Blit:
    tick: int
    caller: int
    descriptor_va: int
    x: int
    y: int
    width: int
    height: int
    descriptor: bytes
    globals: bytes
    before: bytes
    after: bytes
    stores: list
    reads: list
    source: bytes

    @property
    def source_va(self):
        return struct.unpack_from("<I", self.descriptor)[0]

    @property
    def source_complete(self):
        """Whether the captured bytes hold the run-length stream up to the last clipped pixel: a control byte's
        bit 7 marks a transparent run, anything else is followed by that many literal pixels."""
        stride, _, skip_x, skip_y, width, height = struct.unpack_from("<6I", self.descriptor, 8)
        needed = stride * (skip_y + height - 1) + skip_x + width
        offset = pixels = 0
        while pixels < needed:
            if offset >= len(self.source):
                return False
            run = self.source[offset] & 0x7F
            literals = 0 if self.source[offset] & 0x80 else min(run, needed - pixels)
            offset += 1 + literals
            pixels += run
        return offset <= len(self.source)

    def missing_source(self):
        """The trace keeps only the clipped width * height bytes, but the run-length stream of the whole image up
        to the last clipped row can be longer. Past the end, only what a captured store read is known."""
        end = self.source_va + len(self.source)
        return {address: pixel for address, pixel in self.reads if address >= end}


def read_blits(path):
    with open(path, "rb") as stream:
        data = stream.read()
    if data[:8] != b"SKBLIT04":
        raise ValueError("%s is not a SKBLIT04 trace" % path)
    offset = 8

    def take(size):
        nonlocal offset
        if offset + size > len(data):
            raise ValueError("%s is truncated" % path)
        offset += size
        return data[offset - size:offset]

    blits = []
    while offset < len(data):
        header = struct.unpack("<7I", take(RECORD_HEADER))
        descriptor, saved = take(DESCRIPTOR_BYTES), take(GLOBALS_BYTES)
        area = header[5] * header[6]
        before, after = take(area), take(area)
        count = struct.unpack("<I", take(4))[0]
        records = list(struct.iter_unpack("<IIBBBx", take(count * STORE_BYTES)))
        stores = [(dest, size, stored) for _, dest, _, stored, size in records]
        reads = [(source, pixel) for source, _, pixel, _, _ in records]
        source_w, source_h = struct.unpack_from("<2I", descriptor, 24)
        length = (source_w * source_h) & 0xFFFFFFFF
        source = take(length if length <= SCREEN_W * SCREEN_H else 0)
        blits.append(Blit(*header, descriptor, saved, before, after, stores, reads, source))
    return blits


class Replayer:
    def __init__(self, memory, exe=None, limits=None):
        limits = limits or emu_core.Limits(instructions=40_000_000, timeout_ms=60_000, log_records=200_000)
        self.target = sk_emu.Stonekeep(exe, memory, limits)
        machine, image, base = self.target.machine, self.target.image, self.target.base
        for start, size in TEMPLATES:
            machine.write(start, bytes(image[start - base:start - base + size]))
        machine.map("sprite-code", CODE, CODE_BYTES, "rwx")
        machine.stub(sk_emu.ENGINE_ALLOC, "engine_alloc", self._allocate,
                     "0x45EC22 returns a block of eax bytes from the CRT allocator")
        machine.stub(ENGINE_FREE, "engine_free", lambda machine: None,
                     "0x419DB0 hands back the block it allocated itself and then clears its pointer")
        # The 1:1 routines built at startup are in the capture as native opcodes, so the original builds them again.
        built = self.target.call(BUILD_FIXED_ROUTINES)
        if not built.complete:
            raise emu_core.EmulationError("cannot rebuild the fixed blit routines: %s" % built.detail)
        self.fixed_pointers = [(address, machine.u32(address)) for address in FIXED_ROUTINE_POINTERS]

    @staticmethod
    def _allocate(machine):
        sizes = {BLIT_BUFFER_BYTES: CODE, FIXED_BUFFER_BYTES: CODE + FIXED_OFFSET}
        if machine.reg("eax") not in sizes:
            raise emu_core.EmulationError("unexpected allocation of %d bytes" % machine.reg("eax"))
        return sizes[machine.reg("eax")]

    def _provide(self, address, data):
        """Writes recorded input; the snapshot omits all-zero pages, so a source buffer may need one back."""
        machine = self.target.machine
        for page in range(address & ~(emu_core.PAGE - 1), address + len(data), emu_core.PAGE):
            if page not in self.target.snapshot.pages and not machine.region_of(page):
                machine.authorise({page: bytes(emu_core.PAGE)}, "zero-at-capture")
        machine.write(address, data)

    def replay(self, blit):
        machine = self.target.machine
        machine.write(GLOBALS, blit.globals)
        for address, value in self.fixed_pointers:
            machine.write32(address, value)
        machine.write32(BLIT_BUFFER_POINTER, 0)
        machine.write(blit.descriptor_va, blit.descriptor)
        if blit.source:
            self._provide(blit.source_va, blit.source)
        missing = blit.missing_source()
        for address, pixel in missing.items():
            self._provide(address, bytes([pixel]))
        for row in range(blit.height):
            machine.write(BACKBUFFER + (blit.y + row) * SCREEN_W + blit.x,
                          blit.before[row * blit.width:(row + 1) * blit.width])
        screen = bytearray(machine.read(BACKBUFFER, SCREEN_W * SCREEN_H))
        machine.uc.ctl_flush_tb()
        result = self.target.call(DRAW, blit.descriptor_va,
                                  trace=emu_core.Trace(writes=((BACKBUFFER, BACKBUFFER + SCREEN_W * SCREEN_H),)))
        drawn = machine.read(BACKBUFFER, SCREEN_W * SCREEN_H)
        for row in range(blit.height):
            start = (blit.y + row) * SCREEN_W + blit.x
            screen[start:start + blit.width] = blit.after[row * blit.width:(row + 1) * blit.width]
        stores = [(address, size, value & 0xFF) for pc, _, address, size, value in result.accesses
                  if CODE <= pc < CODE + CODE_BYTES]
        report = {
            "status": result.status, "detail": result.detail, "truncated": result.truncated,
            "block_instructions": result.block_instructions,
            "variants": sorted({"0x%06X" % target for _, target in result.calls if target in VARIANTS}),
            "differing_pixels": sum(a != b for a, b in zip(drawn, screen)),
            "source_complete": blit.source_complete, "source_bytes_from_trace": len(missing),
            "generated_stores": len(stores), "captured_stores": len(blit.stores),
            "stores_match": stores == blit.stores,
        }
        report["match"] = (result.complete and not result.truncated and report["differing_pixels"] == 0
                           and report["stores_match"])
        machine.undo(result)
        return report


def replay_capture(directory, exe=None, limit=None):
    blits = read_blits(os.path.join(directory, "blits.bin"))[:limit]
    summary = {"capture": os.path.basename(os.path.normpath(directory)), "blits": len(blits), "matched": 0,
               "complete_input": 0, "complete_input_matched": 0, "stores": 0, "block_instructions": 0,
               "variants": collections.Counter(), "mismatches": []}
    if not blits:
        return summary
    replayer = Replayer(os.path.join(directory, "memory.bin"), exe)
    for index, blit in enumerate(blits):
        report = replayer.replay(blit)
        summary["variants"].update(report["variants"])
        summary["stores"] += report["generated_stores"]
        summary["block_instructions"] += report["block_instructions"]
        summary["matched"] += report["match"]
        summary["complete_input"] += report["source_complete"]
        summary["complete_input_matched"] += report["source_complete"] and report["match"]
        if not report["match"]:
            summary["mismatches"].append(dict(report, blit=index, caller="0x%08X" % blit.caller))
    return summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", help="Alt+F8 capture directories holding blits.bin and memory.bin")
    parser.add_argument("--exe")
    parser.add_argument("--limit", type=int, help="replay at most this many blits per capture")
    parser.add_argument("--out")
    options = parser.parse_args(argv)
    summaries = []
    for directory in options.captures:
        summary = replay_capture(directory, options.exe, options.limit)
        summaries.append(summary)
        print("%s: %d/%d blits match (%d/%d with complete captured input), %d generated stores, variants %s" % (
            summary["capture"], summary["matched"], summary["blits"], summary["complete_input_matched"],
            summary["complete_input"], summary["stores"], dict(summary["variants"]) or "-"), flush=True)
    if options.out:
        with open(options.out, "w", encoding="utf-8") as stream:
            json.dump(summaries, stream, indent=1)
    total = {key: sum(s[key] for s in summaries) for key in ("blits", "matched", "complete_input",
                                                              "complete_input_matched")}
    print("total: %(matched)d/%(blits)d blits match; %(complete_input_matched)d/%(complete_input)d "
          "with complete captured input" % total)
    return 0 if total["complete_input_matched"] == total["complete_input"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
