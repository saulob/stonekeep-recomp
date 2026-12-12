"""Differential check of the movie player's video decoders and sound feed: frames and audio chunks of the installed game's
.MVE files through the original instructions (Unicorn) and through the lifted C, comparing every byte written."""
import argparse
import collections
import hashlib
import json
import os
import struct
import sys
import tempfile
import time

import unicorn

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import emu_core  # noqa: E402
import sk_diff  # noqa: E402
import sk_emu  # noqa: E402
import sk_maps  # noqa: E402

ROW_TABLE_SETUP, DECODE_FULL, DECODE_HALF_HEIGHT, DECODE_SKIP_MAP = 0x4AFC89, 0x4AFCC6, 0x4B175C, 0x4AFA1A
ROW_TABLE, ROW_TABLE_BYTES = 0x4FA29C, 256 * 4
DISPLAY_MODE = 0x4FA040
JUMP_TABLES = (0x4FB2DC, 0x4FB31C)  # block handlers, entered by address and lifted as their own functions
CONTINUATIONS = (0x4AFD6C, 0x4B1818)  # return addresses the two dispatch loops push before a handler
WIDTH_PIXELS, FRAME_HEIGHT, ROW_BYTES, TRUE_COLOR = 0x69D888, 0x69D8A4, 0x69D880, 0x69D884
ROW_STEP, BLOCK_ROW_STEP, BUFFER_A, BUFFER_B, BLOCK_COUNTS = 0x69D89C, 0x69D8A0, 0x69D8A8, 0x69D8AC, 0x69D98E

MOVIE, MOVIE_BYTES = 0x0C000000, 0xB8000
FRAME_A, FRAME_B = MOVIE + 0x10000, MOVIE + 0x60000
VIDEO_DATA, DECODE_MAP, SKIP_MAP = MOVIE + 0xA0000, MOVIE + 0xB0000, MOVIE + 0xB4000

OP_BUFFERS, OP_SKIP_MAP, OP_DECODE_MAP, OP_VIDEO_SKIP, OP_VIDEO = 0x05, 0x0E, 0x0F, 0x10, 0x11
UNUSED_VIDEO_OPS = (0x06,)

# The sound feed (0x4ACFB0) and the ring it fills: eax points at the samples, 0 for silence, and edx is their length.
AUDIO_FEED = 0x4ACFB0
AUDIO_DRIVER, AUDIO_SLOT_LIMIT, AUDIO_SLOT, AUDIO_OFFSET = 0x4FA258, 0x69D8BC, 0x69D8B8, 0x69D8B4
AUDIO_RING_BYTES, AUDIO_RING, AUDIO_CALLBACK, AUDIO_CONVERT, AUDIO_SIGNED = 0x69D8C0, 0x69D960, 0x69D8B0, 0x69D968, 0x69D94C
RING_BYTES = 0x20000
OP_SHOW, OP_AUDIO, OP_SILENCE = 0x07, 0x08, 0x09

Frame = collections.namedtuple("Frame", "index geometry opcode area decode_map skip_map data")
Sound = collections.namedtuple("Sound", "index length samples")


def lifted_roots(target):
    roots = {ROW_TABLE_SETUP, DECODE_FULL, DECODE_HALF_HEIGHT, DECODE_SKIP_MAP, AUDIO_FEED, *CONTINUATIONS}
    for table in JUMP_TABLES:
        roots |= set(struct.unpack("<16I", target.machine.read(table, 64)))
    return sorted(roots)


def allow_self_modification(machine, address):
    """The decoders patch operands in their own code."""
    region = machine.region_of(address)
    machine.uc.mem_protect(region.start, region.size, unicorn.UC_PROT_ALL)
    region.perms = "rwx"


def child(parent, name):
    match = [e for e in os.listdir(parent) if e.upper() == name] if os.path.isdir(parent) else []
    return os.path.join(parent, match[0]) if match else os.path.join(parent, name)


def movie_files(game):
    folder = child(child(game, "CD"), "MOVIES")
    if not os.path.isdir(folder):
        return []
    return sorted(os.path.join(folder, n) for n in os.listdir(folder) if n.upper().endswith(".MVE"))


def chunks(data):
    """The (opcode, version, body) list of each chunk of a movie, in file order."""
    if not data.startswith(b"Interplay MVE File"):
        raise emu_core.EmulationError("not an Interplay MVE file")
    at = 26
    while at + 4 <= len(data):
        end = at + 4 + struct.unpack_from("<H", data, at)[0]
        at += 4
        opcodes = []
        while at + 4 <= end:
            size, opcode, version = struct.unpack_from("<HBB", data, at)
            opcodes.append((opcode, version, data[at + 4:at + 4 + size]))
            at += 4 + size
        yield opcodes
        at = end


