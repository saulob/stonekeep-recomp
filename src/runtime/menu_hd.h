#pragma once

#include "core/game_text.h"
#include "core/save_preview.h"
#include "gfx_scene.h"
#include "menu_state.h"
#include "present/present.h"

struct ImDrawList;

namespace menu_hd {

constexpr uint32_t page_address = 0x6388c8;
constexpr uint32_t brightness_address = 0x69c6a2;

struct Button {
    int x, y, w, h;
    std::string text;
};

using Page = std::vector<Button>;
using Pages = std::map<std::string, Page>;
Pages layouts(const std::vector<sk::BookRecord>& records);
const Page* page_for(const Pages& pages, int id);
int visible_page(const Pages& pages, int requested, int previous, const uint32_t* pixels);
inline bool has_slots(int page) { return page == 10 || page == 11 || page == 16 || page == 17; }
using FrameReader = int (*)(uint32_t*, int, int, int*, int*);
int read_frame(FrameReader read, uint32_t* pixels, int max_w, int max_h, int* w, int* h, sk_menu_rows& rows);
bool drawable(const std::string& text);

struct Cursor {
    int x = 0, y = 0, w = 0, h = 0;
    float tip_x = 0, tip_y = 0;
    uint8_t mask[GS_CURSOR_SIZE * GS_CURSOR_SIZE]{};
    void align(int offset_x, int offset_y, double pointer_x, double pointer_y);
    bool matches(const uint32_t* palette, const uint32_t* pixels) const;
};

bool locate(Cursor& out, const gs_cmd& cmd, const uint32_t* palette, const uint32_t* pixels);

} // namespace menu_hd

struct dialogue_picture {
    const gs_caption* caption = nullptr;
    const uint32_t* palette = nullptr;
    present_effective area{};
    void prepare(gs_caption& source, const uint8_t* shown, const uint32_t* colors, const uint32_t* characters);
    void draw(ImDrawList* dl) const;
};

struct menu_picture {
    const menu_hd::Page* page = nullptr;
    const uint32_t* pixels = nullptr;
    present_effective area{};
    menu_hd::Cursor cursor;
    int values[4]{};
    int first_slot = 0;
    struct Row {
        std::string name;
        sk::PreviewPtr preview;
        int caret = -1;
    } rows[3];
    void draw(ImDrawList* dl, const uint64_t* textures = nullptr) const;
};
