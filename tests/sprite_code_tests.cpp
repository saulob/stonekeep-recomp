#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include "runtime/sprite_code.h"
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

constexpr uint32_t kBase = 0x400000;
constexpr uint32_t kSize = 0x2000000;

struct Original {
    uint32_t address;
    std::vector<uint8_t> bytes;
};

const Original kOriginals[] = {
    {0x418500, {0x8A, 0x9E}},
    {0x418508, {0x8A, 0x5E}},
    {0x418514, {0x8A, 0x03}},
    {0x41851C, {0x88, 0xC4}},
    {0x418524, {0x25, 0xFF, 0x00, 0x00, 0x00, 0x88, 0xC4, 0x89, 0xC2, 0xC1, 0xE0, 0x10, 0x09, 0xD0}},
    {0x418538, {0x88, 0x87}},
    {0x418540, {0x66, 0x89, 0x87, 0x00}},
    {0x418548, {0x89, 0x87}},
    {0x418550, {0x88, 0x47}},
    {0x418568, {0xC3}},
    {0x4E48F0, {0x80, 0xE3}},
};

std::vector<uint8_t> OriginalImage() {
    std::vector<uint8_t> image(kSize - kBase, 0);
    for (const Original& o : kOriginals) std::memcpy(&image[o.address - kBase], o.bytes.data(), o.bytes.size());
    return image;
}

void TestPatchReplacesTemplates() {
    std::vector<uint8_t> image = OriginalImage();
    Check(sk_sprite_patch_image(image.data(), kBase, kSize - kBase) == 0, "patch accepts the expected image");
    Check(image[0x418568 - kBase] == 0xAC, "return template becomes the return opcode");
    Check(image[0x418500 - kBase] == 0xA1, "pixel load template is replaced");
    Check(image[0x4E48F0 - kBase] == 0xAD, "mask template is replaced");
}

void TestPatchRejectsOtherImages() {
    std::vector<uint8_t> image = OriginalImage();
    image[0x418514 - kBase] ^= 0xFF;
    std::vector<uint8_t> copy = image;
    Check(sk_sprite_patch_image(image.data(), kBase, kSize - kBase) != 0, "patch refuses a different image");
    Check(image == copy, "a refused patch leaves the image untouched");
}

struct Machine {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x10000, 0);
    sk_sprite_regs regs{};
    uint32_t fault = 0;

    int Run(const std::vector<uint8_t>& program, uint32_t at = 0x100) {
        std::memcpy(&memory[at], program.data(), program.size());
        return sk_sprite_execute(memory.data(), static_cast<uint32_t>(memory.size()), at, &regs, &fault);
    }
};

void TestLookupAndStore() {
    Machine m;
    m.memory[0x2000 + 5] = 7;
    m.memory[0x3000 + 7] = 0x5A;
    m.regs.esi = 0x2000;
    m.regs.ebx = 0x3000;
    m.regs.edi = 0x4000;
    int status = m.Run({0xA2, 0, 5,
                        0xA3, 0,
                        0xA9, 0, 3,
                        0xAC});
    Check(status == SK_SPRITE_OK, "lookup program returns");
    Check(m.memory[0x4003] == 0x5A, "pixel goes through the lookup table into the destination");
    Check((m.regs.ebx & 0xFF) == 7, "the pixel index stays in bl");
}

void TestReplicateStores32() {
    Machine m;
    m.regs.eax = 0x12345678;
    m.regs.edi = 0x4000;
    int status = m.Run({0xA5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                        0xA8, 0, 0x10, 0, 0, 0,
                        0xAC});
    Check(status == SK_SPRITE_OK, "replicate program returns");
    uint32_t stored;
    std::memcpy(&stored, &m.memory[0x4010], 4);
    Check(stored == 0x78787878, "replicate spreads al over eax");
}

