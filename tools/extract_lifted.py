#!/usr/bin/env python3
"""Copy chosen functions, exactly as the lifter generated them, out of src/recomp/gen into one C file.

The melee flow test compiles those copies together with the real host overrides, so the test runs the code the game
runs. Nothing is lifted or changed here; a function that is not in the generated sources is an error.

    py -3 tools/extract_lifted.py --gen src/recomp/gen --out build/melee_lifted.c 415607 41554E 4156C2

--close adds every routine the copies reach through RECOMP_ICALL, RECOMP_ITAIL and the jump tables of computed jumps (read from
image_data.c), until nothing new is reachable, and fails on a computed jump it cannot read. --lookup NAME also writes
`recomp_func_t NAME(uint32_t va)`, the binary search over the copies that the game's dispatch table does over all routines.

--follow also adds every routine the copies call directly or take the address of; --tables E:23,F:167:46 follows the 23 entries of a table
of routine addresses and the ones in 167 records of 46 bytes. --stop A,B names routines the test supplies itself; --trap C,D names routines
the test must never reach, which become calls of `lifted_trap(address)`. --table NAME writes the copies as a dispatch table for dos32_run.
"""
import argparse
import glob
import os
import re
import struct
import sys

INDIRECT_LITERAL = re.compile(r"RECOMP_(?:ICALL|ITAIL)(?:_\w+)?\(0x([0-9A-F]{8})u\)")
COMPUTED_JUMP = "_itail_tgt = (uint32_t)("
JUMP_TABLE = re.compile(r"_itail_tgt = \(uint32_t\)\(MEM32\(CS_BASE \+ \(.*?\+ 0x([0-9A-F]+)\)\)\)")
DIRECT = re.compile(r"\bsub_([0-9A-F]{8})\b")
POINTER = re.compile(r"(?:= |, )0x([0-9A-F]{8})u\)?;")
DEFINITION = re.compile(r"^void sub_([0-9A-F]{8})(?:_lifted)?\(void\) \{$")
DISPATCH_ENTRY = re.compile(r"\{ 0x([0-9A-F]{8})u, sub_")

PROTOTYPE = re.compile(r"^void (\w+)\((?:void \(\*lifted\)\(void\)|void)\);$")


def function_span(lines, address):
    name = "sub_%08X" % address
    start = next((i for i, line in enumerate(lines) if line in ("void %s(void) {" % name, "void %s_lifted(void) {" % name)), None)
    return None if start is None else span_at(lines, start, address)


def span_at(lines, start, address):
    name = "sub_%08X" % address
    while start and PROTOTYPE.match(lines[start - 1]):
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


def all_functions(gen):
    found = {}
    for path in sorted(glob.glob(os.path.join(gen, "recomp_*.c"))):
        with open(path, encoding="utf-8", errors="replace") as handle:
            lines = handle.read().split("\n")
        for start, line in enumerate(lines):
            match = DEFINITION.match(line)
            if match:
                address = int(match.group(1), 16)
                found.setdefault(address, (lines, start))
    return found


def follow_calls(gen, roots, stops, tables=()):
    """The routines the roots reach by direct calls, literal jumps, readable jump tables and routine addresses they load or pass (callbacks),
    short of `stops`. A target that is no routine is left out."""
    functions, routines, picture = all_functions(gen), dispatch_addresses(gen), image(gen)
    found, pending = {}, list(roots)
    for table in tables:
        pending += table_of(*table, routines, picture)
    while pending:
        address = pending.pop()
        if address in found or address in stops:
            continue
        if address not in functions:
            raise SystemExit("not in the generated sources: 0x%x" % address)
        found[address] = span_at(*functions[address], address)
        text = "\n".join(found[address])
        pending += [target for target in (int(name, 16) for name in DIRECT.findall(text)) if target != address]
        literals = INDIRECT_LITERAL.findall(text) + POINTER.findall(text)
        pending += [target for target in (int(name, 16) for name in literals) if target in routines]
        for table in JUMP_TABLE.findall(text):
            pending += table_entries(int(table, 16), routines, picture)
    return found


def dispatch_addresses(gen):
    with open(os.path.join(gen, "recomp_dispatch.c"), encoding="utf-8") as handle:
        return {int(match, 16) for match in DISPATCH_ENTRY.findall(handle.read())}


def image(gen):
    with open(os.path.join(gen, "image_data.c"), encoding="utf-8") as handle:
        text = handle.read()
    base = int(re.search(r"recomp_image_base = 0x([0-9A-F]+)u", text).group(1), 16)
    start = text.index("recomp_image[] = {") + len("recomp_image[] = {")
    return base, bytes(int(value) for value in re.findall(r"\d+", text[start:text.index("}", start)]))


