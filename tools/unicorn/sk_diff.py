"""Differential check: the same guest state through the original instructions (Unicorn) and through the lifted C
(compiled into a small host). Only the selected functions and what they call are compiled."""
import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import emu_core  # noqa: E402
import sk_emu  # noqa: E402
import sk_maps  # noqa: E402
from run_lift import OVERRIDES  # noqa: E402

ROOT = sk_emu.ROOT
GENERATED = os.path.join(ROOT, "src", "recomp", "gen")
RUNTIME = os.path.join(ROOT, "third_party", "pcrecomp", "runtime", "recomp32")
CLOSURE_LIMIT = 200
STACK_BYTES = 0x4000
EFLAGS_COMPARED = 0x8C5
HOST_ORDER = ("eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp")
CONTRACT = ("eax", "ebx", "esi", "edi", "ebp", "esp")
CASE_SCRATCH = sk_emu.SCRATCH + sk_emu.SCRATCH_SIZE - emu_core.PAGE

CELL_POINTER, CELL_BOUNDARY, CELL_GET, CELL_SET = 0x42C0D9, 0x42C0FE, 0x42C14D, 0x42C231
SIDE_GET, SIDE_SET, VIEW_DISTANCE = 0x42C2F4, 0x42C325, 0x403646
XOR_HASH, SHIFT_HASH = 0x46EFE5, 0x46F02D


class Case:
    def __init__(self, function, arguments=(), pokes=()):
        self.function, self.arguments, self.pokes = function, tuple(arguments), list(pokes)

    def __repr__(self):
        return "0x%08X(%s)" % (self.function, ", ".join(str(a) for a in self.arguments))


def navigation_cases(memory):
    """Cell access, direction and hashing cases built from the level the snapshot has loaded."""
    grid = sk_maps.snapshot_level(memory)
    width, height = grid["width"], grid["height"]
    every = [(x, y) for y in range(height) for x in range(width)]
    explored = sorted(sk_maps.explored_cells(grid["cells"]))
    sample = explored + every[::11]
    cases = [Case(CELL_POINTER, (y, x)) for x, y in every]
    cases += [Case(CELL_BOUNDARY, (y, x)) for x, y in every]
    cases += [Case(CELL_GET, (field, y, x)) for field in range(1, 15) for x, y in sample]
    cases += [Case(CELL_SET, (field, y, x, value)) for field in range(1, 15) for x, y in sample[:6]
              for value in (0, 1, 0x10, 0xFFFFFF9C)]
    cases += [Case(SIDE_GET, (direction, y, x)) for direction in range(4) for x, y in sample]
    cases += [Case(SIDE_SET, (direction, y, x, 7)) for direction in range(4) for x, y in sample[:8]]
    for x, y in explored:
        position = [(sk_maps.PLAYER_X, struct.pack("<h", x)), (sk_maps.PLAYER_Y, struct.pack("<h", y))]
        cases += [Case(VIEW_DISTANCE, (direction,), position) for direction in range(4)]
    for name in sk_maps.LEVEL_NAMES:
        text = [(CASE_SCRATCH, (name.upper() + ".MAZ").encode() + b"\0")]
        cases += [Case(XOR_HASH, (CASE_SCRATCH,), text), Case(SHIFT_HASH, (CASE_SCRATCH,), text)]
    return cases


def lifted_bodies():
    bodies = {}
    for name in sorted(os.listdir(GENERATED)) if os.path.isdir(GENERATED) else []:
        if not (name.startswith("recomp_0") and name.endswith(".c")):
            continue
        with open(os.path.join(GENERATED, name), encoding="latin1") as stream:
            text = stream.read()
        for match in re.finditer(r"^void sub_([0-9A-F]{8})\(void\) \{\n", text, re.M):
            end = text.index("\n}\n", match.end())
            bodies[int(match.group(1), 16)] = text[match.start():end + 3]
    if not bodies:
        raise emu_core.EmulationError("no lifted code in %s: run tools/run_lift.py first" % GENERATED)
    return bodies


def closure(roots, bodies):
    needed, pending = set(), list(roots)
    while pending:
        address = pending.pop()
        if address in needed:
            continue
        if address in OVERRIDES:
            raise emu_core.EmulationError("0x%08X is a hand-written override; it is not compared as a lifted "
                                          "equivalent" % address)
        if address not in bodies:
            raise emu_core.EmulationError("0x%08X has no lifted body" % address)
        needed.add(address)
        body = bodies[address]
        pending += [int(a, 16) for a in re.findall(r"\bsub_([0-9A-F]{8})\(\)", body)]
        pending += [int(a, 16) for a in re.findall(r"RECOMP_(?:TAIL_CALL|CALL)\w*\(sub_([0-9A-F]{8})", body)]
        pending += [int(a, 16) for a in re.findall(r"RECOMP_ITAIL\(0x([0-9A-F]{8})u\)", body) if int(a, 16) in bodies]
        if len(needed) > CLOSURE_LIMIT:
            raise emu_core.EmulationError("more than %d lifted functions reached; pick a narrower one" % CLOSURE_LIMIT)
    return sorted(needed)


