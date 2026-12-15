"""The original routines that load and show Stonekeep's text, run under Unicorn on the fingerprinted SK.EXE (never started):
the PATCH directory scan with the open routine that gives a loose PATCH file priority over the groups, the farewell text
(death and ending lines), and the two message boxes. tests/test_localization.py checks the localization against them;
src/runtime/exit_text.h states the layouts they prove."""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.dirname(HERE)]

import emu_core  # noqa: E402
import sk_emu  # noqa: E402

PATCH_SCAN, GROUP_OPEN, OPEN_WITH_RETRY, ENGINE_ALLOC = 0x41B5E0, 0x41BBF0, 0x41B1D0, 0x45EC22
FINDFIRST, FINDNEXT = 0x4A7332, 0x4A734F
PATCH_LIST_HEAD, PATCH_PREFIX = 0x623189, 0x623E04
PATCH_PREFIX_SOURCE = 0x4E0DB2
AFTER_PATCH_OPEN, GROUP_BRANCH = 0x41BD1D, 0x41BD69
FIND_SIZE, FIND_NAME = 0x1A, 0x1E
NODE_SIZE, NODE_NEXT = 0x0D, 0x11

FONT_LOADER, FONT_SIZE_CHECK, FONT_SIZE_LIMIT = 0x428394, 0x4283BF, 0x32C8

FAREWELL_COPY, FAREWELL_AFTER_COPY, ENDING_FLAG = 0x434815, 0x434823, 0x69CAF7
FAREWELL_FRAME, FAREWELL_SAVED = 0x1D4, 20
PUTS, RANDOM = 0x4ABAC2, 0x4A70B6
LINE_BYTES = 80
ENDING_LINES = (0x4E13D0, 0x4E1403, 0x4E1446, 0x4E1486, 0x4E14C4)
ENDING_MOVES = (0x43482C, 0x434836, 0x434840, 0x43484A, 0x434854)

MESSAGE_ERROR, MESSAGE_PROMPT = 0x41AF20, 0x41B000
MESSAGE_DISPLAY, AFTER_DISPLAY_ERROR, AFTER_DISPLAY_PROMPT = 0x45EC7A, 0x41AFA6, 0x41B086


def find_files(entries):
    """INT 21h 4Eh/4Fh stand-ins for the directory the host lists: entries are (name, size)."""
    state = {"next": 0}

    def put(machine, buffer, index):
        name, size = entries[index]
        machine.write32(buffer + FIND_SIZE, size)
        machine.write(buffer + FIND_NAME, name.encode("ascii") + b"\0")

    def first(machine):
        state["next"] = 0
        if not entries:
            return 2
        put(machine, machine.reg("ebx"), 0)
        state["next"] = 1
        return 0

    def following(machine):
        if state["next"] >= len(entries):
            return 18
        put(machine, machine.reg("eax"), state["next"])
        state["next"] += 1
        return 0

    return first, following


class PatchOpen:
    """The original PATCH scan and the original open routine, with the file layer below them stood in for."""

    def __init__(self, entries, exe=None, limits=None):
        self.target = sk_emu.Stonekeep(exe, None, limits)
        machine = self.target.machine
        first, following = find_files(entries)
        machine.stub(FINDFIRST, "findfirst", first, "0x4A7332 is INT 21h AH=4Eh: eax=pattern, ebx=find_t buffer, 0 = found")
        machine.stub(FINDNEXT, "findnext", following, "0x4A734F is INT 21h AH=4Fh: eax=find_t buffer, 0 = found")
        machine.stub(ENGINE_ALLOC, "engine_alloc", lambda m: self.target.allocate(m.reg("eax")),
                     "0x45EC22 returns a block of eax bytes from the CRT allocator")
        self.scan = self.target.call(PATCH_SCAN)
        self.prefix = self.target.string(PATCH_PREFIX_SOURCE)
        machine.write(PATCH_PREFIX, self.prefix.encode("ascii") + b"\0")

    def listed(self):
        machine, node, out = self.target.machine, self.target.machine.u32(PATCH_LIST_HEAD), []
        while node:
            out.append((self.target.string(node), machine.u32(node + NODE_SIZE)))
            node = machine.u32(node + NODE_NEXT)
        return out

    def open(self, name):
        """('patch', path) when the routine opens a loose PATCH file for the name, ('group', None) when it falls back to the
        group index."""
        machine = self.target.machine
        paths = []

        def opened(m):
            paths.append(self.target.string(m.reg("eax")))
            return 0x5AFE0001

        machine.stub(OPEN_WITH_RETRY, "open_with_retry", opened,
                     "0x41B1D0 opens the path in eax (retrying on failure) and returns the file")
        text = self.target.allocate(len(name) + 1)
        machine.write(text, name.encode("ascii") + b"\0")
        result = self.target.call(GROUP_OPEN, text, 0x4E0454, stops=(AFTER_PATCH_OPEN, GROUP_BRANCH))
        machine.undo(result)
        if result.status != "stopped":
            raise emu_core.EmulationError("the open routine ended with %s: %s" % (result.status, result.detail))
        if result.stop == AFTER_PATCH_OPEN:
            return "patch", paths[-1]
        return "group", None


