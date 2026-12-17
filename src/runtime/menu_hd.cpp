#include "menu_hd.h"

#include "menu_lettering.h"
#include "caption_lettering.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace {
// Only the guest touches pending rows. The presenter must see the same flip for both rows and VGA pixels.
sk_menu_rows pending_rows{}, visible_rows{};
bool rows_pending = false;
bool copying_slots = false;
std::mutex frame_lock;
}

void sk_menu_reset_rows(void) {
    rows_pending = false;
    std::lock_guard<std::mutex> lock(frame_lock);
    copying_slots = false;
    visible_rows.first = -1;
}

void sk_menu_stage_rows(const sk_menu_rows* rows) {
    pending_rows = *rows;
    rows_pending = true;
}

int sk_menu_begin_present(void) {
    if (!rows_pending) return 0;
    rows_pending = false;
    std::lock_guard<std::mutex> lock(frame_lock);
    copying_slots = true;
    return 1;
}

void sk_menu_end_present(void) {
    std::lock_guard<std::mutex> lock(frame_lock);
    visible_rows = pending_rows;
    copying_slots = false;
}

namespace menu_hd {

int read_frame(FrameReader read, uint32_t* pixels, int max_w, int max_h, int* w, int* h, sk_menu_rows& rows) {
    std::lock_guard<std::mutex> lock(frame_lock);
    if (copying_slots) return 0;
    const int result = read(pixels, max_w, max_h, w, h);
    rows = visible_rows;
    return result;
}

bool drawable(const std::string& text) { return measure(text) > 0; }

Pages layouts(const std::vector<sk::BookRecord>& records) {
    Pages result;
    for (const auto& record : records) {
        if (record.label.compare(0, 3, "mm_")) continue;
        for (const auto& piece : record.pieces) {
            int x, y, fn, shape;
            char label[96];
            if (std::sscanf(piece.c_str(), "[CURSORAT %d %d][FUNCTION %d %d %95s", &x, &y, &fn, &shape, label) != 5)
                continue;
            if (fn != 32 && fn != 34 && fn != 37) continue;
            if (shape != 1 && shape != 6 && shape != 7) continue;
            const int w = shape == 7 ? 151 : shape == 6 ? 140 : 112;
            const int h = shape == 7 ? 26 : shape == 6 ? 31 : 32;
            if (x < w / 2 || x > GS_W - (w + 1) / 2 || y < h / 2 || y > GS_H - (h + 1) / 2) continue;
            std::string text(label);
            if (text.back() == ']') text.pop_back();
            if (text.empty()) continue;
            std::replace(text.begin(), text.end(), '_', ' ');
            result[record.label].push_back({x - w / 2, y - h / 2, w, h, text});
        }
    }
    for (const auto& entry : {"mm_save", "mm_load", "mm_game_saved"}) {
        const auto page = result.find(entry);
        if (page == result.end()) continue;
        const auto buttons = page->second.size();
        for (int y : {56, 97, 138}) {
            page->second.push_back({13, y, 232, 40, ""});
            page->second.push_back({246, y, 60, 40, ""});
        }
        page->second.push_back({145, 36, 24, 17, "^"});
        page->second.push_back({145, 182, 24, 17, "v"});
        if (page->first == "mm_game_saved" && buttons > 2)
            std::rotate(page->second.begin() + 2, page->second.begin() + buttons, page->second.end());
    }
    const auto options = result.find("mm_options");
    if (options != result.end()) {
        for (int y : {61, 96, 131, 166}) {
            options->second.push_back({202, y, 24, 17, "<"});
            options->second.push_back({228, y - 1, 21, 19, ""});
            options->second.push_back({251, y, 24, 17, ">"});
        }
    }
    return result;
}

// The active page in the game's draw dispatch (0x45CB2E), distinct from the next action.
const Page* page_for(const Pages& pages, int id) {
    const char* key;
    switch (id) {
    case 1: key = "mm_root"; break;
    case 10: key = "mm_save"; break;
    case 11: case 17: key = "mm_load"; break;
    case 12: case 20: case 21: case 22: case 23: key = "mm_options"; break;
    case 13: case 19: key = "mm_new"; break;
    case 14: case 18: key = "mm_quit"; break;
    case 16: key = "mm_game_saved"; break;
    case 27: case 29: key = "mm_die"; break;
    default: return nullptr;
    }
    const auto found = pages.find(key);
    return found == pages.end() ? nullptr : &found->second;
}

void Cursor::align(int offset_x, int offset_y, double pointer_x, double pointer_y) {
    auto coordinate = [](int edge, int offset, double pointer) {
        const int hot = edge + std::clamp(offset, 0, 2);
        return static_cast<float>(pointer >= hot && pointer < hot + 1 ? pointer : hot);
    };
    tip_x = coordinate(x, offset_x, pointer_x);
    tip_y = coordinate(y, offset_y, pointer_y);
}

bool Cursor::matches(const uint32_t* palette, const uint32_t* pixels) const {
    if (x < -GS_CURSOR_HOTSPOT || y < -GS_CURSOR_HOTSPOT || x >= GS_W || y >= GS_H) return false;
    int visible = 0;
    for (int j = 0; j < h && j + y < GS_H; ++j)
        for (int i = 0; i < w && i + x < GS_W; ++i) {
            const uint8_t index = mask[j * w + i];
            if (!index || x + i < 0 || y + j < 0) continue;
            if (pixels[(y + j) * GS_W + x + i] != palette[index]) return false;
            ++visible;
        }
    return visible != 0;
}

bool locate(Cursor& out, const gs_cmd& cmd, const uint32_t* palette, const uint32_t* pixels) {
    out.w = 0;
    const gs_texture* t = cmd.texture;
    if (!t || t->w < 10 || t->w > 20 || t->h < 10 || t->h > 20) return false;
    int first = -1;
    for (int i = 0; i < t->w * t->h; ++i) {
        out.mask[i] = static_cast<uint8_t>(t->texels[i]);
        if (out.mask[i] && first < 0) first = i;
    }
    if (first < 0) return false;
    auto match = [&](int x, int y) {
        out.x = x;
        out.y = y;
        out.w = t->w;
        out.h = t->h;
        if (!out.matches(palette, pixels)) {
            out.w = 0;
            return false;
        }
        out.tip_x = static_cast<float>(x);
        out.tip_y = static_cast<float>(y);
        return true;
    };
    if (match(cmd.x, cmd.y)) return true;
    // A mouse redraw can land between the published canvas and the VGA snapshot.
    const uint32_t anchor = palette[out.mask[first]];
    if (!(anchor & 0xffffff)) return false;
    for (int y = 0; y <= GS_H - t->h; ++y)
        for (int x = 0; x <= GS_W - t->w; ++x)
            if (pixels[(y + first / t->w) * GS_W + x + first % t->w] == anchor && match(x, y)) return true;
    return false;
}

} // namespace menu_hd

