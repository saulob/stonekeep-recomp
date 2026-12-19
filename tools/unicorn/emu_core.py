"""A fail-closed harness for running isolated 32-bit x86 functions under Unicorn. Nothing here knows about a
particular game: the target supplies regions, authorised pages, stubs and stop addresses. Development tool only."""
import json
from dataclasses import dataclass, field

import capstone
import unicorn
from unicorn import x86_const as x86

PAGE = 0x1000
REGISTERS = ("eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp")
_REG_ID = {name: getattr(x86, "UC_X86_REG_" + name.upper()) for name in REGISTERS + ("eip", "eflags")}
_PERMS = {"r": unicorn.UC_PROT_READ, "w": unicorn.UC_PROT_WRITE, "x": unicorn.UC_PROT_EXEC}
COMPLETE = ("returned", "stopped")


class EmulationError(Exception):
    pass


class MemoryLimit(EmulationError):
    pass


@dataclass
class Limits:
    instructions: int = 5_000_000
    timeout_ms: int = 10_000
    mapped_bytes: int = 64 << 20
    log_records: int = 10_000
    blocks: int = 2_000_000
    written_bytes: int = 4 << 20

    def __post_init__(self):
        # Unicorn reads a zero instruction count or timeout as "no limit".
        for name, value in vars(self).items():
            if not isinstance(value, int) or value <= 0:
                raise EmulationError("limit %s must be a positive integer, not %r" % (name, value))


@dataclass
class Trace:
    calls: bool = True
    blocks: bool = False
    instructions: bool = False
    reads: tuple = ()
    writes: tuple = ()


@dataclass
class Region:
    name: str
    start: int
    size: int
    perms: str

    @property
    def end(self):
        return self.start + self.size


@dataclass
class Result:
    status: str = "returned"
    detail: str = ""
    entry: int = 0
    stop: int = 0
    block_instructions: int = 0
    executed_blocks: int = 0
    registers: dict = field(default_factory=dict)
    eflags: int = 0
    changes: dict = field(default_factory=dict)
    written: dict = field(default_factory=dict)
    calls: list = field(default_factory=list)
    blocks: list = field(default_factory=list)
    trace: list = field(default_factory=list)
    accesses: list = field(default_factory=list)
    stubs: list = field(default_factory=list)
    demand_pages: list = field(default_factory=list)
    truncated: bool = False

    @property
    def complete(self):
        return self.status in COMPLETE

    def to_dict(self):
        hexed = lambda value: "0x%08X" % value
        return {
            "status": self.status, "detail": self.detail, "complete": self.complete,
            "depends_on_stubs": bool(self.stubs), "entry": hexed(self.entry), "stop": hexed(self.stop),
            "block_instructions": self.block_instructions, "executed_blocks": self.executed_blocks,
            "registers": {k: hexed(v) for k, v in self.registers.items()}, "eflags": hexed(self.eflags),
            "changes": [{"address": hexed(a), "old": old.hex(), "new": new.hex()} for a, old, new in
                        runs(self.changes)],
            "written_bytes": len(self.written),
            "calls": [[hexed(a), hexed(b)] for a, b in self.calls],
            "blocks": [hexed(a) for a in self.blocks], "trace": self.trace,
            "accesses": [{"pc": hexed(pc), "kind": kind, "address": hexed(a), "size": n, "value": hexed(v)}
                         for pc, kind, a, n, v in self.accesses],
            "stubs": self.stubs, "demand_pages": [hexed(p) for p in sorted(self.demand_pages)],
            "truncated": self.truncated,
        }

    def to_json(self):
        return json.dumps(self.to_dict(), indent=1)


def runs(changes):
    """{address: (old, new)} bytes collapsed into contiguous (address, old, new) runs."""
    out = []
    for address in sorted(changes):
        old, new = changes[address]
        if out and out[-1][0] + len(out[-1][1]) == address:
            out[-1][1].append(old)
            out[-1][2].append(new)
        else:
            out.append((address, bytearray([old]), bytearray([new])))
    return [(a, bytes(o), bytes(n)) for a, o, n in out]