def instruction(target, address):
    return target.machine.instruction_at(address)


def font_size_limit(target):
    """The size the font loader accepts: `cmp eax, imm32` at 0x4283BF."""
    ins = instruction(target, FONT_SIZE_CHECK)
    if ins is None or ins.mnemonic != "cmp" or not ins.op_str.startswith("eax, "):
        raise emu_core.EmulationError("0x4283BF is not the font size check")
    return int(ins.op_str.split(", ")[1], 16)


class Farewell:
    """The routine that ends the game: its five lines, from the copy at 0x434815 to the console writes."""

    def __init__(self, exe=None, limits=None):
        self.target = sk_emu.Stonekeep(exe, None, limits)

    def run(self, ending, rand=0, after_copy=None, after_move=None):
        """The (pointer, text bytes) of each console write, and the stack position the lines were copied to."""
        target = self.target
        machine = target.machine
        frame = target.stack_top - 0x400
        machine.write32(frame + FAREWELL_FRAME + FAREWELL_SAVED, machine.RETURN)
        machine.write(ENDING_FLAG, bytes([1 if ending else 0]))
        writes = []

        def puts(m):
            writes.append((m.reg("eax"), bytes(m.read(m.reg("eax"), 256)).split(b"\0")[0]))
            return 0

        machine.stub(PUTS, "puts", puts, "0x4ABAC2 writes the string in eax and a line break to the standard output")
        machine.stub(RANDOM, "rand", lambda m: rand, "0x4A70B6 is the CRT rand(); the lines are picked by its value mod 5")
        hooks = []
        if after_copy:
            hooks.append(machine.uc.hook_add(emu_core.unicorn.UC_HOOK_CODE, lambda *_: after_copy(machine, frame),
                                             None, FAREWELL_AFTER_COPY, FAREWELL_AFTER_COPY))
        if after_move:
            for index, address in enumerate(ENDING_MOVES):
                hooks.append(machine.uc.hook_add(
                    emu_core.unicorn.UC_HOOK_CODE, lambda *_, i=index: after_move(machine, frame, i), None,
                    address + 5, address + 5))
        try:
            result = target.call(FAREWELL_COPY, registers={"esp": frame + 4})
        finally:
            for hook in hooks:
                machine.uc.hook_del(hook)
        if result.status != "returned":
            raise emu_core.EmulationError("the farewell ended with %s: %s" % (result.status, result.detail))
        return writes, frame, result


class MessageBox:
    """0x41AF20 (fatal error) and 0x41B000 (retry prompt) up to the call that draws the text."""

    def __init__(self, exe=None, limits=None):
        self.target = sk_emu.Stonekeep(exe, None, limits)

    def show(self, prompt, format_bytes, *arguments):
        """The text handed to the drawing routine for a printf format and its arguments (ints, or bytes for a %s)."""
        target = self.target
        machine = target.machine
        shown = []

        def display(m):
            esp = m.reg("esp")
            data = bytes(m.read(m.u32(esp + 0x10), 512))
            # The box breaks its format at line feeds: the first control byte counts the NUL-terminated lines.
            shown.append(b"\n".join(data.split(b"\0")[:data[0]]))
            return 0

        machine.stub(MESSAGE_DISPLAY, "display", display,
                     "0x45EC7A draws the text: the last of its four stack arguments (popped by the callee) points to it", pop=0x10)
        fmt = target.allocate(len(format_bytes) + 1)
        machine.write(fmt, format_bytes + b"\0")
        values = []
        for argument in arguments:
            if isinstance(argument, bytes):
                where = target.allocate(len(argument) + 1)
                machine.write(where, argument + b"\0")
                values.append(where)
            else:
                values.append(argument)
        result_slot = target.allocate(4)
        stack = ([result_slot, fmt] if prompt else [fmt]) + values
        stop = AFTER_DISPLAY_PROMPT if prompt else AFTER_DISPLAY_ERROR
        result = target.call(MESSAGE_PROMPT if prompt else MESSAGE_ERROR, stack=stack, stops=(stop,))
        machine.undo(result)
        if result.status != "stopped" or not shown:
            raise emu_core.EmulationError("the message box ended with %s: %s" % (result.status, result.detail))
        return shown[-1]


def u32(data, offset=0):
    return struct.unpack_from("<I", data, offset)[0]
