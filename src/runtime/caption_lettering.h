#pragma once

#include <cstdint>

namespace {
struct CaptionLetter {
    const char* body;
    const char* mark = "";
};

// One quarter of a game pixel per unit, with room above the capitals for accents.
CaptionLetter caption_letter(uint32_t c) {
    static const char* const capitals[] = {
        "M2 24L2 11L5 8L15 8L18 11L18 24M2 16L18 16",
        "M2 8L13 8Q18 8 18 12Q18 16 13 16L2 16M13 16Q18 16 18 20Q18 24 13 24L2 24M2 6L2 26",
        "M20 8L6 8L2 12L2 20L6 24L20 24",
        "M2 6L2 26M2 8L13 8L18 13L18 19L13 24L2 24",
        "M20 8L2 8L2 24L20 24M2 16L16 16",
        "M20 8L2 8L2 26M2 16L16 16",
        "M20 8L6 8L2 12L2 20L6 24L18 24L18 16L10 16",
        "M2 6L2 26M18 6L18 26M2 16L18 16",
        "M4 8L16 8M10 8L10 24M4 24L16 24",
        "M6 8L20 8M14 8L14 20L10 24L5 24L2 21L2 18",
        "M2 6L2 26M19 7L10 16L2 16M10 16L19 25",
        "M2 6L2 24L20 24",
        "M2 26L2 8L10 17L18 8L18 26",
        "M2 26L2 8L18 24L18 6",
        "M6 8L14 8L18 12L18 20L14 24L6 24L2 20L2 12L6 8L8 8",
        "M2 26L2 8L15 8L18 11L18 14L15 17L2 17",
        "M6 8L14 8L18 12L18 20L14 24L6 24L2 20L2 12L6 8L8 8M11 18L19 26",
        "M2 26L2 8L15 8L18 11L18 13L15 16L2 16M10 16L19 25",
        "M20 8L5 8L2 11L2 13L5 16L15 16L18 19L18 21L15 24L0 24",
        "M0 8L20 8M10 8L10 26",
        "M2 6L2 20L6 24L14 24L18 20L18 6",
        "M2 6L2 13L10 24L18 13L18 6",
        "M2 6L2 20L6 24L10 18L14 24L18 20L18 6M10 18L10 12",
        "M1 7L19 25M19 7L1 25",
        "M2 6L2 10L10 18L18 10L18 6M10 18L10 26",
        "M0 8L18 8L2 24L20 24"
    };
    static const char* const digits[] = {
        "M6 8L14 8L18 12L18 20L14 24L6 24L2 20L2 12L6 8L8 8M4 22L16 10",
        "M4 13L10 8L10 24M3 24L17 24",
        "M1 11L5 8L15 8L18 11L18 13L2 22L2 24L20 24",
        "M0 8L15 8L18 11L18 13L15 16L7 16M15 16L18 19L18 21L15 24L0 24",
        "M14 26L14 7L2 17L2 19L20 19",
        "M20 8L2 8L2 16L15 16L18 19L18 21L15 24L0 24",
        "M18 8L7 8L2 13L2 21L5 24L15 24L18 21L18 18L15 15L2 15",
        "M0 8L18 8L7 25",
        "M5 16L2 13L2 11L5 8L15 8L18 11L18 13L15 16L5 16L2 19L2 21L5 24L15 24L18 21L18 19L15 16",
        "M2 24L13 24L18 19L18 11L15 8L5 8L2 11L2 14L5 17L18 17"
    };
    if (c >= 'A' && c <= 'Z') return {capitals[c - 'A']};
    if (c >= '0' && c <= '9') return {digits[c - '0']};
    const char* acute = "m7 4L13 1";
    const char* grave = "m7 1L13 4";
    const char* hat = "m5 4L10 1L15 4";
    const char* dots = "m4 2L8 2m12 2L16 2";
    const char* tilde = "m4 4Q7 0 10 2Q13 5 16 1";
    switch (c) {
    case 0xc1: case 0xe1: return {capitals[0], acute};
    case 0xe0: return {capitals[0], grave};
    case 0xe2: return {capitals[0], hat};
    case 0xc3: case 0xe3: return {capitals[0], tilde};
    case 0xc4: case 0xe4: return {capitals[0], dots};
    case 0xc7: case 0xe7: return {capitals[2], "m10 24L12 28L7 29"};
    case 0xe8: return {capitals[4], grave};
    case 0xe9: return {capitals[4], acute};
    case 0xea: return {capitals[4], hat};
    case 0xed: return {capitals[8], acute};
    case 0xee: return {capitals[8], hat};
    case 0xef: return {capitals[8], dots};
    case 0xf3: return {capitals[14], acute};
    case 0xf4: return {capitals[14], hat};
    case 0xd5: case 0xf5: return {capitals[14], tilde};
    case 0xd6: case 0xf6: return {capitals[14], dots};
    case 0xf9: return {capitals[20], grave};
    case 0xfa: return {capitals[20], acute};
    case 0xfb: return {capitals[20], hat};
    case 0xdc: case 0xfc: return {capitals[20], dots};
    case 0xdf: return {"M2 26L2 12Q2 8 9 8Q18 8 14 14L11 16Q18 16 18 20Q18 24 13 24L8 24"};
    case '.': return {"M8 24L12 24"};
    case ',': return {"M10 21L10 24L6 28"};
    case ':': return {"M6 12L10 12M6 24L10 24"};
    case ';': return {"M6 12L10 12M8 21L8 24L4 28"};
    case '!': return {"M10 6L10 19M8 24L12 24"};
    case '?': return {"M2 12L2 11L5 8L15 8L18 11L18 13L10 17L10 19M8 24L12 24"};
    case '\'': return {"M11 6L10 13"};
    case '"': return {"M6 6L6 13M14 6L14 13"};
    case 0x60: return {"M7 6L12 12"};
    case '-': return {"M2 16L18 16"};
    case '_': return {"M0 24L20 24"};
    case '(': return {"M14 7L8 13L8 19L14 25"};
    case ')': return {"M6 7L12 13L12 19L6 25"};
    case '[': return {"M15 8L7 8L7 24L15 24"};
    case ']': return {"M5 8L13 8L13 24L5 24"};
    case '&': return {"M20 25L6 12Q4 8 10 8Q17 8 12 13L2 20L6 24L12 24L19 16"};
    default: return {};
    }
}
} // namespace
