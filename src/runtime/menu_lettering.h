#pragma once

#include "imgui.h"
#include <algorithm>
#include <cstdlib>
#include <string>

namespace {
struct Glyph {
    char letter;
    int advance;
    const char* path;
};

// Pen coordinates: capitals reach 0, the baseline is 30. A lowercase move starts a hairline.
constexpr Glyph alphabet[] = {
    {' ', 11, ""},
    {'N', 15, "M2 30Q3 15 2 1L12 30Q11 3 14 0m0 3L3 1m10 30L14 29"},
    {'L', 14, "M5 0Q2 1 2 9L2 29Q10 31 13 26m0 30L4 29"},
    {'G', 15, "M14 0Q12 3 8 2Q2 0 2 13Q1 25 7 30Q11 26 11 13L11 10Q12 25 13 30m6 12Q7 10 15 9"},
    {'S', 14, "M12 0Q11 2 8 2Q3 1 3 7Q3 10 8 14Q15 20 11 27Q6 34 2 27Q0 23 3 20Q6 18 6 23"},
    {'Q', 15, "M8 21Q7 25 4 23Q1 21 2 9Q2 0 7 1Q14 1 12 15Q11 23 5 27M1 30Q3 27 7 29Q11 32 14 27D7 10"},
    {'O', 14, "M7 30Q1 25 2 10Q2 1 7 1Q13 1 12 12Q12 22 7 30D7 10"},
    {'R', 14, "M2 30L2 2M0 2Q12 -2 11 6Q11 11 3 16Q9 28 12 30m11 30L14 28"},
    {'T', 17, "M1 6Q1 1 6 2Q15 3 16 0M7 2Q4 19 8 26Q13 33 16 27D12 10"},
    {'C', 14, "M13 0Q11 3 7 2Q1 2 2 17Q2 29 10 30L13 26m10 2Q11 14 8 11"},
    {'A', 14, "M2 30L2 13Q2 6 10 1L12 1Q10 5 11 30M2 11L11 12"},
    {'Y', 14, "M4 0Q0 4 3 17Q6 25 10 14M12 0Q10 3 11 20Q12 30 5 30Q1 30 1 26"},
    {'M', 18, "M1 30L5 1L9 30L13 1Q15 23 17 30"},
    {'F', 13, "M4 30Q2 28 3 2Q10 3 12 0M1 12L11 11"},
    {'X', 14, "M1 1L13 30m13 0Q7 10 1 30M1 14L12 12"},
    {'B', 14, "M3 2L3 30M0 2Q19 -3 4 11Q13 8 12 21Q10 33 0 29"},
    {'E', 14, "M12 0Q10 3 3 2L3 29Q10 31 13 26M1 13L11 12"},
    {'H', 15, "M4 0Q2 2 2 30M13 0Q11 8 13 30M1 15L13 13"},
    {'I', 7, "M5 0Q2 3 3 30m0 3L6 0m0 30L6 28"},
    {'J', 12, "M11 0Q9 2 10 21Q10 32 4 30Q0 29 2 24m5 2L12 0"},
    {'P', 14, "M2 30L2 2M0 3Q12 -3 12 8Q12 18 2 17"},
    {'V', 14, "M1 1L7 30Q15 0 11 1"},
    {'D', 15, "M2 2L2 30M0 3Q12 -4 13 11Q14 26 2 30"},
    {'K', 14, "M4 0Q1 2 2 30M12 0L3 16Q9 28 13 30"},
    {'U', 15, "M4 0Q1 2 2 21Q3 37 12 24M13 0Q11 8 13 30"},
    {'W', 20, "M1 1L5 30L10 10L14 30Q21 0 16 1"},
    {'Z', 14, "M1 5L2 2L12 1L2 29Q11 31 13 26M3 16L11 14"},
    {'a', 11, "M8 17L5 14Q0 17 2 26Q3 33 6 28L8 24M8 16Q7 27 9 30L11 28"},
    {'b', 11, "M4 0Q1 1 2 28L5 30Q11 26 8 17Q6 11 2 18"},
    {'c', 9, "M8 15L6 14Q0 16 2 25Q3 30 6 30L8 27"},
    {'d', 11, "M9 0Q7 2 7 9L7 24L10 30M7 15Q1 13 2 25Q3 35 7 25"},
    {'e', 9, "M2 23L7 18Q6 11 3 15Q0 19 2 26Q4 33 8 26"},
    {'f', 8, "M8 1Q3 0 3 9L3 29M0 15L8 13"},
    {'g', 11, "M9 15Q0 12 2 25Q3 33 8 25M8 15L8 35Q8 44 2 44L0 42"},
    {'h', 11, "M5 0Q1 2 2 30M2 19Q6 10 8 17Q10 25 8 30"},
    {'i', 6, "M3 14Q2 17 3 30D3 8"},
    {'j', 7, "M5 14L5 37Q5 45 0 42D5 8"},
    {'k', 11, "M4 0Q1 1 2 30M9 14L2 22L10 30"},
    {'l', 6, "M5 0Q1 1 2 25L3 30"},
    {'m', 16, "M2 14L2 30M2 18Q7 9 8 19L8 30M8 18Q13 9 14 19L14 30"},
    {'n', 11, "M2 14L2 30M2 19Q6 10 8 17Q10 24 8 30"},
    {'o', 10, "M5 14Q1 16 2 24Q2 28 5 30Q10 26 8 18Q7 15 5 14"},
    {'p', 11, "M2 14L2 44L4 42M2 18L6 14Q10 16 8 24Q6 31 2 28"},
    {'q', 11, "M8 16Q3 11 2 21Q1 35 8 26M8 14L8 44L10 42"},
    {'r', 9, "M2 14L2 30M2 19L6 14L9 17"},
    {'s', 9, "M8 15Q2 13 2 18Q2 20 6 23Q10 28 5 30Q0 30 2 25"},
    {'t', 10, "M7 5Q4 6 4 10L4 24Q5 33 9 28M0 16Q2 14 10 14"},
    {'u', 11, "M3 14Q0 25 4 30L8 25M9 14Q8 26 9 30L11 27"},
    {'v', 10, "M1 14L5 30Q12 11 6 12"},
    {'w', 15, "M1 14L5 30L8 20L11 30Q17 8 10 10m8 20L7 14"},
    {'x', 10, "M1 14Q5 23 9 30m9 14L1 30"},
    {'y', 11, "M3 14Q0 25 4 30L8 25M8 14L8 35Q7 44 2 44L0 42"},
    {'z', 10, "M1 16L8 14L1 30Q7 30 9 28m2 23L8 21"},
    {'?', 13, "M6 8Q5 13 2 9Q0 1 6 1Q12 1 11 10Q10 15 6 19Q5 21 6 24D6 29"},
    {'-', 10, "M1 21L9 20"}, {'.', 5, "D2 29"},
    {'_', 11, "M0 32L10 32"}, {',', 5, "D3 29m3 29L1 34"},
    {'!', 6, "M4 1L3 23D3 29"}, {':', 6, "D3 15D3 29"}, {';', 6, "D3 15D3 29m3 29L1 34"},
    {'(', 8, "M7 1Q-3 15 7 33"}, {')', 8, "M1 1Q11 15 1 33"},
    {'[', 8, "M7 1L2 2L2 31L7 30"}, {']', 8, "M1 2L6 1L6 30L1 31"},
    {'/', 10, "M9 1L1 31"}, {'\\', 10, "M1 1L9 31"}, {'|', 6, "M3 1L3 32"},
    {'+', 12, "M1 21L11 20M6 14L6 27"}, {'=', 12, "M1 18L11 17M1 24L11 23"},
    {'<', 12, "M10 14L2 22L10 28"}, {'>', 12, "M2 14L10 21L2 28"},
    {'*', 12, "m6 8L6 22m1 11L11 19m1 19L11 11"}, {'^', 10, "M1 13L5 7L9 13"},
    {'\'', 5, "M3 2L2 9"}, {'"', 8, "M3 2L2 9M7 2L6 9"}, {'\x60', 6, "M1 2L5 7"},
    {'#', 14, "m5 6L3 29m11 6L9 29M1 15L13 14M1 23L13 22"},
    {'%', 16, "m14 3L2 30M4 6Q0 11 4 14Q8 10 4 6M12 19Q8 24 12 27Q16 23 12 19"},
    {'&', 16, "M15 30Q-4 6 7 4Q13 4 5 17Q-2 26 5 30Q12 32 14 16"},
    {'$', 14, "M12 7Q3 3 3 11Q3 14 9 18Q16 23 9 28Q4 31 1 26m8 1L6 34"},
    {'@', 18, "M11 14Q4 10 5 21Q7 30 11 19M11 12Q10 27 14 21Q19 9 10 6Q1 4 1 19Q1 34 14 28"},
    {'~', 13, "M1 22Q3 18 6 20Q9 22 12 18"},
    {'{', 9, "M8 1Q4 1 5 9Q6 15 1 16Q6 17 5 23Q4 31 8 31"},
    {'}', 9, "M1 1Q5 1 4 9Q3 15 8 16Q3 17 4 23Q5 31 1 31"},
    {'0', 16, "M8 30Q2 25 2 12Q2 1 8 1Q14 1 14 12Q14 24 8 30"},
    {'1', 12, "M1 7L7 1L7 29M2 30L11 29"},
    {'2', 16, "M2 9Q1 1 8 1Q19 2 9 16L2 29Q13 31 14 27"},
    {'3', 16, "M2 4Q13 -3 13 6Q13 11 6 14Q14 13 14 22Q13 30 6 30Q1 30 2 25"},
    {'4', 17, "M11 0Q7 12 1 21L16 21L16 18M11 14L11 30"},
    {'5', 16, "M14 1L3 2L3 11Q14 8 14 21Q12 34 4 29Q0 26 3 22Q6 19 7 23"},
    {'6', 16, "M13 1Q1 7 2 22Q3 33 11 29Q17 24 12 17Q8 12 2 20"},
    {'7', 16, "M1 5L2 2L15 1Q7 16 5 30"},
    {'8', 16, "M8 14Q-4 4 7 1Q19 2 8 14Q-5 25 7 30Q21 27 8 14"},
    {'9', 16, "M3 30Q15 21 14 9Q13 -3 5 2Q0 6 4 14Q8 19 14 11"}
};

struct Letter {
    const Glyph* glyph;
    const char* accent;
};

Letter next(const char*& str) {
    char c = *str++;
    const char* accent = "";
    if (static_cast<unsigned char>(c) == 0xc3 && *str) {
        switch (static_cast<unsigned char>(*str++)) {
        case 0xa3: c = 'a'; accent = "m1 10Q3 7 5 9Q7 11 9 8"; break;
        case 0xb5: c = 'o'; accent = "m1 10Q3 7 5 9Q7 11 9 8"; break;
        case 0xa7: c = 'c'; accent = "m4 30Q10 34 3 36"; break;
        case 0xa9: c = 'e'; accent = "m3 10L7 5"; break;
        case 0xba: c = 'u'; accent = "m4 10L8 5"; break;
        case 0xbc: c = 'u'; accent = "D3 9D8 9"; break;
        }
    }
    for (const auto& g : alphabet)
        if (g.letter == c) return {&g, accent};
    return {};
}

int measure(const std::string& text) {
    int width = 0;
    for (const char* s = text.c_str(); *s;) {
        const Letter c = next(s);
        if (!c.glyph) return 0;
        width += c.glyph->advance;
    }
    return width;
}

struct Pen {
    ImDrawList* dl;
    ImVec2 origin;
    float sx, sy;
    void trace(const char* s, ImU32 color, float weight, float offset) const {
        auto coord = [&]() {
            char* end;
            const auto value = std::strtol(s, &end, 10);
            s = end;
            return static_cast<float>(value);
        };
        auto point = [&]() {
            const float x = coord(), y = coord();
            return ImVec2(origin.x + sx * x + offset, origin.y + sy * y + offset);
        };
        float line = weight;
        while (*s) {
            const char op = *s++;
            const ImVec2 p = point();
            if (op == 'L') dl->PathLineTo(p);
            else if (op == 'Q') dl->PathBezierQuadraticCurveTo(p, point());
            else {
                dl->PathStroke(color, line);
                if (op == 'D') {
                    const float r = weight * 0.84f;
                    dl->AddQuadFilled({p.x, p.y - r}, {p.x + r * 0.82f, p.y}, {p.x, p.y + r}, {p.x - r * 0.82f, p.y}, color);
                } else {
                    line = op == 'm' ? weight * 0.66f : weight;
                    dl->PathLineTo(p);
                }
            }
        }
        dl->PathStroke(color, line);
    }
};

struct Gold {
    bool hot;
    float fade;
    ImU32 tone(float light, int alpha = 255) const {
        auto channel = [&](float value) { return static_cast<int>(std::min(255.f, value * light * fade)); };
        return IM_COL32(channel(hot ? 247.f : 185.f), channel(hot ? 195.f : 170.f), channel(hot ? 96.f : 128.f), alpha);
    }
};

void lettering(ImDrawList* dl, ImVec2 center, float scale_x, float scale_y, float available,
               const std::string& text, Gold gold, bool digit, bool left = false, int caret = -1) {
    const int width = measure(text);
    if (!width && !text.empty()) return;
    const float sy = scale_y * (digit ? 0.36f : 0.47f);
    const float sx = std::min(scale_x * (left ? 0.68f : digit ? 0.53f : 0.62f), available / std::max(1, width));
    const float weight = std::max(1.0f, std::min(sx * 1.78f, sy * 2.15f));
    Pen pen{dl, {left ? center.x : center.x - width * sx * 0.5f, center.y - sy * 15.5f}, sx, sy};
    for (const char* s = text.c_str(); ; ) {
        if (s - text.c_str() == caret)
            dl->AddLine(pen.origin, {pen.origin.x, pen.origin.y + sy * 31}, gold.tone(1.15f), weight * 0.7f);
        if (!*s) break;
        const auto letter = next(s);
        for (const char* path : {letter.glyph->path, letter.accent}) {
            if (!*path) continue;
            if (gold.hot) pen.trace(path, gold.tone(0.8f, 30), weight * 2.15f, 0);
            pen.trace(path, gold.tone(0.54f), weight * 1.14f, weight * 0.08f);
            pen.trace(path, gold.tone(1.3f), weight, -weight * 0.08f);
            pen.trace(path, gold.tone(0.97f), weight * 0.73f, weight * 0.01f);
        }
        pen.origin.x += letter.glyph->advance * sx;
    }
}
} // namespace