namespace {
using menu_hd::Button;

struct Canvas {
    ImDrawList* dl;
    float x, y, sx, sy;

    ImVec2 at(float u, float v) const { return {x + sx * u, y + sy * v}; }
    void black(float l, float t, float r, float b) const {
        dl->AddRectFilled(at(l, t), at(r, b), IM_COL32_BLACK);
    }

    void rim(const Button& b, float inset, float width, Gold gold, float light, int alpha = 255) const {
        const float l = b.x + inset, r = b.x + b.w - inset, t = b.y + inset, bottom = b.y + b.h - inset;
        constexpr float step = 3;
        const ImVec2 corners[] = {
            {l + step, t}, {r - step, t}, {r - step, t + step}, {r, t + step},
            {r, bottom - step}, {r - step, bottom - step}, {r - step, bottom}, {l + step, bottom},
            {l + step, bottom - step}, {l, bottom - step}, {l, t + step}, {l + step, t + step}
        };
        ImVec2 points[GS_W + GS_H + 12];
        int n = 0;
        for (int i = 0; i < 12; ++i) {
            const auto a = corners[i], z = corners[(i + 1) % 12];
            const int pieces = 1 + static_cast<int>((std::abs(a.x - z.x) + std::abs(a.y - z.y)) / 2);
            for (int k = 0; k < pieces; ++k) {
                const float f = static_cast<float>(k) / pieces;
                points[n++] = at(a.x + (z.x - a.x) * f, a.y + (z.y - a.y) * f);
            }
        }
        const int first = dl->VtxBuffer.Size;
        dl->AddPolyline(points, n, gold.tone(light, alpha), std::max(1.f, width * std::min(sx, sy)), ImDrawFlags_Closed);
        for (int i = first; i < dl->VtxBuffer.Size; ++i) {
            ImDrawVert& v = dl->VtxBuffer[i];
            const float u = (v.pos.x - x) / sx + (v.pos.y - y) / sy * 0.72f;
            const float glint = 0.92f + 0.17f * std::sin(u * 0.23f) + 0.12f * std::sin(u * 1.47f);
            v.col = gold.tone(light * glint, v.col >> IM_COL32_A_SHIFT);
        }
    }

