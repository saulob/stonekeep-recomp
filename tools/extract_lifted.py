#!/usr/bin/env python3
"""Copy chosen functions, exactly as the lifter generated them, out of src/recomp/gen into one C file.

The melee flow test compiles those copies together with the real host overrides, so the test runs the code the game
runs. Nothing is lifted or changed here; a function that is not in the generated sources is an error.

    py -3 tools/extract_lifted.py --gen src/recomp/gen --out build/melee_lifted.c 415607 41554E 4156C2
"""
import argparse
import glob
import os
import re
import sys

PROTOTYPE = re.compile(r"^void (\w+)\(void \(\*lifted\)\(void\)\);$")


def function_span(lines, address):
    name = "sub_%08X" % address
    start = next((i for i, line in enumerate(lines) if line in ("void %s(void) {" % name, "void %s_lifted(void) {" % name)), None)
    if start is None:
        return None
    if start and PROTOTYPE.match(lines[start - 1]):
        start -= 1
    end = next(i for i in range(start, len(lines)) if lines[i] == "}")
    if end + 1 < len(lines) and lines[end + 1].startswith("void %s(void) { " % name):
        end += 1
    return lines[start:end + 1]


def extract(gen, addresses):
    sources = sorted(glob.glob(os.path.join(gen, "recomp_*.c")))
    if not sources:
        raise SystemExit("no generated recompilation in %s" % gen)
    found = {}
    for path in sources:
        with open(path, encoding="utf-8", errors="replace") as handle:
            lines = handle.read().split("\n")
        for address in addresses:
            if address not in found:
                span = function_span(lines, address)
                if span:
                    found[address] = span
        if len(found) == len(addresses):
            break
    missing = [hex(a) for a in addresses if a not in found]
    if missing:
        raise SystemExit("not in the generated sources: " + ", ".join(missing))
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--gen", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("addresses", nargs="+")
    args = parser.parse_args()
    addresses = [int(a, 16) for a in args.addresses]
    found = extract(args.gen, addresses)
    text = ["/* Copied by tools/extract_lifted.py from the generated recompilation. */",
            "#define RECOMP_GENERATED_CODE", '#include "recomp_types.h"', '#include "recomp_funcs.h"', ""]
    for address in addresses:
        text.extend(found[address])
        text.append("")
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(text))
    return 0


if __name__ == "__main__":
    sys.exit(main())