def shown_frames(data):
    """How far the player's frame counter gets: the clock of the subtitles."""
    return sum(opcode == OP_SHOW for opcodes in chunks(data) for opcode, _, _ in opcodes)


def sounds(data):
    index = 0
    for opcodes in chunks(data):
        for opcode, _, body in opcodes:
            if opcode in (OP_AUDIO, OP_SILENCE):
                length = struct.unpack_from("<H", body, 4)[0]
                yield Sound(index, length, body[6:6 + length] if opcode == OP_AUDIO else None)
                index += 1


def frames(data):
    index, geometry = 0, None
    for opcodes in chunks(data):
        decode_map = skip_map = b""
        for opcode, version, body in opcodes:
            if opcode == OP_BUFFERS:
                width, height = struct.unpack_from("<2H", body)
                count = struct.unpack_from("<H", body, 4)[0] if version >= 1 else 1
                if version >= 2 and struct.unpack_from("<H", body, 6)[0]:
                    raise emu_core.EmulationError("true colour movies are not covered")
                geometry = (width, height, count)
            elif opcode == OP_DECODE_MAP:
                decode_map = body
            elif opcode == OP_SKIP_MAP:
                skip_map = body
            elif opcode in UNUSED_VIDEO_OPS:
                raise emu_core.EmulationError("video opcode 0x%02X is not covered" % opcode)
            elif opcode in (OP_VIDEO_SKIP, OP_VIDEO):
                area = struct.unpack_from("<4H", body, 4)
                yield Frame(index, geometry, opcode, area, decode_map, skip_map, body[14:])
                index += 1