    void arrow(ImVec2 center, char direction, Gold gold) const {
        const float dx = direction == '>' ? 1.f : direction == '<' ? -1.f : 0.f;
        const float dy = direction == 'v' ? 1.f : direction == '^' ? -1.f : 0.f;
        ImVec2 shape[] = {{4, 0}, {-1.5f, 5.5f}, {-1.5f, 1.2f}, {-4, 1.2f},
                          {-4, -1.2f}, {-1.5f, -1.2f}, {-1.5f, -5.5f}};
        for (auto& p : shape) {
            const float u = p.x * dx - p.y * dy, v = p.x * dy + p.y * dx;
            p = {center.x + u * sx, center.y + v * sy * (dx ? 0.8f : 1.f)};
        }
        dl->AddConcavePolyFilled(shape, 7, gold.tone(0.78f));
        dl->AddPolyline(shape, 7, gold.tone(1.2f), std::max(1.f, sx * 0.4f), ImDrawFlags_Closed);
    }

    void button(const Button& b, Gold gold, int value, const menu_picture::Row* row, uint64_t texture) const {
        const float l = static_cast<float>(b.x), t = static_cast<float>(b.y);
        const float r = l + b.w, bottom = t + b.h;
        const auto center = at((l + r) / 2, (t + bottom) / 2);
        const bool digit = b.w == 21;
        const bool arrow_key = b.w == 24;
        const bool name = row && b.w == 232 && (row->name.empty() ? row->caret >= 0 : menu_hd::drawable(row->name));
        const bool preserve = digit ? value < 0 || value > 9 : !arrow_key && !name && !texture && !menu_hd::drawable(b.text);
        if (preserve) {
            black(l - 0.45f, t - 0.45f, r + 0.45f, t + 2);
            black(l - 0.45f, bottom - 2, r + 0.45f, bottom + 0.45f);
            black(l - 0.45f, t, l + 2, bottom);
            black(r - 2, t, r + 0.45f, bottom);
            for (float u : {l, r - 5})
                for (float v : {t, bottom - 5}) black(u, v, u + 5, v + 5);
        } else {
            black(l - 0.45f, t - 0.45f, r + 0.45f, bottom + 0.45f);
        }
        if (texture) {
            const int v = static_cast<int>(255 * gold.fade);
            dl->AddImage(texture, at(l + 2, t + 2), at(r - 2, bottom - 2), {0, 0}, {1, 1},
                         gold.hot ? IM_COL32(v, v, v, 255) : IM_COL32(v * 3 / 4, v * 7 / 10, v / 2, 255));
            for (float u : {l, r - 5})
                for (float y0 : {t, bottom - 5}) black(u, y0, u + 5, y0 + 5);
        }
        if (gold.hot) rim(b, 0.55f, 2.6f, gold, 0.84f, 26);
        rim(b, 0.55f, 1.08f, gold, 1.2f);
        rim(b, 0.63f, 0.69f, gold, 0.90f);
        rim(b, 2.1f, 0.52f, gold, 0.74f);
        if (preserve) return;
        if (texture) return;
        if (name) lettering(dl, at(l + 4, t + 19), sx, sy, (b.w - 9) * sx, row->name, gold, false, true, row->caret);
        else if (arrow_key) arrow(center, b.text[0], gold);
        else lettering(dl, center, sx, sy, (b.w - 8) * sx, digit ? std::to_string(value) : b.text, gold, digit);
    }