def find_compiler():
    for candidate in (os.environ.get("CC"), shutil.which("clang"), r"C:\msys64\clang64\bin\clang.exe",
                      shutil.which("gcc")):
        if candidate and (os.path.isfile(candidate) or shutil.which(candidate)):
            return candidate
    return None


def build_host(functions, directory, compiler=None):
    """Returns (executable, compiler warnings from the hand-written host)."""
    compiler = compiler or find_compiler()
    if not compiler:
        raise emu_core.EmulationError("no C compiler found (set CC)")
    bodies = lifted_bodies()
    members = closure(functions, bodies)
    with open(os.path.join(directory, "lifted_subset.c"), "w", encoding="latin1") as stream:
        stream.write('#define RECOMP_GENERATED_CODE\n#include "recomp_types.h"\n#include "recomp_funcs.h"\n'
                     "#include <math.h>\n#include <string.h>\n\n")
        stream.write("\n".join(bodies[a] for a in members))
    with open(os.path.join(directory, "lifted_table.h"), "w", encoding="ascii") as stream:
        stream.write('#include "recomp_funcs.h"\nstatic const recomp_dispatch_entry_t lifted_table[] = {\n')
        stream.write("".join("    {0x%08Xu, sub_%08X},\n" % (a, a) for a in members) + "};\n")
    executable = os.path.join(directory, "lifted_host.exe" if os.name == "nt" else "lifted_host")
    environment = dict(os.environ)
    if os.path.dirname(compiler):
        environment["PATH"] = os.path.dirname(compiler) + os.pathsep + environment.get("PATH", "")
    common = [compiler, "-O1", "-fno-strict-aliasing", "-fwrapv", "-isystem", RUNTIME, "-isystem", GENERATED,
              "-I", directory, "-D_CRT_SECURE_NO_WARNINGS"]
    if "clang" in os.path.basename(compiler):  # as CMakeLists.txt builds the game
        common += ["-mllvm", "-fixup-byte-word-insts=false"]
    warnings = []
    for source, flags in (("lifted_subset.c", ["-w"]), (os.path.join(HERE, "lifted_host.c"), ["-Wall", "-Wextra"])):
        path = source if os.path.isabs(source) else os.path.join(directory, source)
        output = os.path.join(directory, os.path.basename(source) + ".o")
        done = subprocess.run(common + flags + ["-c", path, "-o", output], capture_output=True, text=True,
                              env=environment, timeout=600)
        if done.returncode:
            raise emu_core.EmulationError("compile failed:\n" + done.stderr[-4000:])
        warnings += [line for line in done.stderr.splitlines() if "warning" in line]
    objects = [os.path.join(directory, n) for n in ("lifted_subset.c.o", "lifted_host.c.o")]
    done = subprocess.run([compiler] + objects + ["-o", executable], capture_output=True, text=True,
                          env=environment, timeout=600)
    if done.returncode:
        raise emu_core.EmulationError("link failed:\n" + done.stderr[-4000:])
    warnings += [line for line in done.stderr.splitlines() if "warning" in line]
    return executable, warnings, members


def guest_pages(target):
    ranges = [(o["addr"], o["vsize"]) for o in target.objects] + [(CASE_SCRATCH, emu_core.PAGE)]
    pages = []
    for start, size in ranges:
        for address in range(start, start + size, emu_core.PAGE):
            pages.append((address, target.machine.read(address, emu_core.PAGE)))
    return pages


def _initial_registers(target, case):
    registers = dict.fromkeys(emu_core.REGISTERS, 0)
    registers.update(zip(sk_emu.WATCOM_ARGUMENTS, case.arguments))
    registers["esp"] = target.stack_top
    return registers


def _lifted_stack(target, case):
    """Arguments past the fourth, as the stack pointer and poke the lifted host needs."""
    stack = case.arguments[4:]
    esp = target.stack_top - 4 * len(stack)
    return esp, [(esp, struct.pack("<%dI" % len(stack), *(a & 0xFFFFFFFF for a in stack)))] if stack else []


def _in_stack(target, address):
    return target.stack_top - STACK_BYTES <= address < target.stack_top + sk_emu.STACK_HEADROOM


def run_original(target, case):
    machine = target.machine
    saved = [(a, machine.read(a, len(d))) for a, d in case.pokes]
    for address, data in case.pokes:
        machine.write(address, data)
    registers = _initial_registers(target, case)
    result = target.call(case.function, registers=registers, stack=case.arguments[4:],
                         trace=emu_core.Trace(calls=False))
    changes = {a: new for a, (_, new) in result.changes.items() if not _in_stack(target, a)}
    machine.undo(result)
    for address, data in saved:
        machine.write(address, data)
    return result, changes


