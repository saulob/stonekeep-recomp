/* A partial load into the register that also addresses it, the shape the lifter emits for `mov ax, [eax]`: clang's
 * x86 byte/word fix-up pass turns it into movzx and drops the upper bits unless the build disables that pass. */
#include <stdint.h>
#include <stdio.h>

static uint8_t memory[0x40000];
static uintptr_t memory_base;
uint32_t g_register;

#define AT(type, address) (*(volatile type *)(memory_base + (uint32_t)(address)))
#define SET_LO8(r, v) ((r) = ((r) & 0xFFFFFF00u) | (uint32_t)(uint8_t)(v))
#define SET_HI8(r, v) ((r) = ((r) & 0xFFFF00FFu) | ((uint32_t)(uint8_t)(v) << 8))
#define SET_LO16(r, v) ((r) = ((r) & 0xFFFF0000u) | (uint32_t)(uint16_t)(v))

__attribute__((noinline)) static uint32_t load_word(uint32_t slot) {
    g_register = AT(uint32_t, slot);
    AT(uint32_t, slot) = AT(uint32_t, slot) + 2;
    SET_LO16(g_register, AT(uint16_t, g_register));
    return g_register;
}

__attribute__((noinline)) static uint32_t load_low_byte(uint32_t slot) {
    g_register = AT(uint32_t, slot);
    SET_LO8(g_register, AT(uint8_t, g_register));
    return g_register;
}

__attribute__((noinline)) static uint32_t load_high_byte(uint32_t slot) {
    g_register = AT(uint32_t, slot);
    SET_HI8(g_register, AT(uint8_t, g_register));
    return g_register;
}

int main(void) {
    static const struct {
        const char *name;
        uint32_t (*load)(uint32_t);
        uint32_t expected;
    } cases[] = {{"mov ax, [eax]", load_word, 0x00032211u},
                 {"mov al, [eax]", load_low_byte, 0x00030011u},
                 {"mov ah, [eax]", load_high_byte, 0x00031100u}};
    int failures = 0;
    memory_base = (uintptr_t)memory;
    AT(uint16_t, 0x30000) = 0x2211;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        AT(uint32_t, 16) = 0x00030000u;
        uint32_t got = cases[i].load(16);
        if (got != cases[i].expected) {
            printf("FAIL %s: 0x%08X, expected 0x%08X\n", cases[i].name, got, cases[i].expected);
            failures++;
        }
    }
    printf("codegen_tests: %zu cases, %d failures\n", sizeof(cases) / sizeof(cases[0]), failures);
    return failures ? 1 : 0;
}