    void cursor(const menu_hd::Cursor& c, float fade) const {
        constexpr float scale = 0.875f;
        const float stroke = sx * scale;
        auto p = [&](float u, float v) { return at(c.tip_x + u * c.w * scale / 15, c.tip_y + v * c.h * scale / 15); };
        auto metal = [fade](int r, int g, int b) {
            return IM_COL32(static_cast<int>(r * fade), static_cast<int>(g * fade), static_cast<int>(b * fade), 255);
        };
        const auto tip = p(0, 0), right = p(14, 6.5f), notch = p(9.5f, 7.5f);
        const auto heel = p(15, 13), end = p(12.8f, 15), base = p(7.1f, 9.2f), left = p(5.2f, 13);
        const auto ridge = p(7.2f, 7.1f), shaft = p(13.8f, 13.8f);
        const ImVec2 outline[] = {tip, right, notch, heel, end, base, left};
        dl->AddConcavePolyFilled(outline, 7, metal(199, 146, 53));
        dl->AddTriangleFilled(tip, right, ridge, metal(253, 221, 128));
        dl->AddTriangleFilled(tip, ridge, left, metal(193, 141, 57));
        dl->AddTriangleFilled(left, ridge, base, metal(139, 91, 33));
        dl->AddTriangleFilled(ridge, right, notch, metal(155, 101, 35));
        dl->AddQuadFilled(ridge, notch, heel, shaft, metal(238, 193, 94));
        dl->AddQuadFilled(ridge, shaft, end, base, metal(168, 112, 39));
        dl->AddPolyline(outline, 7, metal(99, 65, 22), std::max(1.f, 0.52f * stroke), ImDrawFlags_Closed);
        dl->AddLine(p(0.85f, 0.85f), shaft, metal(255, 239, 164), std::max(1.f, 0.47f * stroke));
        dl->AddLine(ridge, p(12.5f, 6.45f), metal(255, 230, 151), std::max(1.f, 0.23f * stroke));
        dl->AddLine(ridge, p(5.25f, 11.3f), metal(255, 218, 111), std::max(1.f, 0.23f * stroke));
    }
};

Gold border(const Button& b, const uint32_t* pixels) {
    int peak = 0, colored = 0, warm = 0;
    for (int row : {b.y, b.y + b.h - 1}) {
        for (int x = b.x + 4; x < b.x + b.w - 4; ++x) {
            const uint32_t c = pixels[row * GS_W + x];
            const int red = (c >> 16) & 255, blue = c & 255;
            const int green = (c >> 8) & 255;
            if (!red || green > red + 8 || blue > green + 8 || red > green * 2 + 8) continue;
            ++colored;
            peak = std::max(red, peak);
            if (blue * 5 < red * 3) ++warm;
        }
    }
    if (colored < b.w - 8) return {false, 0};
    const bool hot = warm * 2 > colored;
    return {hot, std::min(1.f, peak / (hot ? 249.f : 165.f))};
}
float panel_fade(const Button& first, const uint32_t* pixels) {
    const float fade = border(first, pixels).fade;
    if (!fade) return 0;
    int black = 0;
    for (int x = first.x + 6; x < first.x + first.w - 6; ++x)
        if (!(pixels[(first.y + 3) * GS_W + x] & 0xffffff)) ++black;
    return black >= first.w / 2 ? fade : 0;
}
} // namespace

// The guest advances its page before the next VGA flip. Root and slot pages share both header rectangles.
int menu_hd::visible_page(const Pages& pages, int requested, int previous, const uint32_t* pixels) {
    if (!pixels) return 0;
    const auto matches = [&](int id) {
        const auto* page = page_for(pages, id);
        if (!page || page->empty()) return false;
        if (has_slots(id)) {
            if (page->size() < 10 || !panel_fade((*page)[2], pixels)) return false;
            if (id == 17) return !panel_fade(page->front(), pixels);
            if (!panel_fade(page->front(), pixels)) return false;
            const auto* saved = page_for(pages, 16);
            const bool dialog = saved && saved->size() > 10 && panel_fade(saved->back(), pixels);
            return dialog == (id == 16);
        }
        if (id == 1 && (page->size() < 3 || !panel_fade((*page)[2], pixels))) return false;
        return panel_fade(page->front(), pixels) > 0;
    };
    if (matches(requested)) return requested;
    if (previous != requested && matches(previous)) return previous;
    for (int id : {1, 12, 13, 14, 27, 16, 17, 10, 11})
        if (id != requested && id != previous && matches(id)) return id;
    return 0;
}