def run_lifted(executable, target, pages, cases, directory):
    blob = bytearray(struct.pack("<I", len(pages)))
    for address, data in pages:
        blob += struct.pack("<I", address) + data
    blob += struct.pack("<I", len(cases))
    for case in cases:
        registers = _initial_registers(target, case)
        registers["esp"], stack = _lifted_stack(target, case)
        pokes = case.pokes + stack
        blob += struct.pack("<10I", case.function, *(registers[r] & 0xFFFFFFFF for r in HOST_ORDER), len(pokes))
        for address, data in pokes:
            blob += struct.pack("<II", address, len(data)) + data
    paths = [os.path.join(directory, n) for n in ("cases.bin", "results.bin")]
    with open(paths[0], "wb") as stream:
        stream.write(blob)
    done = subprocess.run([executable] + paths, capture_output=True, text=True, timeout=300)
    if done.returncode:
        raise emu_core.EmulationError("lifted host failed (%d): %s" % (done.returncode, done.stderr[-2000:]))
    with open(paths[1], "rb") as stream:
        data = stream.read()
    outcomes, at = [], 0
    for _ in cases:
        values = struct.unpack_from("<9I", data, at)
        at += 36
        changes = {}
        while True:
            address = struct.unpack_from("<I", data, at)[0]
            at += 4
            if address == 0xFFFFFFFF:
                break
            if not _in_stack(target, address):
                changes[address] = data[at]
            at += 4
        outcomes.append((dict(zip(HOST_ORDER, values[:8])), values[8], changes))
    return outcomes


def compare(case, original, changes, lifted):
    registers, flags, lifted_changes = lifted
    report = {"case": repr(case), "status": original.status, "contract": [], "scratch": [], "flags": None}
    if original.status != "returned":
        report["contract"].append("original did not return: %s" % original.detail)
        return report
    for name in HOST_ORDER:
        if original.registers[name] != registers[name]:
            line = "%s original=0x%08X lifted=0x%08X" % (name, original.registers[name], registers[name])
            report["contract" if name in CONTRACT else "scratch"].append(line)
    if changes != lifted_changes:
        differing = sorted(set(changes.items()) ^ set(lifted_changes.items()))[:8]
        report["contract"].append("memory: " + ", ".join("0x%08X=%02X" % d for d in differing))
    if original.eflags & EFLAGS_COMPARED != flags:
        report["flags"] = "original=0x%03X lifted=0x%03X" % (original.eflags & EFLAGS_COMPARED, flags)
    return report


def differential(snapshot, cases=None, exe=None, directory=None, compiler=None):
    target = sk_emu.Stonekeep(exe, snapshot)
    cases = cases or navigation_cases(target.snapshot)
    with tempfile.TemporaryDirectory(prefix="skdiff-") as temporary:
        directory = directory or temporary
        os.makedirs(directory, exist_ok=True)
        executable, warnings, members = build_host(sorted({c.function for c in cases}), directory, compiler)
        pages = guest_pages(target)
        lifted = run_lifted(executable, target, pages, cases, directory)
    summary = {"snapshot": os.path.basename(os.path.normpath(snapshot)), "lifted_functions": len(members),
               "warnings": warnings, "functions": {}, "failures": []}
    for case, outcome in zip(cases, lifted):
        original, changes = run_original(target, case)
        report = compare(case, original, changes, outcome)
        row = summary["functions"].setdefault("0x%08X" % case.function,
                                              {"cases": 0, "failed": 0, "scratch_differences": 0,
                                               "flag_differences": 0, "cases_writing_memory": 0})
        row["cases"] += 1
        row["failed"] += bool(report["contract"])
        row["scratch_differences"] += bool(report["scratch"])
        row["flag_differences"] += report["flags"] is not None
        row["cases_writing_memory"] += bool(changes)
        if report["contract"] and len(summary["failures"]) < 20:
            summary["failures"].append(report)
    return summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshot", required=True, help="memory.bin or a scene_capture_N folder")
    parser.add_argument("--exe", default=sk_emu.default_exe())
    parser.add_argument("--build-dir", help="keep the build here instead of a temporary folder (outside the repo)")
    parser.add_argument("--out", help="write the JSON summary here")
    args = parser.parse_args(argv)
    for path in (args.build_dir, args.out):
        if path and sk_maps._inside_repository(path):
            parser.error("%s is inside the repository" % path)
    summary = differential(args.snapshot, exe=args.exe, directory=args.build_dir)
    text = json.dumps(summary, indent=1)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as stream:
            stream.write(text)
    print(text)
    return 1 if any(f["failed"] for f in summary["functions"].values()) else 0


if __name__ == "__main__":
    sys.exit(main())
