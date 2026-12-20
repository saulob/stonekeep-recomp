#!/usr/bin/env python3
"""Generate the Stonekeep recompilation from the user's own SK.EXE.

The output is derived from a proprietary binary and is gitignored. Run this
before configuring the game target:

    py -3 tools/run_lift.py --exe "C:\\GOG Games\\Stonekeep\\SK.EXE"
"""
import argparse
import bisect
import hashlib
import json
import os
import re
import subprocess
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_ROOT = os.path.dirname(_HERE)
_PC = os.path.join(_ROOT, "third_party", "pcrecomp")
sys.path.insert(0, os.path.join(_PC, "tools", "lift"))
sys.path.insert(0, os.path.join(_PC, "tools", "le"))

from capstone import Cs, CS_ARCH_X86, CS_MODE_32  # noqa: E402
from generate import LinearInstruction, linear_disassemble_function, lift_function_linear, write_chunk  # noqa: E402
from le_parse import LEImage, code_pointers, to_pe  # noqa: E402
from lift32 import Lifter  # noqa: E402
from stonekeep.dynamic_modrm import dynamic_modrm_lines  # noqa: E402

class StonekeepLifter(Lifter):
    def _lift_instruction(self, insn):
        lines = dynamic_modrm_lines(insn)
        return lines if lines is not None else super()._lift_instruction(insn)


LOAD_BASE = 0x400000
KNOWN_SHA256 = "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2"
LINEAR_ENTRIES = {0x4BEEE6: 0x4BEEFC}
OVERRIDES = {
    0x431ED1: "hmi_midi_init",
    0x4B88D8: "hmi_midi_driver",
    0x4B8B7F: "hmi_midi_driver",
    0x4AAC2F: "sos_digi_init_driver",
    0x4AB4EF: "sos_digi_uninit_driver",
    0x4AB9A9: "sos_digi_caps",
    0x4AA58A: "sos_digi_master_volume",
    0x4AC7E0: "sos_digi_bytes_played",
    0x4A8B72: "sos_digi_start",
    0x432550: "sos_digi_position",
    0x430E39: "sos_speech_step",
    0x43129A: "sos_speech_session",
    0x430F7A: "sos_speech_tick",
    0x45D0DE: "sk_menu_session",
    0x408219: "sk_menu_slot_click",
    0x408CEE: "sk_menu_save_slot",
    0x4108C0: "gfx_caption_page",
    0x4106F0: "gfx_caption_glyph",
    0x4B5901: "sos_midi_init_song",
    0x4B6126: "sos_midi_start_song",
    0x4B61B5: "sos_midi_stop_song",
    0x4B60DC: "sos_midi_uninit_song",
    0x4B5897: "sos_midi_song_done",
    0x418EA0: "gfx_blit_prepare",
    0x418750: "gfx_blit_build",
    0x419DB0: "gfx_draw_sprite",
    0x4005E0: "gfx_present_screen",
    0x400610: "gfx_present_screen",
    0x400660: "gfx_present_screen",
    0x4367A0: "sk_apply_damage",
    0x415607: "sk_party_melee",
    0x464FB0: "sk_projectile_hit",
    0x495DC0: "sk_effect_impact",
    0x4359B0: "sk_monster_damage",
    0x41554E: "sk_melee_components",
    0x4156C2: "sk_monster_strike",
    0x4B6FF1: "sos_midi_set_song_volume",
    0x422D69: "sk_option_adjusted",
    0x422D9F: "sk_option_adjusted",
    0x422E2F: "sk_option_adjusted",
    0x41AF20: "sk_message_error",
    0x41B000: "sk_message_prompt",
    0x4AEFC0: "sk_movie_run",
    0x4039CB: "sk_noclip_viewed",
    0x403646: "sk_noclip_arrived",
    0x4380E3: "sk_inventory_screen",
    0x43F862: "sk_inventory_lesson",
    0x40601E: "sk_journal_screen",
}
# A host function run right after the call instruction at the address returns, with the guest registers it left: the
# door routine's authorisation answer (Unlock All Doors), the movie player's step that presented a frame (the subtitle
# clock, src/runtime/movie_clock.h), and No Clip's two tests of the party's steps: the wall byte of the cell the forward
# and the backward step leave, the answer of the object check of each side, and the forward key just before it opens the
# door ahead (src/runtime/noclip.h), and the inventory screen's read of the mouse buttons (src/runtime/inventory_hook.h).
CALL_HOOKS = {
    0x408C1F: "sk_menu_rows_drawn",
    0x409FFF: "sk_menu_save_result",
    0x41CEC2: "sk_door_authorize",
    0x4AEFEA: "sk_movie_frame",
    0x472714: "sk_noclip_wall_ahead",
    0x472A3A: "sk_noclip_wall_behind",
    0x472C9A: "sk_noclip_objects_ahead",
    0x472E27: "sk_noclip_objects_behind",
    0x421770: "sk_noclip_door_gate",
    0x438356: "sk_inventory_loop",
}
# A host function run right after the instruction at the address, with the guest registers it left: the five lines of the
# farewell text (src/runtime/exit_text.h).
INSTRUCTION_HOOKS = {
    0x434821: "sk_exit_text_death",
    0x43482C: "sk_exit_text_ending",
    0x434836: "sk_exit_text_ending",
    0x434840: "sk_exit_text_ending",
    0x43484A: "sk_exit_text_ending",
    0x434854: "sk_exit_text_ending",
}


