#include "sprite_code.h"

#include <stdio.h>
#include <string.h>

/* The sprite blitter at 0x418750 builds its drawing routine at run time by
 * copying byte templates into memory and then calls it. Static recompilation
 * cannot run bytes that did not exist at lift time, so the templates are
 * replaced by a compact opcode set that this executor runs natively. */
enum {
    OP_LOAD_PIXEL32 = 0xA1,
    OP_LOAD_PIXEL8 = 0xA2,
    OP_LOOKUP = 0xA3,
    OP_COPY_AL_AH = 0xA4,
    OP_REPLICATE = 0xA5,
    OP_STORE8_32 = 0xA6,
    OP_STORE16_32 = 0xA7,
    OP_STORE32_32 = 0xA8,
    OP_STORE8_8 = 0xA9,
    OP_MASK = 0xAD,
    OP_RETURN = 0xAC,
};

typedef struct {
    uint32_t address;
    uint8_t original[14];
    uint8_t replacement[14];
    uint8_t length;
} template_patch;

static const template_patch k_patches[] = {
    {0x418500, {0x8A, 0x9E}, {OP_LOAD_PIXEL32, 0}, 2},
    {0x418508, {0x8A, 0x5E}, {OP_LOAD_PIXEL8, 0}, 2},
    {0x418514, {0x8A, 0x03}, {OP_LOOKUP, 0}, 2},
    {0x41851C, {0x88, 0xC4}, {OP_COPY_AL_AH, 0}, 2},
    {0x418524,
     {0x25, 0xFF, 0x00, 0x00, 0x00, 0x88, 0xC4, 0x89, 0xC2, 0xC1, 0xE0, 0x10, 0x09, 0xD0},
     {OP_REPLICATE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
     14},
    {0x418538, {0x88, 0x87}, {OP_STORE8_32, 0}, 2},
    {0x418540, {0x66, 0x89, 0x87, 0x00}, {OP_STORE16_32, 0, 0, 0}, 4},
    {0x418548, {0x89, 0x87}, {OP_STORE32_32, 0}, 2},
    {0x418550, {0x88, 0x47}, {OP_STORE8_8, 0}, 2},
    {0x418568, {0xC3}, {OP_RETURN}, 1},
    {0x4E48F0, {0x80, 0xE3}, {OP_MASK, 0}, 2},
};

enum { MAX_STEPS = 1 << 22 };

int sk_sprite_patch_image(uint8_t* image, uint32_t base, uint32_t size) {
    const size_t count = sizeof k_patches / sizeof k_patches[0];
    for (size_t i = 0; i < count; ++i) {
        const template_patch* p = &k_patches[i];
        if (p->address < base || p->address - base + p->length > size) return -1;
        if (memcmp(image + (p->address - base), p->original, p->length) != 0) return -1;
    }
    for (size_t i = 0; i < count; ++i) {
        const template_patch* p = &k_patches[i];
        memcpy(image + (p->address - base), p->replacement, p->length);
    }
    return 0;
}

static int is_opcode(uint8_t b) {
    return (b >= OP_LOAD_PIXEL32 && b <= OP_RETURN) || b == OP_MASK;
}

int sk_sprite_is_code(const uint8_t* guest, uint32_t guest_size, uint32_t va) {
    return va < guest_size && is_opcode(guest[va]);
}

static int in_range(uint32_t address, uint32_t width, uint32_t guest_size) {
    return address <= guest_size && width <= guest_size - address;
}

static sk_sprite_store_trace g_trace;

void sk_sprite_set_trace(sk_sprite_store_trace trace) { g_trace = trace; }

int sk_sprite_execute(uint8_t* guest, uint32_t guest_size, uint32_t pc, sk_sprite_regs* r,
                      uint32_t* fault_pc) {
    uint32_t last_source = 0;
    for (int step = 0; step < MAX_STEPS; ++step) {
        if (!in_range(pc, 7, guest_size)) {
            *fault_pc = pc;
            return SK_SPRITE_OUT_OF_RANGE;
        }
        const uint8_t* code = guest + pc;
        uint32_t source, dest;
        int32_t disp;
        switch (code[0]) {
        case OP_LOAD_PIXEL32:
            memcpy(&disp, code + 2, 4);
            source = r->esi + (uint32_t)disp;
            if (!in_range(source, 1, guest_size)) goto fault;
            r->ebx = (r->ebx & ~0xFFu) | guest[source];
            last_source = source;
            pc += 6;
            break;
        case OP_LOAD_PIXEL8:
            source = r->esi + (uint32_t)(int32_t)(int8_t)code[2];
            if (!in_range(source, 1, guest_size)) goto fault;
            r->ebx = (r->ebx & ~0xFFu) | guest[source];
            last_source = source;
            pc += 3;
            break;
        case OP_MASK:
            r->ebx = (r->ebx & ~0xFFu) | ((r->ebx & code[2]) & 0xFFu);
            pc += 3;
            break;
        case OP_LOOKUP:
            if (!in_range(r->ebx, 1, guest_size)) goto fault;
            r->eax = (r->eax & ~0xFFu) | guest[r->ebx];
            pc += 2;
            break;
        case OP_COPY_AL_AH:
            r->eax = (r->eax & ~0xFF00u) | ((r->eax & 0xFFu) << 8);
            pc += 2;
            break;
        case OP_REPLICATE:
            r->eax = (r->eax & 0xFFu) * 0x01010101u;
            r->edx = r->eax & 0xFFFFu;
            pc += 14;
            break;
        case OP_STORE8_32:
            memcpy(&disp, code + 2, 4);
            dest = r->edi + (uint32_t)disp;
            if (!in_range(dest, 1, guest_size)) goto fault;
            guest[dest] = (uint8_t)r->eax;
            if (g_trace) g_trace(last_source, (uint8_t)r->ebx, (uint8_t)r->eax, dest, 1);
            pc += 6;
            break;
        case OP_STORE16_32:
            memcpy(&disp, code + 3, 4);
            dest = r->edi + (uint32_t)disp;
            if (!in_range(dest, 2, guest_size)) goto fault;
            guest[dest] = (uint8_t)r->eax;
            guest[dest + 1] = (uint8_t)(r->eax >> 8);
            if (g_trace) g_trace(last_source, (uint8_t)r->ebx, (uint8_t)r->eax, dest, 2);
            pc += 7;
            break;
        case OP_STORE32_32:
            memcpy(&disp, code + 2, 4);
            dest = r->edi + (uint32_t)disp;
            if (!in_range(dest, 4, guest_size)) goto fault;
            memcpy(guest + dest, &r->eax, 4);
            if (g_trace) g_trace(last_source, (uint8_t)r->ebx, (uint8_t)r->eax, dest, 4);
            pc += 6;
            break;
        case OP_STORE8_8:
            dest = r->edi + (uint32_t)(int32_t)(int8_t)code[2];
            if (!in_range(dest, 1, guest_size)) goto fault;
            guest[dest] = (uint8_t)r->eax;
            if (g_trace) g_trace(last_source, (uint8_t)r->ebx, (uint8_t)r->eax, dest, 1);
            pc += 3;
            break;
        case OP_RETURN:
            return SK_SPRITE_OK;
        default:
            *fault_pc = pc;
            return SK_SPRITE_BAD_OPCODE;
        }
    }
    *fault_pc = pc;
    return SK_SPRITE_RUNAWAY;

fault:
    *fault_pc = pc;
    return SK_SPRITE_OUT_OF_RANGE;
}