class Machine:
    RETURN = 0x0FFFF000
    GDT = 0x0FFFD000

    def __init__(self, limits=None):
        self.limits = limits or Limits()
        self.uc = unicorn.Uc(unicorn.UC_ARCH_X86, unicorn.UC_MODE_32)
        self.disassembler = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        self.regions, self.authorised, self.stubs = [], {}, {}
        self.interrupts = {}  # number: handler(machine), the host side of a software interrupt
        self.mapped = 0
        self._result = None
        self.map("return-trampoline", self.RETURN, PAGE, "rx", b"\xF4" * PAGE)

    def map(self, name, start, size, perms="rw", data=None):
        if start & (PAGE - 1) or size <= 0:
            raise EmulationError("region %s must start on a page and not be empty" % name)
        size = (size + PAGE - 1) & ~(PAGE - 1)
        if start + size > 0x100000000:
            raise EmulationError("region %s leaves the 32-bit address space" % name)
        for other in self.regions:
            if start < other.end and other.start < start + size:
                raise EmulationError("region %s overlaps %s" % (name, other.name))
        if self.mapped + size > self.limits.mapped_bytes:
            raise MemoryLimit("mapping %s would exceed the %d byte memory limit" % (name, self.limits.mapped_bytes))
        flags = 0
        for letter in perms:
            flags |= _PERMS[letter]
        self.uc.mem_map(start, size, flags)
        self.mapped += size
        region = Region(name, start, size, perms)
        self.regions.append(region)
        if data:
            self.uc.mem_write(start, bytes(data))
        return region

    def authorise(self, pages, name="captured", perms="rw"):
        """Pages that may be mapped when the code touches them: only memory somebody actually captured."""
        for address, data in pages.items():
            if address & (PAGE - 1) or len(data) != PAGE:
                raise EmulationError("authorised pages must be whole pages")
            self.authorised[address] = (name, perms, data)

    def flat_segments(self, selectors):
        """DOS extender code loads data selectors explicitly, so each one it may name needs a flat descriptor;
        any other selector faults. The first becomes ds, es and ss."""
        if not any(r.start == self.GDT for r in self.regions):
            self.map("gdt", self.GDT, PAGE, "rw")
        for selector in selectors:
            if selector & 7 or not 8 <= selector < PAGE:
                raise EmulationError("selector 0x%X is not a ring 0 GDT selector" % selector)
            self.uc.mem_write(self.GDT + selector, (0x00CF93000000FFFF).to_bytes(8, "little"))
        self.uc.reg_write(x86.UC_X86_REG_GDTR, (0, self.GDT, PAGE - 1, 0))
        for register in (x86.UC_X86_REG_SS, x86.UC_X86_REG_DS, x86.UC_X86_REG_ES):
            self.uc.reg_write(register, selectors[0])

    def undo(self, result):
        """Put back every byte a finished call wrote, so the next probe starts from the same state."""
        for address, (old, _) in result.written.items():
            self.uc.mem_write(address, bytes([old]))

    def region_of(self, address):
        return next((r for r in self.regions if r.start <= address < r.end), None)

    def _ensure(self, address, size):
        for page in range(address & ~(PAGE - 1), address + max(size, 1), PAGE):
            if self.region_of(page):
                continue
            if page not in self.authorised:
                raise EmulationError("address 0x%08X is not in any authorised region" % page)
            name, perms, data = self.authorised[page]
            self.map("%s:%08X" % (name, page), page, PAGE, perms, data)
            if self._result is not None:
                self._result.demand_pages.append(page)

    def read(self, address, size):
        self._ensure(address, size)
        return bytes(self.uc.mem_read(address, size))

    def write(self, address, data):
        self._ensure(address, len(data))
        if self._result is not None:
            self._record_write(address, bytes(data))
        self.uc.mem_write(address, bytes(data))

    def u16(self, address):
        return int.from_bytes(self.read(address, 2), "little")

    def u32(self, address):
        return int.from_bytes(self.read(address, 4), "little")

    def write16(self, address, value):
        self.write(address, (value & 0xFFFF).to_bytes(2, "little"))

    def write32(self, address, value):
        self.write(address, (value & 0xFFFFFFFF).to_bytes(4, "little"))

    def reg(self, name):
        return self.uc.reg_read(_REG_ID[name])

    def set_reg(self, name, value):
        self.uc.reg_write(_REG_ID[name], value & 0xFFFFFFFF)

    def stub(self, address, name, handler, why, pop=0):
        """Replace the function at `address`. `why` states the proof of its semantics and is exported with results;
        `handler(machine)` returns the new eax or None to leave it alone; `pop` is the callee-popped stack bytes."""
        if not why:
            raise EmulationError("a stub needs the evidence for its semantics")
        self.stubs[address] = (name, handler, why, pop)

    def instruction_at(self, address, size=16):
        data = self.read(address, min(size, self.region_of(address).end - address)) if self.region_of(address) else b""
        return next(self.disassembler.disasm(data, address), None)

    def _record_write(self, address, data):
        written = self._result.written
        before = None
        for i, value in enumerate(data):
            if address + i not in written:
                before = before if before is not None else bytes(self.uc.mem_read(address, len(data)))
                written[address + i] = (before[i], value)
            else:
                written[address + i] = (written[address + i][0], value)
        if len(written) > self.limits.written_bytes:
            self._finish("memory_limit", "over %d distinct bytes written" % self.limits.written_bytes)

    def _log(self, items, record):
        if len(items) < self.limits.log_records:
            items.append(record)
        else:
            self._result.truncated = True

    def _finish(self, status, detail=""):
        if not self._finished:
            self._finished = True
            self._result.status, self._result.detail = status, detail
        self.uc.emu_stop()

    def call(self, entry, registers=None, stack=(), stops=(), trace=None, eflags=0x202, stack_top=None):
        """Run from `entry` until it returns to the trampoline, reaches a stop address, or fails closed."""
        trace = trace or Trace()
        if stack_top is None:
            raise EmulationError("the target must name the stack top")
        result = self._result = Result(entry=entry)
        self._finished = False
        values = dict.fromkeys(REGISTERS, 0)
        values.update(registers or {})
        esp = values["esp"] = values["esp"] or stack_top
        for value in reversed(list(stack) or []):
            esp -= 4
            self.uc.mem_write(esp, (value & 0xFFFFFFFF).to_bytes(4, "little"))
        esp -= 4
        self.uc.mem_write(esp, self.RETURN.to_bytes(4, "little"))
        values["esp"] = esp
        for name, value in values.items():
            self.set_reg(name, value)
        self.set_reg("eflags", eflags)
        hooks = self._install(set(stops), trace)
        try:
            region = self.region_of(entry)
            if not region or "x" not in region.perms:
                self._finish("invalid_access", "entry 0x%08X is not executable" % entry)
            else:
                self.uc.emu_start(entry, self.RETURN, timeout=self.limits.timeout_ms * 1000,
                                  count=self.limits.instructions)
                if not self._finished:
                    if self.reg("eip") == self.RETURN:
                        self._finish("returned")
                    elif self.uc.query(unicorn.UC_QUERY_TIMEOUT):
                        self._finish("timeout", "over %d ms" % self.limits.timeout_ms)
                    elif result.block_instructions >= self.limits.instructions:
                        self._finish("instruction_limit", "over %d instructions" % self.limits.instructions)
                    else:
                        self._finish("unsupported_instruction", "emulation halted before 0x%08X" % self.reg("eip"))
        except unicorn.UcError as error:
            pc = self.reg("eip")
            if error.errno == unicorn.UC_ERR_INSN_INVALID:
                self._finish("unsupported_instruction", "at 0x%08X: %s" % (pc, self.read(pc, 8).hex(" ")
                                                                           if self.region_of(pc) else "unmapped"))
            else:
                self._finish("invalid_access", "%s at pc 0x%08X" % (error, pc))
        finally:
            for hook in hooks:
                self.uc.hook_del(hook)
        result.stop = self.reg("eip")
        result.registers = {name: self.reg(name) for name in REGISTERS}
        result.eflags = self.reg("eflags")
        result.changes = {a: v for a, v in result.written.items() if v[0] != v[1]}
        self._result = None
        return result

    def _install(self, stops, trace):
        uc, result = self.uc, self._result
        blocks = {}
        previous = [None]
        hooks = []

        def add(kind, callback, begin=1, end=0, aux=None):
            arguments = (kind, callback, None, begin, end) + (() if aux is None else (aux,))
            hooks.append(uc.hook_add(*arguments))

        def on_block(_, address, size, __):
            if result.executed_blocks >= self.limits.blocks:
                self._finish("block_limit", "over %d blocks" % self.limits.blocks)
                return
            result.executed_blocks += 1
            known = blocks.get((address, size))
            if known is None:
                listing = list(self.disassembler.disasm(bytes(uc.mem_read(address, size)), address))
                last = listing[-1] if listing else None
                known = blocks[(address, size)] = (len(listing), last is not None and last.mnemonic == "call",
                                                   address + size)
            result.block_instructions += known[0]
            if trace.calls and previous[0] and previous[0][1] and address != previous[0][2]:
                self._log(result.calls, (previous[0][2], address))
            if trace.blocks:
                self._log(result.blocks, address)
            previous[0] = known

        def on_write(_, __, address, size, value, ___):
            data = (value & ((1 << (size * 8)) - 1)).to_bytes(size, "little")
            self._record_write(address, data)
            if any(a < address + size and address < b for a, b in trace.writes):
                self._log(result.accesses, (self.reg("eip"), "write", address, size, int.from_bytes(data, "little")))

        def on_read(_, __, address, size, ___, ____):
            if any(a < address + size and address < b for a, b in trace.reads):
                value = int.from_bytes(bytes(uc.mem_read(address, size)), "little")
                self._log(result.accesses, (self.reg("eip"), "read", address, size, value))

        def on_invalid(_, access, address, size, value, __):
            unmapped = access in (unicorn.UC_MEM_READ_UNMAPPED, unicorn.UC_MEM_WRITE_UNMAPPED,
                                  unicorn.UC_MEM_FETCH_UNMAPPED)
            if unmapped:
                try:
                    self._ensure(address, size)
                    return True
                except MemoryLimit as error:
                    self._finish("memory_limit", str(error))
                    return False
                except EmulationError:
                    pass
            kind = {unicorn.UC_MEM_READ_UNMAPPED: "read of unmapped", unicorn.UC_MEM_WRITE_UNMAPPED: "write to unmapped",
                    unicorn.UC_MEM_FETCH_UNMAPPED: "fetch from unmapped", unicorn.UC_MEM_READ_PROT: "forbidden read of",
                    unicorn.UC_MEM_WRITE_PROT: "forbidden write to", unicorn.UC_MEM_FETCH_PROT: "forbidden fetch from"}
            self._finish("invalid_access", "%s 0x%08X (%d bytes) at pc 0x%08X"
                         % (kind.get(access, "access to"), address, size, self.reg("eip")))
            return False

        def on_interrupt(_, number, __):
            service = self.interrupts.get(number)
            if service:
                try:
                    service(self)
                except Exception as error:  # as a stub that cannot honour its contract
                    self._finish("stub_error", "interrupt 0x%02X: %s" % (number, error))
                return
            self._finish("unknown_external", "interrupt 0x%02X at 0x%08X" % (number, self.reg("eip")))

        def on_port(_, port, *__):
            self._finish("unknown_external", "port I/O 0x%04X at 0x%08X" % (port, self.reg("eip")))
            return 0

        def on_stop(_, address, __, ___):
            self._finish("stopped", "reached stop address 0x%08X" % address)

        def on_stub(_, address, __, ___):
            if self._finished:
                return
            name, handler, why, pop = self.stubs[address]
            self._log(result.stubs, {"address": "0x%08X" % address, "name": name, "evidence": why})
            try:
                value = handler(self)
                esp = self.reg("esp")
                target = self.u32(esp)
            except Exception as error:  # a stub that cannot honour its contract ends the run
                self._finish("stub_error", "%s: %s" % (name, error))
                return
            if value is not None:
                self.set_reg("eax", value)
            self.set_reg("esp", esp + 4 + pop)
            self.set_reg("eip", target)
            previous[0] = None

        add(unicorn.UC_HOOK_BLOCK, on_block)
        add(unicorn.UC_HOOK_MEM_WRITE, on_write)
        if trace.reads:
            add(unicorn.UC_HOOK_MEM_READ, on_read)
        add(unicorn.UC_HOOK_MEM_INVALID, on_invalid)
        add(unicorn.UC_HOOK_INTR, on_interrupt)
        add(unicorn.UC_HOOK_INSN, on_port, aux=x86.UC_X86_INS_IN)
        add(unicorn.UC_HOOK_INSN, on_port, aux=x86.UC_X86_INS_OUT)
        for address in stops:
            add(unicorn.UC_HOOK_CODE, on_stop, address, address)
        for address in self.stubs:
            add(unicorn.UC_HOOK_CODE, on_stub, address, address)
        if trace.instructions:
            def on_code(_, address, size, __):
                ins = next(self.disassembler.disasm(bytes(uc.mem_read(address, size)), address), None)
                self._log(result.trace, "%08X %s" % (address, "%s %s" % (ins.mnemonic, ins.op_str) if ins else "?"))
            add(unicorn.UC_HOOK_CODE, on_code)
        return hooks