def apply_override(body, addr, name):
    host = OVERRIDES.get(addr)
    if not host or not body.startswith("void %s(void) {" % name):
        return body
    body = body.replace("void %s(void) {" % name, "void %s_lifted(void) {" % name, 1)
    return "void %s(void (*lifted)(void));\n" % host + body + "\nvoid %s(void) { %s(%s_lifted); }\n" % (
        name, host, name)


def apply_call_hooks(body, applied):
    """Run each CALL_HOOKS host right after its call returned, before the instruction that reads the result."""
    for addr, host in CALL_HOOKS.items():
        marker = "/* 0x%08X: call " % addr
        at = body.find(marker)
        if at < 0:
            continue
        flags = body.find("RECOMP_FLAGS_IN();", at)
        end = body.find("\n", flags)
        if flags < 0 or end < 0 or body.find("\nL_", at, end) >= 0:
            raise RuntimeError("call hook 0x%08X: no call result to hook" % addr)
        body = ("void %s(void);\n" % host + body[:end + 1] +
                "    RECOMP_REGS_OUT(); %s(); RECOMP_REGS_IN();\n" % host + body[end + 1:])
        applied.add(addr)
    return body


def apply_instruction_hooks(body, applied):
    """Run each INSTRUCTION_HOOKS host after the lifted lines of its instruction."""
    for addr, host in INSTRUCTION_HOOKS.items():
        marker = "/* 0x%08X: " % addr
        at = body.find(marker)
        if at < 0:
            continue
        end = body.find("\n", at)
        if end < 0 or body.find(marker, end) >= 0:
            raise RuntimeError("instruction hook 0x%08X: the instruction is lifted over more than one line" % addr)
        body = ("void %s(void);\n" % host + body[:end + 1] +
                "    RECOMP_REGS_OUT(); %s(); RECOMP_REGS_IN();\n" % host + body[end + 1:])
        applied.add(addr)
    return body


def head_disassemble_function(md, code, cs, start, end, heads):
    lo, hi = bisect.bisect_left(heads, start), bisect.bisect_left(heads, end)
    insns, leaders = [], {start}
    for h in heads[lo:hi]:
        i = next(md.disasm(code[h - cs:h - cs + 16], h, count=1), None)
        if i is None:
            continue
        li = LinearInstruction(i)
        if insns and insns[-1].end_address != h:
            leaders.add(h)
        insns.append(li)
        if li.is_cond_jump or li.is_uncond_jump:
            target = li.get_branch_target()
            if target and start <= target < end:
                leaders.add(target)
            leaders.add(li.end_address)
    return insns, leaders


TERMINATORS = {"ret", "retn", "retf", "jmp", "ljmp", "iret", "iretd"}


def linear_reaches(md, code, cs, start, target, limit=250000):
    """True when decoding from `start` runs into `target`.

    The target is inside the same instruction stream if an instruction ends
    exactly on it (the next instruction) or straddles it.  A terminator before
    the target means the stream cannot fall through, so it is a real entry.
    """
    if target <= start:
        return False
    off = start
    for _ in range(limit):
        if off >= target:
            return False
        ins = next(md.disasm(code[off - cs:off - cs + 16], off, count=1), None)
        if ins is None:
            return False
        end = off + ins.size
        if end > target:
            return True
        if end == target:
            return ins.mnemonic not in TERMINATORS
        if ins.mnemonic in TERMINATORS:
            return False
        off = end
    return False