def table_entries(address, routines, picture):
    base, data = picture
    at, entries = address - base, []
    while at + 4 <= len(data) and struct.unpack_from("<I", data, at)[0] in routines:
        entries.append(struct.unpack_from("<I", data, at)[0])
        at += 4
    return entries


def table_of(address, count, stride, routines, picture):
    base, data = picture
    entries = [struct.unpack_from("<I", data, address - base + i * stride)[0] for i in range(count)]
    entries = [entry for entry in entries if entry]
    if not entries or not set(entries) <= routines:
        raise SystemExit("no table of %d routines at 0x%x" % (count, address))
    return entries


def indirect_targets(gen, address, span, routines, picture):
    text = "\n".join(span)
    targets = []
    for literal in INDIRECT_LITERAL.findall(text):
        target = int(literal, 16)
        if target not in routines:
            raise SystemExit("0x%08X jumps to 0x%08X, which is not a routine of the generated recompilation" % (address, target))
        targets.append(target)
    tables = JUMP_TABLE.findall(text)
    if text.count(COMPUTED_JUMP) != len(tables):
        raise SystemExit("0x%08X has a computed jump whose table cannot be read" % address)
    for table in tables:
        targets += table_entries(int(table, 16), routines, picture)
    return targets


def close_over_indirect_targets(gen, found):
    routines = dispatch_addresses(gen)
    picture = image(gen)
    pending = list(found)
    while pending:
        address = pending.pop()
        for target in indirect_targets(gen, address, found[address], routines, picture):
            if target not in found:
                found.update(extract(gen, [target]))
                pending.append(target)
    return found


def lookup_function(name, addresses):
    entries = "".join("    { 0x%08Xu, sub_%08X },\n" % (a, a) for a in sorted(addresses))
    return ["static const recomp_dispatch_entry_t %s_table[] = {" % name, entries.rstrip("\n"), "};", "",
            "recomp_func_t %s(uint32_t va) {" % name,
            "    uint32_t low = 0, high = sizeof %s_table / sizeof %s_table[0];" % (name, name),
            "    while (low < high) {", "        const uint32_t mid = (low + high) / 2;",
            "        if (%s_table[mid].address == va) return %s_table[mid].func;" % (name, name),
            "        if (%s_table[mid].address < va) low = mid + 1; else high = mid;" % name,
            "    }", "    return NULL;", "}", ""]


def dispatch_table(name, addresses):
    entries = ["    { 0x%08Xu, sub_%08X }," % (a, a) for a in sorted(addresses)]
    return ["const recomp_dispatch_entry_t %s[] = {" % name, *entries, "};",
            "const uint32_t %s_count = sizeof %s / sizeof %s[0];" % (name, name, name), ""]


def table_list(text):
    parts = [part.split(":") for part in text.split(",")]
    return [(int(part[0], 16), int(part[1]), int(part[2]) if len(part) > 2 else 4) for part in parts]


def address_list(text):
    return [int(part, 16) for part in text.split(",") if part]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--gen", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--close", action="store_true")
    parser.add_argument("--lookup")
    parser.add_argument("--follow", action="store_true")
    parser.add_argument("--tables", type=table_list, default=[])
    parser.add_argument("--stop", type=address_list, default=[])
    parser.add_argument("--trap", type=address_list, default=[])
    parser.add_argument("--table")
    parser.add_argument("addresses", nargs="+")
    args = parser.parse_args()
    addresses = [int(a, 16) for a in args.addresses]
    if args.follow:
        found = follow_calls(args.gen, addresses, set(args.stop) | set(args.trap), args.tables)
        addresses = sorted(found)
    else:
        found = extract(args.gen, addresses)
    if args.close:
        found = close_over_indirect_targets(args.gen, found)
        addresses += sorted(set(found) - set(addresses))
    text = ["/* Copied by tools/extract_lifted.py from the generated recompilation. */",
            "#define RECOMP_GENERATED_CODE", '#include "recomp_types.h"', '#include "recomp_funcs.h"', ""]
    for address in addresses:
        text.extend(found[address])
        text.append("")
    if args.trap:
        text.append("void lifted_trap(uint32_t address);")
        text.extend("void sub_%08X(void) { lifted_trap(0x%08Xu); }" % (a, a) for a in args.trap)
        text.append("")
    if args.table:
        text.extend(dispatch_table(args.table, set(found) | set(args.trap)))
    if args.lookup:
        text.extend(lookup_function(args.lookup, found))
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(text))
    return 0


if __name__ == "__main__":
    sys.exit(main())
