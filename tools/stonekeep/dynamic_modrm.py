"""Register moves whose ModRM byte the game's MVE decoder patches before it runs the code.

The block routines of the full-height (0x4AFF98..0x4B1544) and half-height (0x4B19C8..0x4B28CB)
decoders are templates of `mov al/ah, r8` and `mov ax, r16`; each stores the register it wants
into the ModRM byte of each one. A static
lift would freeze the register shipped in the file, so these moves read the byte from
memory when they execute.
"""

DYNAMIC_RANGES = ((0x4AFF98, 0x4B1545), (0x4B19C8, 0x4B28CC))

_R8 = ("LO8(eax)", "LO8(ecx)", "LO8(edx)", "LO8(ebx)", "HI8(eax)", "HI8(ecx)", "HI8(edx)", "HI8(ebx)")
_W8 = ("SET_LO8(eax, %s)", "SET_LO8(ecx, %s)", "SET_LO8(edx, %s)", "SET_LO8(ebx, %s)",
       "SET_HI8(eax, %s)", "SET_HI8(ecx, %s)", "SET_HI8(edx, %s)", "SET_HI8(ebx, %s)")
_R16 = ("LO16(eax)", "LO16(ecx)", "LO16(edx)", "LO16(ebx)", "LO16(esp)", "LO16(ebp)", "LO16(esi)", "LO16(edi)")
_W16 = ("SET_LO16(eax, %s)", "SET_LO16(ecx, %s)", "SET_LO16(edx, %s)", "SET_LO16(ebx, %s)",
        "SET_LO16(esp, %s)", "SET_LO16(ebp, %s)", "SET_LO16(esi, %s)", "SET_LO16(edi, %s)")


def _form(insn):
    if not any(start <= insn.address < end for start, end in DYNAMIC_RANGES):
        return None
    data = bytes(insn.bytes)
    if len(data) == 2 and data[0] == 0x8A and data[1] >> 6 == 3:
        return 1, _R8, _W8
    if len(data) == 3 and data[0] == 0x66 and data[1] == 0x8B and data[2] >> 6 == 3:
        return 2, _R16, _W16
    return None


def dynamic_modrm_lines(insn):
    form = _form(insn)
    if form is None:
        return None
    offset, readers, writers = form
    modrm = "MEM8(0x%08Xu)" % (insn.address + offset)
    lines = ["{ uint32_t _modrm = %s; uint32_t _v = 0;" % modrm, "  switch (_modrm & 7u) {"]
    lines += ["    case %d: _v = %s; break;" % (i, reader) for i, reader in enumerate(readers)]
    lines += ["  }", "  switch ((_modrm >> 3) & 7u) {"]
    lines += ["    case %d: %s; break;" % (i, writer % "_v") for i, writer in enumerate(writers)]
    lines += ["  } } /* 0x%08X: %s %s, ModRM patched at run time */" % (insn.address, insn.mnemonic, insn.op_str)]
    return lines