def sanitize_function_ranges(md, code, cs, ce, catalog, seeds, entry):
    """Merge catalog entries that are labels inside another body.

    The disassembler marks most interior labels ``entry_kind == "alias"``,
    but a few pointer-shaped constants are still called ``start``.  Lifting
    one of those as a function of its own emits a tail call into the middle of
    the real function; the target then pops a frame the caller never pushed
    and the guest stack leaks on every call.  Stonekeep's HMI entity update
    (0x466D10) went through a 0x400020 slice and leaked 28 bytes per entity,
    which corrupted the menu draw (null sprite descriptor at 0x675F08).

    Returns ``(spans, known, merged)``: the extent to lift for every address
    (so dispatch still covers all entries) and the addresses that are real
    function entries, used to decide where a tail call is due.

    The extent cannot be the catalog's ``end``: it is clamped to the next
    entry, and in a switch dispatcher the "next entry" is an arm of the same
    body.  Stonekeep's 0x471040 jump table reaches 0x4711E0, 0x47124E and
    0x471394, but the catalog ended it at 0x47108A, so those arms became
    unresolved tail calls that left ``ebp`` zero for the caller (the menu
    then dereferenced a null sprite descriptor).  Use the function's own CFG
    blocks for the extent, and only stop at a protected start (seed, entry,
    direct call target) that the body does not already contain.
    """
    entries = [f for f in catalog["functions"] if cs <= f["address"] < ce]
    referenced = set()
    for function in entries:
        referenced.update(function.get("calls_to") or ())
    protected = set(seeds) | {entry} | referenced
    protected_starts = sorted(a for a in protected if cs <= a < ce)

    raw = []
    for function in entries:
        address = function["address"]
        blocks = sorted((b["start"], b["end"]) for b in function.get("blocks") or ())
        end = max([function["end"]] + [b_end for _, b_end in blocks])
        for limit in protected_starts[bisect.bisect_right(protected_starts, address):]:
            if not any(b_start <= limit < b_end for b_start, b_end in blocks):
                end = min(end, limit)
                break
        raw.append((address, min(end, ce)))
    raw.sort()

    spans = {address: end for address, end in raw}
    kept = []
    known = set()
    merged = 0
    for address, end in raw:
        if kept and address != entry:
            prev_address, prev_end = kept[-1]
            if address < prev_end or linear_reaches(md, code, cs, prev_address, address):
                if end > prev_end:
                    kept[-1] = (prev_address, end)
                merged += 1
                continue
        kept.append((address, end))
        known.add(address)
    for address, end in kept:
        spans[address] = max(spans[address], end)
    return spans, known, merged


def patch_sites_from_catalog(catalog, cs, ce):
    sites = set()
    for function in catalog["functions"]:
        for block in function["blocks"]:
            for ins in block["instructions"]:
                m = re.match(r"(?:dword|word|byte) ptr \[(0x[0-9A-Fa-f]+)\],", ins["op_str"])
                if m:
                    target = int(m.group(1), 16)
                    if cs <= target < ce:
                        sites.add(target)
    return sites


def write_image(path, image, base, entry, stack):
    with open(path, "w", newline="\n", encoding="utf-8") as f:
        f.write("#include <stdint.h>\n")
        f.write("const uint32_t recomp_image_base = 0x%08Xu;\n" % base)
        f.write("const uint32_t recomp_image_size = %du;\n" % len(image))
        f.write("const uint32_t recomp_image_stack = 0x%08Xu;\n" % stack)
        f.write("const uint8_t recomp_image[] = {\n")
        for i in range(0, len(image), 32):
            f.write(",".join(str(b) for b in image[i:i + 32]) + ",\n")
        f.write("};\n")