def block_encodings(frame):
    blocks = frame.area[2] * frame.area[3]
    return {(frame.decode_map[i // 2] >> (4 * (i & 1))) & 15 for i in range(min(blocks, 2 * len(frame.decode_map)))}


def select(every, spread, seen):
    """Evenly spaced frames, plus each frame that is the first of the run to use a block encoding (added to seen)."""
    chosen = {i * (len(every) - 1) // max(spread - 1, 1) for i in range(spread)} if every else set()
    for position, frame in enumerate(every):
        if frame.opcode == OP_VIDEO and block_encodings(frame) - seen:
            seen |= block_encodings(frame)
            chosen.add(position)
    return [every[i] for i in sorted(chosen)]


def noise(label, size):
    return hashlib.shake_256(label.encode("ascii")).digest(size)


def frame_case(movie, frame, function):
    width, height, count = frame.geometry
    mode = 1 if function == DECODE_HALF_HEIGHT else 0
    pixels, rows = width * 8, height * count * 8 >> mode
    size = pixels * rows
    words = {WIDTH_PIXELS: pixels, FRAME_HEIGHT: rows, ROW_BYTES: pixels * count * 8, TRUE_COLOR: 0,
             ROW_STEP: pixels * count - 8, BLOCK_ROW_STEP: pixels * 7 * count, BUFFER_A: FRAME_A, BUFFER_B: FRAME_B,
             DISPLAY_MODE: mode}
    pokes = [(a, struct.pack("<I", v)) for a, v in words.items()]
    pokes.append((BLOCK_COUNTS, bytes((count & 0xFF, height & 0xFF))))
    pokes += [(FRAME_A, noise("%s:%d:a" % (movie, frame.index), size)),
              (FRAME_B, noise("%s:%d:b" % (movie, frame.index), size)),
              (VIDEO_DATA, frame.data), (DECODE_MAP, frame.decode_map), (SKIP_MAP, frame.skip_map)]
    stack = (DECODE_MAP, VIDEO_DATA) + frame.area
    if function == DECODE_SKIP_MAP:
        stack = (SKIP_MAP,) + stack
    return sk_diff.Case(function, (0, 0, 0, 0) + stack, [p for p in pokes if p[1]])


def sound_cases(movie, every):
    """The first, longest and last samples and the first silence, one more where the ring wraps and one in a later slot."""
    samples = [s for s in every if s.samples]
    chosen = [samples[0], max(samples, key=lambda s: s.length), samples[-1]] if samples else []
    chosen += [s for s in every if s.samples is None][:1]
    placed = [(s, 0, 0) for s in {s.index: s for s in chosen}.values()]
    if samples:
        placed += [(samples[0], RING_BYTES - samples[0].length // 2, 0), (samples[-1], 0x40, 58)]
    cases = []
    for sound, offset, slot in placed:
        words = {AUDIO_DRIVER: 0, AUDIO_SLOT_LIMIT: 0, AUDIO_SLOT: slot, AUDIO_OFFSET: offset, AUDIO_RING_BYTES: RING_BYTES,
                 AUDIO_RING: FRAME_A, AUDIO_CALLBACK: 0, AUDIO_CONVERT: 0, AUDIO_SIGNED: 0}
        pokes = [(a, struct.pack("<I", v)) for a, v in words.items()]
        pokes.append((FRAME_A, noise("%s:%d:ring" % (movie, sound.index), RING_BYTES)))
        if sound.samples:
            pokes.append((VIDEO_DATA, sound.samples))
        cases.append(sk_diff.Case(AUDIO_FEED, (VIDEO_DATA if sound.samples else 0, sound.length), pokes))
    return cases


def movie_pages(target):
    return sk_diff.guest_pages(target) + [(a, target.machine.read(a, emu_core.PAGE))
                                          for a in range(MOVIE, MOVIE + MOVIE_BYTES, emu_core.PAGE)]


def check_cases(target, executable, cases, directory, failures):
    """Runs the cases both ways and returns how many of them wrote to memory."""
    lifted = sk_diff.run_lifted(executable, target, movie_pages(target), cases, directory)
    wrote = 0
    for case, outcome in zip(cases, lifted):
        original, changes = sk_diff.run_original(target, case)
        report = sk_diff.compare(case, original, changes, outcome)
        wrote += bool(changes)
        if report["contract"] and len(failures) < 10:
            failures.append({"function": "0x%08X" % case.function, "contract": report["contract"]})
    return wrote


def differential(game, spread=3, half_height_frames=1, budget=110.0, only=()):
    limits = emu_core.Limits(instructions=1_000_000, timeout_ms=5000)
    target = sk_emu.Stonekeep(sk_maps.game_exe(game), limits=limits)
    target.machine.map("movie", MOVIE, MOVIE_BYTES, "rw")
    allow_self_modification(target.machine, DECODE_FULL)
    started, digests, failures = time.monotonic(), {}, []
    summary = {"movies": 0, "distinct_movies": 0, "frames_in_movies": 0, "cases": collections.Counter(),
               "cases_writing_memory": 0, "block_encodings": set(), "failures": failures, "warnings": []}
    with tempfile.TemporaryDirectory(prefix="skmve-") as directory:
        executable, summary["warnings"], _ = sk_diff.build_host(lifted_roots(target), directory)
        for path in movie_files(game):
            name = os.path.basename(path).upper()
            if only and name not in only:
                continue
            with open(path, "rb") as stream:
                data = stream.read()
            summary["movies"] += 1
            if digests.setdefault(hashlib.sha256(data).hexdigest(), name) != name:
                continue
            summary["distinct_movies"] += 1
            every = list(frames(data))
            summary["frames_in_movies"] += len(every)
            chosen = select(every, spread, summary["block_encodings"])
            if not chosen:
                continue
            width, _, _ = chosen[0].geometry
            stride = [(WIDTH_PIXELS, struct.pack("<I", width * 8))]
            target.machine.write(ROW_TABLE, bytes(ROW_TABLE_BYTES))
            setup = sk_diff.Case(ROW_TABLE_SETUP, pokes=stride)
            check_cases(target, executable, [setup], directory, failures)
            target.machine.write(*stride[0])
            target.call(ROW_TABLE_SETUP)
            cases = [frame_case(name, f, DECODE_SKIP_MAP if f.opcode == OP_VIDEO_SKIP else DECODE_FULL)
                     for f in chosen]
            full = [f for f in chosen if f.opcode == OP_VIDEO]
            cases += [frame_case(name, f, DECODE_HALF_HEIGHT) for f in full[:half_height_frames]]
            cases += sound_cases(name, list(sounds(data)))
            summary["cases_writing_memory"] += check_cases(target, executable, cases, directory, failures)
            summary["cases"].update("0x%08X" % c.function for c in cases)
            if failures or time.monotonic() - started > budget:
                break
    summary["seconds"] = round(time.monotonic() - started, 1)
    summary["over_budget"] = summary["seconds"] > budget
    summary["cases"] = dict(sorted(summary["cases"].items()))
    summary["block_encodings"] = sorted(summary["block_encodings"])
    return summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", default=os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir())
    parser.add_argument("--movie", action="append", default=[], help="check only this file name")
    parser.add_argument("--frames", type=int, default=3, help="evenly spaced frames per movie")
    parser.add_argument("--budget", type=float, default=110.0, help="seconds")
    parser.add_argument("--out", help="write the JSON summary here (outside the repository)")
    args = parser.parse_args(argv)
    if args.out and sk_maps._inside_repository(args.out):
        parser.error("%s is inside the repository" % args.out)
    summary = differential(args.game, spread=args.frames, budget=args.budget,
                           only=[m.upper() for m in args.movie])
    text = json.dumps(summary, indent=1)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as stream:
            stream.write(text)
    print(text)
    return 1 if summary["failures"] or summary["over_budget"] or not summary["cases"] else 0


if __name__ == "__main__":
    sys.exit(main())