void dialogue_picture::prepare(gs_caption& source, const uint8_t* shown, const uint32_t* colors, const uint32_t* characters) {
    caption = nullptr;
    palette = colors;
    for (int n = 0; n < source.count; ++n) {
        auto& glyph = source.glyphs[n];
        glyph.replacement = 0;
        const uint32_t c = characters[glyph.code];
        if (!caption_letter(c).body) continue;
        bool matches = true, visible = false;
        for (int j = 0; j < GS_CAPTION_H && matches; ++j) {
            for (int i = 0; i < GS_CAPTION_W; ++i) {
                const bool ink = (glyph.mask[j] & (1 << i)) != 0;
                visible |= ink;
                if (shown[(glyph.y + j) * GS_W + glyph.x + i] != (ink ? glyph.ink : glyph.shade[j][i])) {
                    matches = false;
                    break;
                }
            }
        }
        if (matches && visible) {
            glyph.replacement = c;
            caption = &source;
        }
    }
}

void dialogue_picture::draw(ImDrawList* dl) const {
    if (!caption || area.area_w <= 0 || area.area_h <= 0) return;
    const float sx = static_cast<float>(area.area_w) / static_cast<float>(GS_W),
                sy = static_cast<float>(area.area_h) / static_cast<float>(GS_H);
    const float left = static_cast<float>(area.area_x), top = static_cast<float>(area.area_y);
    const float weight = std::max(1.f, std::min(sx, sy) * 0.88f);
    dl->PushClipRect({left, top}, {left + area.area_w, top + area.area_h}, true);
    for (int n = 0; n < caption->count; ++n) {
        const auto& glyph = caption->glyphs[n];
        if (!glyph.replacement) continue;
        const auto letter = caption_letter(glyph.replacement);
        const uint32_t rgb = palette[glyph.ink];
        const ImU32 color = IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255);
        const Pen pen{dl, {left + sx * glyph.x, top + sy * (glyph.y - 0.5f)}, sx * 0.25f, sy * 0.25f};
        pen.trace(letter.body, color, weight, 0);
        if (*letter.mark) pen.trace(letter.mark, color, weight, 0);
    }
    dl->PopClipRect();
}

void menu_picture::draw(ImDrawList* dl, const uint64_t* textures) const {
    if (!page || page->empty() || !pixels || area.area_w <= 0 || area.area_h <= 0) return;
    float fade = panel_fade(page->front(), pixels);
    if (!fade && page->size() >= 10 && (*page)[2].w == 232) fade = panel_fade((*page)[2], pixels);
    if (!fade) return;
    const Canvas canvas{dl, static_cast<float>(area.area_x), static_cast<float>(area.area_y),
                        static_cast<float>(area.area_w) / static_cast<float>(GS_W),
                        static_cast<float>(area.area_h) / static_cast<float>(GS_H)};
    dl->PushClipRect(canvas.at(0, 0), canvas.at(GS_W, GS_H), true);
    for (int y = 0; cursor.w && y < cursor.h; ++y) {
        for (int x = 0; x < cursor.w; ++x) {
            if (!cursor.mask[y * cursor.w + x]) continue;
            const int left = x;
            while (x + 1 < cursor.w && cursor.mask[y * cursor.w + x + 1]) ++x;
            canvas.black(cursor.x + left - 0.5f, cursor.y + y - 0.5f, cursor.x + x + 1.5f, cursor.y + y + 1.5f);
        }
    }
    int option = 0;
    for (const auto& button : *page) {
        const Gold gold = border(button, pixels);
        const int value = button.w == 21 && option < 4 ? values[option++] : -1;
        if (!gold.fade) continue;
        const int row = (button.y - 56) / 41;
        const bool slot = (button.w == 232 || button.w == 60) && row >= 0 && row < 3;
        canvas.button(button, gold, value, slot ? &rows[row] : nullptr,
                      slot && button.w == 60 && textures ? textures[row] : 0);
    }
    if (cursor.w) canvas.cursor(cursor, fade);
    dl->PopClipRect();
}