void TestStore16WithNegativeDisplacement() {
    Machine m;
    m.regs.eax = 0xABCD;
    m.regs.edi = 0x4000;
    int status = m.Run({0xA7, 0, 0, 0xFE, 0xFF, 0xFF, 0xFF, 0xAC});
    Check(status == SK_SPRITE_OK, "16-bit store returns");
    Check(m.memory[0x3FFE] == 0xCD && m.memory[0x3FFF] == 0xAB, "16-bit store honours a negative displacement");
}

void TestMaskKeepsHighBytes() {
    Machine m;
    m.regs.ebx = 0x00123456;
    int status = m.Run({0xAD, 0, 0x0F, 0xAC});
    Check(status == SK_SPRITE_OK, "mask returns");
    Check(m.regs.ebx == 0x00123406, "mask only touches bl");
}

struct StoreEvent {
    uint32_t source;
    uint8_t pixel;
    uint8_t stored;
    uint32_t dest;
    int count;
};

std::vector<StoreEvent> g_events;

void RecordStore(uint32_t source, uint8_t pixel, uint8_t stored, uint32_t dest, int count) {
    g_events.push_back({source, pixel, stored, dest, count});
}

void TestStoreTrace() {
    Machine m;
    m.memory[0x2000 + 5] = 7;
    m.memory[0x3000 + 7] = 0x5A;
    m.regs.esi = 0x2000;
    m.regs.ebx = 0x3000;
    m.regs.edi = 0x4000;
    g_events.clear();
    sk_sprite_set_trace(RecordStore);
    int status = m.Run({0xA2, 0, 5, 0xA3, 0, 0xA9, 0, 3, 0xAC});
    sk_sprite_set_trace(nullptr);
    Check(status == SK_SPRITE_OK, "traced program returns");
    Check(g_events.size() == 1, "one store is reported");
    if (g_events.size() == 1) {
        Check(g_events[0].source == 0x2005, "the trace names the source address of the pixel");
        Check(g_events[0].pixel == 7 && g_events[0].stored == 0x5A, "the trace carries the pixel and the stored value");
        Check(g_events[0].dest == 0x4003 && g_events[0].count == 1, "the trace carries the destination and width");
    }
    g_events.clear();
    Machine quiet;
    quiet.Run({0xA9, 0, 3, 0xAC});
    Check(g_events.empty(), "no trace is reported once it is cleared");
}

void TestFaults() {
    Machine m;
    Check(m.Run({0x90}) == SK_SPRITE_BAD_OPCODE, "an unknown opcode is reported");
    Check(m.fault == 0x100, "the fault address is the opcode address");

    Machine far;
    far.regs.edi = 0x20000;
    Check(far.Run({0xA6, 0, 0x40, 0, 0, 0, 0xAC}) == SK_SPRITE_OUT_OF_RANGE, "stores outside the guest are refused");

    Machine loop;
    std::memset(&loop.memory[0x100], 0xA4, 0x1000);
    for (size_t i = 0; i < 0x1000; i += 2) loop.memory[0x100 + i + 1] = 0;
    loop.memory[0x1100] = 0xAC;
    Check(loop.Run({}) == SK_SPRITE_OK, "a long straight run still returns");
}

void TestCodeDetection() {
    std::vector<uint8_t> memory(16, 0);
    memory[0] = 0xA6;
    memory[1] = 0x8B;
    Check(sk_sprite_is_code(memory.data(), 16, 0), "sprite opcodes are code");
    Check(!sk_sprite_is_code(memory.data(), 16, 1), "other bytes are not code");
    Check(!sk_sprite_is_code(memory.data(), 16, 64), "addresses outside the guest are not code");
}

}

int main() {
    TestPatchReplacesTemplates();
    TestPatchRejectsOtherImages();
    TestLookupAndStore();
    TestReplicateStores32();
    TestStore16WithNegativeDisplacement();
    TestMaskKeepsHighBytes();
    TestStoreTrace();
    TestFaults();
    TestCodeDetection();
    if (g_failures == 0) std::printf("sprite_code tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