def main():
    ap = argparse.ArgumentParser(description="Lift Stonekeep's SK.EXE into C for the native runtime.")
    ap.add_argument("--exe", required=True, help="the original SK.EXE")
    ap.add_argument("--out", default=os.path.join(_ROOT, "src", "recomp", "gen"))
    ap.add_argument("--analysis", default=os.path.join(_ROOT, "build", "analysis"))
    ap.add_argument("--catalog", default="")
    ap.add_argument("--force", action="store_true", help="re-run disasm32 even when a catalog exists")
    ap.add_argument("--split", type=int, default=400)
    args = ap.parse_args()

    data = open(args.exe, "rb").read()
    digest = hashlib.sha256(data).hexdigest()
    if digest != KNOWN_SHA256:
        sys.exit("run_lift: unsupported SK.EXE (SHA-256 %s)\nKnown: GOG.com English build 58502334408914892" % digest)

    le = LEImage(data)
    image, lo, objects, relocations = le.build(LOAD_BASE)
    entry, stack = le.entry(objects), le.stack(objects)
    code_object = next(o for o in objects if o["flags"] & 0x4)
    cs, ce = code_object["addr"], code_object["addr"] + code_object["vsize"]
    code = bytes(image[cs - lo:ce - lo])
    seeds = code_pointers(objects, relocations, image, lo)
    print("[*] LE: %d objects, %d fixups, code 0x%08X-0x%08X, entry 0x%08X"
          % (len(objects), len(relocations), cs, ce, entry))

    os.makedirs(args.analysis, exist_ok=True)
    catalog_path = args.catalog or os.path.join(args.analysis, "sk_funcs.json")
    if args.force or not os.path.exists(catalog_path):
        work = args.analysis
        pe_path = os.path.join(work, "sk_pe.exe")
        seeds_path = os.path.join(work, "sk_seeds.json")
        open(pe_path, "wb").write(to_pe(image, lo, objects, relocations, entry))
        json.dump(["0x%x" % s for s in seeds], open(seeds_path, "w"))
        print("[*] disasm32: building the function catalog (this takes a few minutes)")
        subprocess.run([sys.executable, os.path.join(_PC, "tools", "disasm", "disasm32.py"), pe_path,
                        "--full", "--seed-functions", seeds_path, "--output", catalog_path], check=True)

    catalog = json.load(open(catalog_path, encoding="utf-8"))
    heads = sorted({i["address"] for f in catalog["functions"] for b in f["blocks"] for i in b["instructions"]})
    patch_sites = patch_sites_from_catalog(catalog, cs, ce)
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True
    spans, known, merged = sanitize_function_ranges(md, code, cs, ce, catalog, seeds, entry)
    for address, owner in LINEAR_ENTRIES.items():
        spans[address] = spans[owner]
        known.add(address)
    functions = sorted(spans.items())
    del catalog
    print("[*] catalog: %d functions, %d instruction heads, %d patch sites"
          % (len(functions), len(heads), len(patch_sites)))
    print("[*] catalog: %d entries are labels inside another body and are not lifted as functions"
          % merged)

    call_pop = {address for address in known if 0x58 <= code[address - cs] <= 0x5F}
    lifter = StonekeepLifter(lifted=known, dos=True, call_pop=call_pop, patch_sites=patch_sites)

    os.makedirs(args.out, exist_ok=True)
    for name in os.listdir(args.out):
        if name.startswith("recomp_") and name.endswith(".c"):
            os.remove(os.path.join(args.out, name))

    entries, chunk, file_index, errors = [], [], 0, 0
    hooked = set()
    started = time.time()
    for address, end in functions:
        name = "sub_%08X" % address
        try:
            if address in LINEAR_ENTRIES:
                insns, leaders = [], set()
            else:
                insns, leaders = head_disassemble_function(md, code, cs, address, end, heads)
            if not insns:
                insns, leaders = linear_disassemble_function(md, code, cs, address, end)
            if not insns:
                raise RuntimeError("no instructions")
            body = lift_function_linear(lifter, name, insns, leaders, address)
            chunk.append((apply_instruction_hooks(apply_call_hooks(apply_override(body, address, name), hooked), hooked),
                          address, name))
        except Exception as exc:  # noqa: BLE001
            errors += 1
            body = ('void %s(void) { fprintf(stderr, "stonekeep: unlifted function 0x%08X: %s\\n"); abort(); }\n'
                    % (name, address, str(exc).replace('"', "'")))
            chunk.append((body, address, name))
        entries.append((address, name))
        if len(chunk) >= args.split:
            write_chunk(args.out, file_index, chunk)
            file_index += 1
            chunk = []
    if chunk:
        write_chunk(args.out, file_index, chunk)
        file_index += 1

    with open(os.path.join(args.out, "recomp_funcs.h"), "w", newline="\n", encoding="utf-8") as f:
        f.write("#pragma once\n#include <stdint.h>\n\n")
        for address, name in entries:
            f.write("void %s(void);  /* 0x%08X */\n" % (name, address))

    with open(os.path.join(args.out, "recomp_dispatch.c"), "w", newline="\n", encoding="utf-8") as f:
        f.write('#include "recomp_types.h"\n#include "recomp_funcs.h"\n\n')
        f.write("const recomp_dispatch_entry_t recomp_dispatch_table[] = {\n")
        for address, name in sorted(entries):
            f.write("    { 0x%08Xu, %s },\n" % (address, name))
        f.write("};\nconst uint32_t recomp_dispatch_count = %d;\n" % len(entries))
        f.write("const uint32_t recomp_entry_va = 0x%08Xu;\n" % entry)

    write_image(os.path.join(args.out, "image_data.c"), image, lo, entry, stack)
    stats = {
        "executable_sha256": digest,
        "functions": len(entries),
        "errors": errors,
        "files": file_index,
        "patch_sites": sorted(patch_sites),
        "entry": entry,
        "image_base": lo,
        "image_size": len(image),
        "seconds": round(time.time() - started, 1),
    }
    json.dump(stats, open(os.path.join(args.analysis, "lift_stats.json"), "w"), indent=1)
    print("[*] wrote %d functions in %d files, %d errors, %.1fs"
          % (len(entries), file_index, errors, time.time() - started))
    if errors:
        sys.exit("run_lift: %d functions could not be lifted; refusing to produce a silent build" % errors)
    missing = sorted((set(CALL_HOOKS) | set(INSTRUCTION_HOOKS)) - hooked)
    if missing:
        sys.exit("run_lift: hooks not applied at %s" % ", ".join("0x%08X" % a for a in missing))


if __name__ == "__main__":
    main()
