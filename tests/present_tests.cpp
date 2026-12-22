// The presenter's arithmetic, the frame counter, the F10 menu, the hotkeys and the controller, headless: no window,
// no graphics device, no controller is opened.
#ifdef _WIN32
#include <windows.h>
#endif
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>

#include "common/sk_display.h"
#include "common/sk_l10n.h"
#include "common/sk_options.h"
#include "common/sk_video_pass.h"
#include "fps_counter.h"
#include "gamepad.h"
#include "hotkeys.h"
#include "menu_layout.h"
#include "menu_hd.h"
#include "menu_state.h"
#include "core/french_text.h"
#include "core/german_text.h"
#include "core/text_language.h"
#include "imgui.h"
#include "present/present.h"
#ifdef _WIN32
extern "C" int present_d3d_shader_check(void);
#endif
#include "present/present_scene.h"
#include "settings_menu.h"

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(condition)                                                                \
    do {                                                                                \
        ++g_checks;                                                                     \
        if (!(condition)) {                                                             \
            ++g_failures;                                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);           \
        }                                                                               \
    } while (0)

std::string ReadSource(const char* path) {
    std::ifstream file(std::string(STONEKEEP_SOURCE_DIR) + "/" + path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

present_frame Frame(const sk_frame_view_t& view) {
    present_frame f{};
    f.w = view.w;
    f.h = view.h;
    f.bpp = 32;
    f.aspect_w = view.aspect_w;
    f.aspect_h = view.aspect_h;
    return f;
}

// The bars on opposite sides differ by at most one pixel (an odd remainder).
bool Symmetric(const present_rect& r, int cw, int ch) {
    return std::abs(r.left - (cw - r.right)) <= 1 && std::abs(r.top - (ch - r.bottom)) <= 1 && r.left >= 0 &&
           r.top >= 0 && r.right <= cw && r.bottom <= ch;
}

double Shape(const present_rect& r) { return double(r.right - r.left) / double(r.bottom - r.top); }

void TestMovieViewIsTheDecodersPicture() {
    const sk_frame_view_t movie = sk_frame_view(640, 480, SK_MOVIE_MODE);
    CHECK(movie.x == 32 && movie.y == 15 && movie.w == 576 && movie.h == 320);
    CHECK(movie.aspect_w == 576 && movie.aspect_h == 320);
    CHECK(movie.x + movie.w <= 640 && movie.y + movie.h <= 480);
    // The player centres it across (32 + 576 + 32) but draws it at the top (15 above, 145 below): the view takes the
    // picture alone, so the empty rows never reach the scale.
    CHECK(movie.x == 640 - movie.x - movie.w);
    CHECK(movie.y < 480 - movie.y - movie.h);
    const sk_frame_view_t gameplay = sk_frame_view(320, 200, 0x13);
    CHECK(gameplay.x == 0 && gameplay.y == 0 && gameplay.w == 320 && gameplay.h == 200);
    CHECK(gameplay.aspect_w == 4 && gameplay.aspect_h == 3);
    const sk_frame_view_t other = sk_frame_view(640, 480, 0x12);
    CHECK(other.w == 640 && other.h == 480 && other.aspect_w == 4 && other.aspect_h == 3);
    const sk_frame_view_t low_movie = sk_frame_view(320, 200, SK_MOVIE_MODE);
    CHECK(low_movie.w == 320 && low_movie.h == 200);
}

void TestDestinationIsCentredAndKeepsTheShape() {
    const present_frame movie = Frame(sk_frame_view(640, 480, SK_MOVIE_MODE));
    const present_frame gameplay = Frame(sk_frame_view(320, 200, 0x13));
    const int sizes[][2] = {{640, 480},   {800, 600},   {1024, 768},  {1280, 960}, {1600, 1200}, {1920, 1080},
                            {2560, 1440}, {3840, 2160}, {1184, 868},  {900, 1400}, {333, 777},   {2560, 1080}};
    for (const auto& size : sizes) {
        present_rect r;
        present_fit(size[0], size[1], &movie, 0, 0, &r);
        CHECK(Symmetric(r, size[0], size[1]));
        CHECK(std::fabs(Shape(r) - 576.0 / 320.0) < 0.02);
        CHECK(r.right - r.left == size[0] || r.bottom - r.top == size[1]); // as large as the window allows
        present_fit(size[0], size[1], &gameplay, 0, 0, &r);
        CHECK(Symmetric(r, size[0], size[1]));
        CHECK(std::fabs(Shape(r) - 4.0 / 3.0) < 0.02);
        CHECK(r.right - r.left == size[0] || r.bottom - r.top == size[1]);
        present_fit(size[0], size[1], &movie, 0, 1, &r);
        CHECK(r.left == 0 && r.top == 0 && r.right == size[0] && r.bottom == size[1]);
    }
    present_rect r;
    present_fit(1920, 1080, &gameplay, 0, 0, &r);
    CHECK(r.left == 240 && r.right == 1680 && r.top == 0 && r.bottom == 1080); // pillarbox
    present_fit(1280, 960, &movie, 0, 0, &r);
    CHECK(r.left == 0 && r.right == 1280 && r.top == 124 && r.bottom == 835); // letterbox, both bars 124-125 rows
}

void TestIntegerScalingIsWholeMultiples() {
    const present_frame gameplay = Frame(sk_frame_view(320, 200, 0x13));
    present_rect r;
    present_fit(1920, 1080, &gameplay, 1, 0, &r);
    CHECK(r.right - r.left == 1600 && r.bottom - r.top == 1000 && r.left == 160 && r.top == 40);
    present_fit(3840, 2160, &gameplay, 1, 1, &r); // integer wins over Stretch
    CHECK(r.right - r.left == 3200 && r.bottom - r.top == 2000);
    present_fit(300, 180, &gameplay, 1, 0, &r); // smaller than one multiple: fitted, never cut
    CHECK(r.right <= 300 && r.bottom <= 180 && Symmetric(r, 300, 180));
}

void TestTransitionsAndResizeFollowTheFrame() {
    const present_frame gameplay = Frame(sk_frame_view(320, 200, 0x13));
    const present_frame movie = Frame(sk_frame_view(640, 480, SK_MOVIE_MODE));
    present_rect a, b, c;
    present_fit(1600, 1200, &gameplay, 0, 0, &a);
    present_fit(1600, 1200, &movie, 0, 0, &b);
    present_fit(1600, 1200, &gameplay, 0, 0, &c);
    CHECK(std::memcmp(&a, &c, sizeof a) == 0);   // back to gameplay, the same place
    CHECK(b.top > 0 && b.left == 0);             // the movie letterboxed in a 4:3 window
    CHECK(a.top == 0 && a.left == 0);            // gameplay fills it
    for (int w = 400; w <= 4000; w += 397) {
        present_rect r;
        present_fit(w, 1000, &movie, 0, 0, &r);
        CHECK(Symmetric(r, w, 1000));
    }
}

void TestMouseReachesTheGuestThroughTheView() {
    const sk_frame_view_t view = sk_frame_view(640, 480, SK_MOVIE_MODE);
    const present_frame movie = Frame(view);
    present_rect r;
    present_fit(1920, 1080, &movie, 0, 0, &r);
    int fx = 0, fy = 0;
    present_to_frame(&r, movie.w, movie.h, (r.left + r.right) / 2, (r.top + r.bottom) / 2, &fx, &fy);
    CHECK(std::abs(fx - 288) <= 1 && std::abs(fy - 160) <= 1);
    CHECK(fx + view.x >= 319 && fx + view.x <= 321 && fy + view.y >= 174 && fy + view.y <= 176);
    present_to_frame(&r, movie.w, movie.h, 0, 0, &fx, &fy); // in the bars: held to the picture's edge
    CHECK(fx == 0 && fy == 0);
    present_to_frame(&r, movie.w, movie.h, 5000, 5000, &fx, &fy);
    CHECK(fx == movie.w - 1 && fy == movie.h - 1);
    const present_frame gameplay = Frame(sk_frame_view(320, 200, 0x13));
    present_fit(1920, 1080, &gameplay, 0, 0, &r);
    present_to_frame(&r, 320, 200, r.right - 1, r.bottom - 1, &fx, &fy);
    CHECK(fx == 319 && fy == 199);
}

void TestSaveMenuScroll() {
    static uint32_t thumbnails[3];
    const auto read = [](uint32_t* pixels, int, int, int* w, int* h) {
        *w = 3;
        *h = 1;
        std::memcpy(pixels, thumbnails, sizeof thumbnails);
        return 1;
    };
    uint32_t pixels[3]{};
    sk_menu_rows rows{};
    int w = 0, h = 0;
    auto capture = [&] { return menu_hd::read_frame(read, pixels, 3, 1, &w, &h, rows); };
    sk_menu_reset_rows();
    CHECK(capture() && rows.first == -1);
    CHECK(!sk_menu_begin_present());
    const sk_menu_rows pages[] = {
        {0, -1, 0, 0, {"one", "two", "three"}},
        {1, -1, 0, 0, {"two", "three", ""}},
        {2, -1, 0, 0, {"three", "", ""}},
    };
    int previous = -1;
    for (int first : {0, 1, 2, 1, 0}) {
        sk_menu_stage_rows(&pages[first]);
        CHECK(capture() && rows.first == previous);
        CHECK(sk_menu_begin_present());
        for (int i = 0; i < 3; ++i) {
            thumbnails[i] = first + i < 3 ? static_cast<uint32_t>(first + i + 1) : 0;
            CHECK(!capture());
            CHECK(rows.first == previous);
        }
        sk_menu_end_present();
        CHECK(capture() && rows.first == first);
        for (int i = 0; i < 3; ++i) {
            CHECK(std::strcmp(rows.names[i], pages[first].names[i]) == 0);
            CHECK(pixels[i] == thumbnails[i]);
        }
        previous = first;
    }
    sk_menu_stage_rows(&pages[1]);
    sk_menu_reset_rows();
    CHECK(!sk_menu_begin_present());
    CHECK(capture() && rows.first == -1);
}

void TestDialogueCaptions() {
    static gs_frame frame;
    gs_reset();
    std::vector<uint8_t> pixels(GS_PIXELS, 12);
    uint8_t shade[256]{};
    shade[12] = 3;
    const uint8_t mask[7] = {0, 31, 4, 4, 4, 4, 0};
    auto draw = [&](int x, int y, uint8_t code, uint8_t ink) {
        gs_caption_record(x, y, code, ink, mask, shade, pixels.data());
        for (int j = 0; j < 7; ++j)
            for (int i = 0; i < 6; ++i)
                pixels[(y + 1 + j) * GS_W + x + i] = (mask[j] & (1 << i)) ? ink : 3;
    };
    gs_caption_record(-1, 0, 'T', 80, mask, shade, pixels.data());
    gs_caption_record(315, 192, 'T', 80, mask, shade, pixels.data());
    draw(8, 176, 'T', 80);
    draw(8, 185, 0x82, 64);
    gs_present(pixels.data());
    CHECK(gs_acquire(&frame, 0));
    CHECK(frame.caption.count == 2);
    CHECK(frame.caption.glyphs[0].shade[1][0] == 3);
    CHECK(frame.presented[178 * GS_W + 8] == 80);
    uint32_t palette[256]{}, characters[256]{};
    palette[80] = 0xff2020;
    palette[64] = 0xffffb0;
    dialogue_picture picture;
    for (const char* lang : {"en", "fr", "de", "pt-BR"}) {
        for (int i = 0; i < 256; ++i) characters[i] = sk_l10n_decode(lang, static_cast<unsigned char>(i));
        picture.prepare(frame.caption, pixels.data(), palette, characters);
        CHECK(picture.caption == &frame.caption);
        CHECK(frame.caption.glyphs[0].replacement == 'T');
        CHECK(frame.caption.glyphs[1].replacement == (std::strcmp(lang, "en") ? 0xe9u : 0u));
    }
    ImGuiContext* context = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    for (int width : {640, 960, 1440}) {
        const int height = width * 3 / 4;
        io.DisplaySize = {static_cast<float>(width + 100), static_cast<float>(height)};
        picture.area.area_w = width;
        picture.area.area_h = height;
        picture.area.area_x = 50;
        ImGui::NewFrame();
        ImDrawList* list = ImGui::GetBackgroundDrawList();
        picture.draw(list);
        int red = 0, cream = 0;
        for (const auto& v : list->VtxBuffer) {
            if (v.col == IM_COL32(255, 32, 32, 255) && v.pos.y < height * 0.925f) ++red;
            if (v.col == IM_COL32(255, 255, 176, 255) && v.pos.y > height * 0.925f) ++cream;
            CHECK(v.pos.x > 50 && v.pos.x < 50 + width * 0.05f);
        }
        CHECK(red > 0 && cream > 0);
        ImGui::Render();
    }
    ImGui::DestroyContext(context);
    pixels[178 * GS_W + 8] = 99;
    picture.prepare(frame.caption, pixels.data(), palette, characters);
    CHECK(!frame.caption.glyphs[0].replacement && frame.caption.glyphs[1].replacement);
    gs_release(&frame);
    gs_present(pixels.data());
    CHECK(gs_acquire(&frame, 0));
    picture.prepare(frame.caption, pixels.data(), palette, characters);
    CHECK(!picture.caption && frame.caption.count == 0);
    gs_release(&frame);
    gs_reset();
}

void TestGameMenuArt() {
    char name[257]{};
    for (const char* typed : {"", "t", "te", "tes", "test", "teste", "test", "tes", "te", "t", ""}) {
        const int capacity = static_cast<int>(std::strlen(typed)) + 1;
        CHECK(sk_menu_copy_name(name, typed, capacity));
        CHECK(!std::strcmp(name, typed));
        CHECK(!*name || menu_hd::drawable(name));
    }
    CHECK(!sk_menu_copy_name(name, "x", 0));
    CHECK(!sk_menu_copy_name(name, "x", 257));
    ImGuiContext* context = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    io.Fonts->AddFontDefault();
    std::vector<uint32_t> pixels(GS_PIXELS);
    for (const char* language : {"en", "pt-BR", "fr", "de"}) {
        std::string data, error;
        std::vector<sk::BookRecord> records;
        CHECK(sk::EmbeddedTranslation(std::string(language) + ".book.txt", &data));
        CHECK(sk::ParseBookPack(data, &records, &error));
        if (!std::strcmp(language, "de")) CHECK(sk::CorrectGermanWords(&records) > 0);
        if (!std::strcmp(language, "fr")) CHECK(sk::CorrectFrenchWords(&records) > 0);
        const auto pages = menu_hd::layouts(records);
        if (!std::strcmp(language, "de")) {
            int back = 0;
            for (const int id : {1, 12})
                for (const auto& button : *menu_hd::page_for(pages, id)) {
                    CHECK(button.text.find("Yur") == std::string::npos);
                    back += button.text == "Zur\xC3\xBC" "ck";
                }
            CHECK(back == 2);
        }
        CHECK(!menu_hd::page_for(pages, 0));
        CHECK(!menu_hd::page_for(pages, 26));
        CHECK(menu_hd::page_for(pages, 23) == menu_hd::page_for(pages, 12));
        const int ids[] = {27, 1, 10, 11, 12, 13, 14, 16};
        const size_t counts[] = {3, 6, 10, 10, 18, 3, 3, 11};
        for (size_t i = 0; i < 8; ++i) {
            menu_picture pic;
            pic.page = menu_hd::page_for(pages, ids[i]);
            CHECK(pic.page && pic.page->size() == counts[i]);
            if (!pic.page || pic.page->empty()) continue;
            if (ids[i] == 27) {
                const auto& first = pic.page->front();
                CHECK(first.x == 104 && first.y == 33 && first.w == 112 && first.h == 32);
                if (!std::strcmp(language, "pt-BR")) CHECK(first.text == "Novo Jogo");
            }
            std::fill(pixels.begin(), pixels.end(), 0);
            CHECK(menu_hd::visible_page(pages, ids[i], 1, pixels.data()) == 0);
            for (const auto& b : *pic.page) {
                CHECK(b.x >= 0 && b.x + b.w <= GS_W && b.y >= 0 && b.y + b.h <= GS_H);
                if (!b.text.empty() && b.w > 24) CHECK(menu_hd::drawable(b.text));
                for (int y : {b.y, b.y + b.h - 1})
                    for (int x = b.x + 3; x < b.x + b.w - 3; ++x)
                        pixels[y * GS_W + x] = &b == &pic.page->front() ? 0xffc540 : 0xa59d77;
            }
            pic.pixels = pixels.data();
            CHECK(menu_hd::visible_page(pages, ids[i], 0, pic.pixels) == ids[i]);
            if (ids[i] == 1) {
                for (int next : {10, 11, 12, 13, 14, 26})
                    CHECK(menu_hd::visible_page(pages, next, 1, pic.pixels) == 1);
            } else {
                CHECK(menu_hd::visible_page(pages, 1, ids[i], pic.pixels) == ids[i]);
            }
            if (ids[i] == 16) {
                CHECK(pic.page->back().x == 104 && pic.page->back().y == 84);
                CHECK(menu_hd::visible_page(pages, 10, 16, pic.pixels) == 16);
            }
            if (ids[i] == 10) CHECK(menu_hd::visible_page(pages, 16, 10, pic.pixels) == 10);
            pic.values[0] = 5;
            pic.values[1] = 4;
            pic.values[2] = 9;
            pic.cursor.x = 240;
            pic.cursor.y = 130;
            pic.cursor.w = pic.cursor.h = 15;
            pic.cursor.align(0, 0, 240.5, 130.75);
            pic.cursor.mask[0] = 7;
            const float scale = i % 3 == 0 ? 1.f : i % 3 == 1 ? 1.5f : 2.25f;
            io.DisplaySize = {1280 * scale, 960 * scale};
            pic.area.area_w = static_cast<int>(io.DisplaySize.x);
            pic.area.area_h = static_cast<int>(io.DisplaySize.y);
            ImGui::NewFrame();
            ImDrawList* list = ImGui::GetBackgroundDrawList();
            const bool slots = menu_hd::has_slots(ids[i]);
            const uint64_t textures[] = {41, 0, 43};
            if (slots) {
                pic.rows[0].name = "teste";
                pic.rows[1].name = "sem rota";
                pic.rows[2].name = "key nao vai";
                if (ids[i] == 10) pic.rows[2].caret = 3;
            }
            pic.draw(list, textures);
            if (slots) {
                int images = 0, letters[3]{};
                for (const auto& cmd : list->CmdBuffer)
                    if (cmd.TexRef._TexID == 41 || cmd.TexRef._TexID == 43) ++images;
                CHECK(images == 2);
                for (const auto& vertex : list->VtxBuffer) {
                    const float x = vertex.pos.x / (4 * scale), y = vertex.pos.y / (4.8f * scale);
                    for (int row = 0; row < 3; ++row)
                        if (x > 17 && x < 66 && y > 65 + row * 41 && y < 90 + row * 41) ++letters[row];
                }
                for (int n : letters) CHECK(n > 20);
            }
            bool tip = false, heel = false, end = false;
            constexpr float arrowSize = 15.f * 0.875f;
            for (const auto& vertex : list->VtxBuffer) {
                if (vertex.col != IM_COL32(199, 146, 53, 255)) continue;
                const float dx = vertex.pos.x - pic.cursor.tip_x * 4 * scale;
                const float dy = vertex.pos.y - pic.cursor.tip_y * 4.8f * scale;
                // Filled edges can move inward a few pixels at acute corners.
                tip |= std::abs(dx) < 3 && std::abs(dy) < 3;
                heel |= std::abs(dx - arrowSize * 4 * scale) < 2;
                end |= std::abs(dy - arrowSize * 4.8f * scale) < 2;
            }
            CHECK(tip && heel && end);
            ImGui::Render();
            CHECK(ImGui::GetDrawData()->TotalVtxCount > 100);
        }
    }
    for (int value = 0; value <= 9; ++value) CHECK(menu_hd::drawable(std::to_string(value)));
    for (int c = 32; c <= 126; ++c) CHECK(menu_hd::drawable(std::string(1, static_cast<char>(c))));
    CHECK(!menu_hd::drawable("\x01"));
    ImGui::DestroyContext(context);
}

void TestGameMenuCursor() {
    gs_reset();
    gs_cursor_state state{};
    state.visible = 1;
    state.x = 80;
    state.y = 35;
    for (int i = 0; i < 15; ++i) state.canvas[(10 + i) * GS_CURSOR_SIZE + 10 + i] = 7;
    gs_cursor_update(&state);
    gs_overlay overlay{};
    CHECK(gs_overlay_acquire(&overlay) == 1);
    uint32_t palette[GS_LUT]{};
    palette[7] = 0xffca70;
    std::vector<uint32_t> pixels(GS_PIXELS);
    menu_hd::Cursor cursor;
    for (int x : {80, 122}) {
        std::fill(pixels.begin(), pixels.end(), 0);
        for (int i = 0; i < 15; ++i) pixels[(35 + i) * GS_W + x + i] = palette[7];
        CHECK(menu_hd::locate(cursor, overlay.cmds[0], palette, pixels.data()));
        CHECK(cursor.x == x && cursor.y == 35 && cursor.w == 15 && cursor.h == 15);
        CHECK(cursor.matches(palette, pixels.data()));
        cursor.align(1, 1, x + 1.75, 36.25);
        CHECK(cursor.tip_x == x + 1.75f && cursor.tip_y == 36.25f);
        cursor.align(1, 1, 10, 199);
        CHECK(cursor.tip_x == x + 1 && cursor.tip_y == 36);
        pixels[35 * GS_W + x] = 0;
        CHECK(!cursor.matches(palette, pixels.data()));
        CHECK(!menu_hd::locate(cursor, overlay.cmds[0], palette, pixels.data()) && !cursor.w);
    }
    gs_overlay_release(&overlay);
    state.x = GS_W - 1;
    state.y = GS_H - 1;
    gs_cursor_update(&state);
    CHECK(gs_overlay_acquire(&overlay) == 1);
    pixels.back() = palette[7];
    CHECK(menu_hd::locate(cursor, overlay.cmds[0], palette, pixels.data()));
    CHECK(cursor.x == GS_W - 1 && cursor.y == GS_H - 1);
    gs_overlay_release(&overlay);
    gs_reset();
}

void TestDisplayArithmetic() {
    CHECK(SK_WINDOW_SIZE_COUNT == 9);
    const char* wanted[] = {"640x480", "800x600", "1024x768", "1280x960", "1600x1200", "1920x1080", "2560x1440", "3840x2160"};
    for (const char* key : wanted) {
        const int i = sk_window_size_index(key);
        CHECK(i > 0 && std::strcmp(sk_window_sizes[i].key, key) == 0);
        int w = 0, h = 0;
        CHECK(sk_parse_size(key, &w, &h) && w == sk_window_sizes[i].width && h == sk_window_sizes[i].height);
    }
    CHECK(sk_window_size_index("auto") == 0 && sk_window_size_index("bogus") == 0);
    int w = 0, h = 0;
    CHECK(!sk_parse_size("auto", &w, &h) && !sk_parse_size("10x10", &w, &h) && !sk_parse_size("800x600x", &w, &h));
    const sk_size_t fitted = sk_fit_window({3840, 2160}, 16, 39, 1920, 1040);
    CHECK(fitted.width <= 1904 && fitted.height <= 1001);
    CHECK(sk_monitor_index(2, 3) == 1 && sk_monitor_index(0, 3) == 0 && sk_monitor_index(5, 3) == 0);
}

void TestMovieUnwidenIsExact() {
    std::vector<uint32_t> source(SK_MOVIE_SRC_W * SK_MOVIE_SRC_H), widened(576 * SK_MOVIE_SRC_H), back(source.size());
    for (size_t i = 0; i < source.size(); ++i) source[i] = static_cast<uint32_t>(i * 2654435761u) & 0xFFFFFF;
    for (int y = 0; y < SK_MOVIE_SRC_H; ++y)
        for (int x = 0; x < 576; ++x) {
            const int c = std::min(x - x / 4, SK_MOVIE_SRC_W - 1);
            widened[static_cast<size_t>(y) * 576 + x] = source[static_cast<size_t>(y) * SK_MOVIE_SRC_W + c];
        }
    sk_movie_unwiden(widened.data(), 576, back.data());
    CHECK(back == source); // the player's nearest-neighbour widening is undone without loss
    CHECK(SK_VIDEO_BLOCK == 8);
    sk_video_constants_t c;
    sk_video_constants(&c, 432, 320, 1, 10, 20, 864, 640);
    CHECK(c.src[0] == 432 && c.src[1] == 320 && c.src[2] == 1 && c.video[2] == 864.0f && c.video[1] == 20.0f);
    CHECK(c.deblock[0] < c.deblock[1] && c.deblock[2] < c.deblock[3] && c.tune[0] < c.tune[1]);
}

void TestRenderResolutionsAreTheScenesSizes() {
    CHECK(SK_COUNT_OF(sk_render_resolutions) == PRESENT_SCENE_SIZES);
    for (int i = 0; i < PRESENT_SCENE_SIZES; ++i) {
        CHECK(std::strcmp(sk_render_resolutions[i].key, present_scene_sizes[i].key) == 0);
        CHECK(present_scene_size_index(sk_render_resolutions[i].key) == i);
        CHECK(present_scene_sizes[i].width * 3 == present_scene_sizes[i].height * 4); // always 4:3
    }
    CHECK(std::strcmp(sk_renderers[0].key, "original") == 0 && std::strcmp(sk_renderers[1].key, "enhanced") == 0);
}

void TestFrameCounterCountsPresentedFrames() {
    fps_counter_t c;
    fps_counter_init(&c, 1000, 0);
    int ready = 0;
    for (int i = 1; i <= 60; ++i) ready |= fps_counter_present(&c, i * 1000 / 60);
    CHECK(ready && std::fabs(c.fps - 60.0) < 0.5);
    CHECK(!fps_counter_idle(&c, 1500));
    CHECK(fps_counter_idle(&c, 4000) && c.fps == 0.0);
    char text[32];
    fps_counter_text(59.94, text, sizeof text);
    CHECK(std::strcmp(text, "FPS: 59.9") == 0);
}

void TestCounterBoxFollowsTheWindowNotTheGame() {
    // Laid out in the window's own pixels: the guest's 320x200 or 640x480 never enters the arithmetic.
    for (float view_w : {640.0f, 1280.0f, 1920.0f, 3840.0f}) {
        for (float dpi : {1.0f, 1.5f, 2.25f}) {
            const float em = 13.0f * dpi;
            dml_counter_t c;
            dml_counter_layout(view_w, em, em * 5.0f, em, &c);
            CHECK(c.box.x >= 0.0f && c.box.x + c.box.w <= view_w - em + 0.01f && c.box.y == em);
            CHECK(c.box.h > em && c.rounding == em * 0.5f);
        }
    }
    dml_counter_t small, large;
    dml_counter_layout(1920.0f, 13.0f, 65.0f, 13.0f, &small);
    dml_counter_layout(1920.0f, 13.0f * 2.25f, 65.0f * 2.25f, 13.0f * 2.25f, &large);
    CHECK(std::fabs(large.box.h / small.box.h - 2.25f) < 0.01f); // DPI scales it, the game's pixels do not
}

void TestHotkeys() {
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F11, 0, 0) == SK_KEY_FULLSCREEN);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F11, 1, 0) == SK_KEY_DROP);
    CHECK(sk_key_policy(SK_MSG_KEYUP, SK_VK_F11, 0, 0) == SK_KEY_DROP);
    CHECK(sk_key_policy(SK_MSG_SYSKEYDOWN, SK_VK_RETURN, 0, 1) == SK_KEY_FULLSCREEN);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_RETURN, 0, 0) == SK_KEY_TO_GAME);
    CHECK(sk_key_policy(SK_MSG_SYSKEYDOWN, SK_VK_F10, 0, 0) == SK_KEY_MENU);
    CHECK(sk_key_policy(SK_MSG_SYSKEYUP, SK_VK_F10, 0, 0) == SK_KEY_DROP);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F6, 0, 0) == SK_KEY_FRAME_COUNTER);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F9, 0, 0) == SK_KEY_VIVID);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F12, 0, 0) == SK_KEY_NEXT_FILTER);
    CHECK(sk_key_policy(SK_MSG_SYSKEYDOWN, SK_VK_F8, 0, 1) == SK_KEY_SCENE_CAPTURE);
    CHECK(sk_key_policy(SK_MSG_SYSKEYDOWN, SK_VK_F8, 1, 1) == SK_KEY_DROP);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F8, 0, 0) == SK_KEY_TO_GAME); // F8 alone stays the game's
    CHECK(sk_key_policy(SK_MSG_SYSKEYDOWN, SK_VK_F4, 0, 1) == SK_KEY_SYSTEM);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F1, 0, 0) == SK_KEY_MAP);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, SK_VK_F1, 1, 0) == SK_KEY_DROP);
    CHECK(sk_key_policy(SK_MSG_KEYUP, SK_VK_F1, 0, 0) == SK_KEY_DROP);
    CHECK(!sk_key_passes_menu(SK_KEY_MAP));
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, 0x72 /* F3 */, 0, 0) == SK_KEY_TO_GAME);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, 0x20 /* Space */, 0, 0) == SK_KEY_TO_GAME);
    CHECK(sk_key_policy(SK_MSG_KEYDOWN, 0x26 /* Up */, 0, 0) == SK_KEY_TO_GAME);
    CHECK(sk_key_passes_menu(SK_KEY_FULLSCREEN) && sk_key_passes_menu(SK_KEY_SYSTEM));
    CHECK(!sk_key_passes_menu(SK_KEY_MENU) && !sk_key_passes_menu(SK_KEY_TO_GAME) && !sk_key_passes_menu(SK_KEY_DROP));
    char label[32];
    sk_hotkey_label(SK_KEY_FULLSCREEN, label, sizeof label);
    CHECK(std::strcmp(label, "F11, Alt+Enter") == 0);
    sk_hotkey_label(SK_KEY_NEXT_FILTER, label, sizeof label);
    CHECK(std::strcmp(label, "F12") == 0);
    sk_hotkey_label(SK_KEY_VIVID, label, sizeof label);
    CHECK(std::strcmp(label, "F9") == 0);
    sk_hotkey_label(SK_KEY_FRAME_COUNTER, label, sizeof label);
    CHECK(std::strcmp(label, "F6") == 0);
    sk_hotkey_label(SK_KEY_SCENE_CAPTURE, label, sizeof label);
    CHECK(std::strcmp(label, "Alt+F8") == 0);
    sk_hotkey_label(SK_KEY_MAP, label, sizeof label);
    CHECK(std::strcmp(label, "F1") == 0);
    sk_hotkey_label(SK_KEY_TO_GAME, label, sizeof label);
    CHECK(label[0] == 0);
    char tiny[6];
    CHECK(sk_hotkey_label(SK_KEY_FULLSCREEN, tiny, sizeof tiny) < (int)sizeof tiny);
}

// Every row of the menu stays reachable at 100%, 150% and 225%: the panel never leaves the view, and when the rows do not all
// fit its body scrolls (the selected row is scrolled into view) while the header and the footer stay.
void TestMenuFitsOrScrolls() {
    sm_state_t s{};
    sm_values_t v{};
    sm_row_t rows[SM_ROWS_MAX];
    sm_open(&s);
    const int count = sm_rows(&s, &v, rows, SM_ROWS_MAX);
    CHECK(count == SM_ITEM_COUNT + 4 && count <= SM_ROWS_MAX && count <= DML_HITS_MAX);
    for (const float view_w : {640.0f, 800.0f, 1280.0f, 1920.0f, 3840.0f}) {
        const float view_h = view_w * 0.75f;
        for (const float dpi : {1.0f, 1.5f, 2.25f}) {
            const float em = 13.0f * dpi;
            dml_params_t p{};
            p.view_w = view_w;
            p.view_h = view_h;
            p.em = em;
            p.pad = em * 0.8f;
            p.panel_w = em * 30.0f;
            p.body_h = em * 1.9f * static_cast<float>(count);
            p.footer_h = em * 3.0f;
            dml_layout_t l;
            dml_layout(&p, &l);
            const float margin = dml_margin(view_w, view_h, em);
            CHECK(l.panel.y >= margin - 0.01f && l.panel.y + l.panel.h <= view_h - margin + 0.01f);
            CHECK(l.body.h <= p.body_h + 0.01f && (l.scrolls != 0) == (l.body.h < p.body_h - 0.01f));
            CHECK(dml_inside(&l.close, &l.panel) && dml_inside(&l.footer, &l.panel));
        }
    }
}

void TestSettingsMenu() {
    sm_state_t s{};
    sm_values_t v{};
    v.vsync = 1;
    sm_row_t rows[SM_ROWS_MAX];
    CHECK(sm_key(&s, &v, 0x26, 1, 0) == SM_NOTHING); // closed: not the menu's
    sm_open(&s);
    const int n = sm_rows(&s, &v, rows, SM_ROWS_MAX);
    int items = 0;
    for (int i = 0; i < n; ++i) items += rows[i].kind == SM_ROW_ITEM;
    CHECK(items == SM_ITEM_COUNT);
    CHECK(std::strcmp(rows[1].value, "Windowed") == 0 && rows[1].selected);
    CHECK(sm_key(&s, &v, 0x28, 1, 0) == SM_NOTHING && s.cursor == SM_PRESENTATION);
    s.cursor = SM_FILTER;
    CHECK(sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.filter == PRESENT_BILINEAR);
    CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.filter == PRESENT_NEAREST);
    CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.filter == PRESENT_SHARP);
    s.cursor = SM_RENDERER;
    CHECK(v.renderer == 0 && sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.renderer == 1);
    CHECK(sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.renderer == 0);
    s.cursor = SM_RENDER_RESOLUTION;
    CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.render_resolution == SK_COUNT_OF(sk_render_resolutions) - 1);
    CHECK(sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.render_resolution == 0);
    CHECK(sm_click(&s, &v, SM_INTEGER) == SM_CHANGED && v.integer == 1 && s.cursor == SM_INTEGER);
    CHECK(sm_click(&s, &v, SM_FRAME_COUNTER) == SM_CHANGED && v.frame_counter == 1);
    CHECK(sm_click(&s, &v, SM_FPS_TITLE) == SM_CHANGED && v.fps_title == 1);
    CHECK(sm_click(&s, &v, SM_RESOLUTION_TITLE) == SM_CHANGED && v.resolution_title == 1);
    {
        // The language is chosen in the launcher only: Gameplay opens with the frame rate row and no row is named Language.
        int count = sm_rows(&s, &v, rows, SM_ROWS_MAX), gameplay = -1, language_rows = 0;
        for (int i = 0; i < count; ++i) {
            if (rows[i].kind == SM_ROW_SECTION && std::strcmp(rows[i].text, "Gameplay") == 0) gameplay = i;
            if (std::strcmp(rows[i].text, "Language") == 0) ++language_rows;
        }
        CHECK(gameplay >= 0 && rows[gameplay + 1].item == SM_FPS_TITLE && language_rows == 0);
        s.cursor = SM_VIDEO;
        CHECK(sm_key(&s, &v, 0x28, 1, 0) == SM_NOTHING && s.cursor == SM_FPS_TITLE);
        CHECK(sm_key(&s, &v, 0x26, 1, 0) == SM_NOTHING && s.cursor == SM_VIDEO);
    }
    CHECK(sm_click(&s, &v, SM_SKIP_DIALOGUE) == SM_CHANGED && v.skip_dialogue == 1);
    s.cursor = SM_SKIP_DIALOGUE;
    CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.skip_dialogue == 0);
    CHECK(sm_click(&s, &v, SM_VIDEO_SUBTITLES) == SM_CHANGED && v.video_subtitles == 1 && v.skip_dialogue == 0);
    s.cursor = SM_VIDEO_SUBTITLES;
    CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.video_subtitles == 0);
    v.video_subtitles = 1;
    {
        // Original FM (OPL3) follows Video Subtitles, Off or On, and steps with a click, Enter and Left or Right alone.
        v.original_fm = 1;
        int count = sm_rows(&s, &v, rows, SM_ROWS_MAX), subtitles = -1, fm = -1;
        for (int i = 0; i < count; ++i) {
            if (rows[i].item == SM_VIDEO_SUBTITLES) subtitles = i;
            if (rows[i].item == SM_ORIGINAL_FM) fm = i;
        }
        CHECK(subtitles >= 0 && fm == subtitles + 1 && std::strcmp(rows[fm].text, "Original FM (OPL3)") == 0 &&
              std::strcmp(rows[fm].value, "On") == 0 && rows[fm].lit);
        CHECK(sm_click(&s, &v, SM_ORIGINAL_FM) == SM_CHANGED && v.original_fm == 0 && v.video_subtitles == 1);
        count = sm_rows(&s, &v, rows, SM_ROWS_MAX);
        CHECK(fm < count && std::strcmp(rows[fm].value, "Off") == 0 && !rows[fm].lit);
        s.cursor = SM_ORIGINAL_FM;
        CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.original_fm == 1);
        CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.original_fm == 0);
        CHECK(sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.original_fm == 1 && v.skip_dialogue == 0);
        v.original_fm = 0;
    }
    {
        const int count = sm_rows(&s, &v, rows, SM_ROWS_MAX);
        int gameplay = -1, skip = -1;
        for (int i = 0; i < count; ++i) {
            if (rows[i].kind == SM_ROW_SECTION && std::strcmp(rows[i].text, "Gameplay") == 0) gameplay = i;
            if (rows[i].item == SM_SKIP_DIALOGUE) skip = i;
        }
        CHECK(gameplay >= 0 && skip > gameplay && std::strcmp(rows[skip].text, "Skip Dialogue") == 0 &&
              std::strcmp(rows[skip].value, "Off") == 0 && !rows[skip].lit);
    }
    {
        // The waypoint rows follow Reveal Full Map and change nothing else.
        const sm_values_t before = v;
        CHECK(sm_click(&s, &v, SM_WAYPOINTS) == SM_CHANGED && v.waypoints == 1 && v.waypoint_route == 0);
        CHECK(sm_click(&s, &v, SM_WAYPOINT_ROUTE) == SM_CHANGED && v.waypoint_route == 1 && v.waypoints == 1);
        CHECK(v.compass == before.compass && v.minimap == before.minimap && v.reveal_map == before.reveal_map);
        const int count = sm_rows(&s, &v, rows, SM_ROWS_MAX);
        int reveal = -1, waypoints = -1, route = -1;
        for (int i = 0; i < count; ++i) {
            if (rows[i].item == SM_REVEAL_MAP) reveal = i;
            if (rows[i].item == SM_WAYPOINTS) waypoints = i;
            if (rows[i].item == SM_WAYPOINT_ROUTE) route = i;
        }
        CHECK(reveal >= 0 && waypoints == reveal + 1 && route == waypoints + 1);
        CHECK(std::strcmp(rows[waypoints].text, "Enable Waypoints") == 0 && std::strcmp(rows[waypoints].value, "On") == 0);
        CHECK(std::strcmp(rows[route].text, "Show Waypoint Route") == 0 && std::strcmp(rows[route].value, "On") == 0);
        s.cursor = SM_WAYPOINTS;
        CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.waypoints == 0 && v.waypoint_route == 1);
        s.cursor = SM_WAYPOINT_ROUTE;
        CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.waypoint_route == 0);
    }
    {
        // Show Enemy Health ends Gameplay; Cheats follows with Infinite Health, Infinite Ally Health, Unlock All Doors, Unarmed Damage, Damage
        // Multiplier and No Clip; the Controls section and its Controller row are gone.
        CHECK(v.infinite_ally_health == 0);
        CHECK(sm_click(&s, &v, SM_INFINITE_HEALTH) == SM_CHANGED && v.infinite_health == 1 && v.infinite_ally_health == 0);
        CHECK(sm_click(&s, &v, SM_UNLOCK_DOORS) == SM_CHANGED && v.unlock_doors == 1 && v.infinite_health == 1);
        CHECK(sm_click(&s, &v, SM_SHOW_ENEMY_HEALTH) == SM_CHANGED && v.show_enemy_health == 1 && v.unlock_doors == 1);
        const int count = sm_rows(&s, &v, rows, SM_ROWS_MAX);
        int health = -1, allies = -1, doors = -1, unarmed = -1, multiplier = -1, no_clip = -1, objective = -1, enemy = -1, close = -1, cheats = -1, sections = 0;
        for (int i = 0; i < count; ++i) {
            if (rows[i].kind == SM_ROW_SECTION) {
                ++sections;
                CHECK(std::strcmp(rows[i].text, "Controls") != 0);
                if (std::strcmp(rows[i].text, "Cheats") == 0) cheats = i;
            }
            CHECK(std::strcmp(rows[i].text, "Controller") != 0);
            if (rows[i].item == SM_INFINITE_HEALTH) health = i;
            if (rows[i].item == SM_INFINITE_ALLY_HEALTH) allies = i;
            if (rows[i].item == SM_UNLOCK_DOORS) doors = i;
            if (rows[i].item == SM_UNARMED_DAMAGE) unarmed = i;
            if (rows[i].item == SM_DAMAGE_MULTIPLIER) multiplier = i;
            if (rows[i].item == SM_NO_CLIP) no_clip = i;
            if (rows[i].item == SM_OBJECTIVE_TEXT) objective = i;
            if (rows[i].item == SM_SHOW_ENEMY_HEALTH) enemy = i;
            if (rows[i].item == SM_CLOSE) close = i;
        }
        CHECK(sections == 4 && enemy == objective + 1 && cheats == enemy + 1 && health == cheats + 1 && allies == health + 1 && doors == allies + 1 &&
              unarmed == doors + 1 && multiplier == unarmed + 1 && no_clip == multiplier + 1 && close == no_clip + 1);
        CHECK(count <= SM_ROWS_MAX && count == SM_ITEM_COUNT + sections);
        CHECK(std::strcmp(rows[enemy].text, "Show Enemy Health") == 0 && std::strcmp(rows[enemy].value, "On") == 0 && rows[enemy].lit);
        CHECK(std::strcmp(rows[health].text, "Infinite Health") == 0 && std::strcmp(rows[health].value, "On") == 0 && rows[health].lit);
        CHECK(std::strcmp(rows[allies].text, "Infinite Ally Health") == 0 && std::strcmp(rows[allies].value, "Off") == 0 && !rows[allies].lit &&
              rows[allies].enabled);
        // Infinite Ally Health toggles with a click, Enter and Left or Right, and Infinite Health does not follow it.
        CHECK(sm_click(&s, &v, SM_INFINITE_ALLY_HEALTH) == SM_CHANGED && v.infinite_ally_health == 1 && v.infinite_health == 1);
        sm_rows(&s, &v, rows, SM_ROWS_MAX);
        CHECK(std::strcmp(rows[allies].value, "On") == 0 && rows[allies].lit);
        s.cursor = SM_INFINITE_ALLY_HEALTH;
        CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.infinite_ally_health == 0 && v.infinite_health == 1);
        CHECK(sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.infinite_ally_health == 1);
        CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.infinite_ally_health == 0 && v.infinite_health == 1);
        CHECK(sm_click(&s, &v, SM_INFINITE_ALLY_HEALTH) == SM_CHANGED && v.infinite_ally_health == 1);
        CHECK(sm_click(&s, &v, SM_INFINITE_HEALTH) == SM_CHANGED && v.infinite_health == 0 && v.infinite_ally_health == 1);
        CHECK(sm_click(&s, &v, SM_INFINITE_HEALTH) == SM_CHANGED && v.infinite_health == 1);
        CHECK(sm_click(&s, &v, SM_INFINITE_ALLY_HEALTH) == SM_CHANGED && v.infinite_ally_health == 0);
        CHECK(std::strcmp(rows[doors].text, "Unlock All Doors") == 0 && std::strcmp(rows[doors].value, "On") == 0 && rows[doors].lit);
        CHECK(std::strcmp(rows[unarmed].text, "Unarmed Damage") == 0 && std::strcmp(rows[unarmed].value, "Off") == 0 && !rows[unarmed].lit);
        CHECK(std::strcmp(rows[multiplier].text, "Damage Multiplier") == 0 && std::strcmp(rows[multiplier].value, "1x") == 0 && !rows[multiplier].lit);
        CHECK(std::strcmp(rows[no_clip].text, "No Clip") == 0 && std::strcmp(rows[no_clip].value, "Off") == 0 && !rows[no_clip].lit && rows[no_clip].enabled);
        // No Clip is Off until chosen, toggles with a click, Enter and Left or Right, and nothing else changes with it.
        CHECK(sm_click(&s, &v, SM_NO_CLIP) == SM_CHANGED && v.no_clip == 1 && v.unarmed_damage == 0 && v.unlock_doors == 1);
        sm_rows(&s, &v, rows, SM_ROWS_MAX);
        CHECK(std::strcmp(rows[no_clip].value, "On") == 0 && rows[no_clip].lit);
        s.cursor = SM_NO_CLIP;
        CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.no_clip == 0);
        CHECK(sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.no_clip == 1);
        CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.no_clip == 0 && v.infinite_health == 1);
        // Unarmed Damage toggles with a click, Enter and Left or Right, and nothing else changes with it.
        CHECK(sm_click(&s, &v, SM_UNARMED_DAMAGE) == SM_CHANGED && v.unarmed_damage == 1 && v.damage_multiplier == 0);
        sm_rows(&s, &v, rows, SM_ROWS_MAX);
        CHECK(std::strcmp(rows[unarmed].value, "On") == 0 && rows[unarmed].lit);
        s.cursor = SM_UNARMED_DAMAGE;
        CHECK(sm_key(&s, &v, 0x0D, 1, 0) == SM_CHANGED && v.unarmed_damage == 0);
        CHECK(sm_key(&s, &v, 0x27, 1, 0) == SM_CHANGED && v.unarmed_damage == 1);
        CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.unarmed_damage == 0 && v.infinite_health == 1);
        CHECK(sm_click(&s, &v, SM_INFINITE_HEALTH) == SM_CHANGED && v.infinite_health == 0);
        s.cursor = SM_UNLOCK_DOORS;
        CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.unlock_doors == 0);
        CHECK(std::strcmp(sm_rows(&s, &v, rows, SM_ROWS_MAX) > doors ? rows[doors].value : "", "Off") == 0 && !rows[doors].lit);
        // The multiplier steps through 1x, 2x, 4x, 6x, 10x, 100x with Right, Enter and clicks, and wraps back with Left.
        static const char* const kLabels[] = {"1x", "2x", "4x", "6x", "10x", "100x"};
        s.cursor = SM_DAMAGE_MULTIPLIER;
        for (int i = 1; i < 6; ++i) {
            CHECK(sm_key(&s, &v, i % 2 ? 0x27 : 0x0D, 1, 0) == SM_CHANGED && v.damage_multiplier == i);
            sm_rows(&s, &v, rows, SM_ROWS_MAX);
            CHECK(std::strcmp(rows[multiplier].value, kLabels[i]) == 0 && rows[multiplier].lit);
        }
        CHECK(sm_click(&s, &v, SM_DAMAGE_MULTIPLIER) == SM_CHANGED && v.damage_multiplier == 0);
        CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.damage_multiplier == 5);
        CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.damage_multiplier == 4);
        v.damage_multiplier = 0;
        CHECK(sm_click(&s, &v, SM_SHOW_ENEMY_HEALTH) == SM_CHANGED && v.show_enemy_health == 0);
    }
    {
        // A row's name carries the hotkey that does the same, and only a hotkey that exists.
        static const struct {
            int item;
            const char* text;
        } kExpected[] = {{SM_DISPLAY_MODE, "Display mode (F11, Alt+Enter)"}, {SM_FILTER, "Filter (F12)"},
                         {SM_VIVID, "Vivid color (F9)"},                     {SM_FRAME_COUNTER, "Frame counter (F6)"},
                         {SM_PRESENTATION, "Presentation"},                  {SM_VSYNC, "VSync"},
                         {SM_RENDERER, "Renderer"},                          {SM_RENDER_RESOLUTION, "Render resolution"},
                         {SM_INTEGER, "Integer scaling"},                    {SM_VIDEO, "Video enhancements"},
                         {SM_SKIP_DIALOGUE, "Skip Dialogue"},                {SM_VIDEO_SUBTITLES, "Video Subtitles"},
                         {SM_ORIGINAL_FM, "Original FM (OPL3)"},
                         {SM_INFINITE_HEALTH, "Infinite Health"},            {SM_INFINITE_ALLY_HEALTH, "Infinite Ally Health"},
                         {SM_UNLOCK_DOORS, "Unlock All Doors"},              {SM_UNARMED_DAMAGE, "Unarmed Damage"},
                         {SM_DAMAGE_MULTIPLIER, "Damage Multiplier"},        {SM_NO_CLIP, "No Clip"},
                         {SM_SHOW_ENEMY_HEALTH, "Show Enemy Health"}};
        const int count = sm_rows(&s, &v, rows, SM_ROWS_MAX);
        for (const auto& expected : kExpected)
            for (int i = 0; i < count; ++i)
                if (rows[i].item == expected.item) CHECK(std::strcmp(rows[i].text, expected.text) == 0);
    }
    CHECK(sm_click(&s, &v, SM_CLOSE) == SM_CLOSED && !s.open);
    CHECK(sm_click(&s, &v, SM_VIVID) == SM_NOTHING && v.vivid == 0);
    sm_open(&s);
    CHECK(sm_key(&s, &v, 0x1B, 1, 1) == SM_NOTHING && s.open); // auto-repeat never closes it
    CHECK(sm_key(&s, &v, 0x79, 1, 0) == SM_CLOSED && !s.open);  // F10 closes it
    sm_open(&s);
    CHECK(sm_key(&s, &v, 0x1B, 1, 0) == SM_CLOSED);
    sm_rows(&s, &v, rows, SM_ROWS_MAX);
    for (int i = 0; i < n; ++i)
        if (rows[i].item == SM_FILTER) CHECK(std::strcmp(rows[i].value, sk_filters[v.filter].label) == 0);
    CHECK(std::strcmp(sk_filters[PRESENT_NEAREST].key, "nearest") == 0 && std::strcmp(sk_filters[PRESENT_BILINEAR].key, "bilinear") == 0 &&
          std::strcmp(sk_filters[PRESENT_SHARP].key, "sharp") == 0);
    CHECK(SK_COUNT_OF(sk_filters) == PRESENT_FILTERS);
}

sk_pad_output_t Step(sk_pad_state_t& s, const sk_pad_config_t& c, const sk_pad_input_t* in, double dt = 1.0 / 60.0) {
    sk_pad_output_t out;
    sk_pad_update(&s, &c, in, dt, 320, &out);
    return out;
}

bool HasKey(const sk_pad_output_t& out, int scancode, int down) {
    for (int i = 0; i < out.key_count; ++i)
        if (out.key[i].scancode == scancode && out.key[i].down == down) return true;
    return false;
}

void TestPadDefaultsAreTheRequestedLayout() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    CHECK(c.bind[SK_PAD_ACT_LEFT_CLICK] == SK_PAD_X && sk_pad_actions[SK_PAD_ACT_LEFT_CLICK].mouse_button == 1);
    CHECK(c.bind[SK_PAD_ACT_RIGHT_CLICK] == SK_PAD_A && sk_pad_actions[SK_PAD_ACT_RIGHT_CLICK].mouse_button == 2);
    CHECK(c.bind[SK_PAD_ACT_ESCAPE] == SK_PAD_START && sk_pad_actions[SK_PAD_ACT_ESCAPE].scancode == SK_SC_ESCAPE);
    CHECK(c.bind[SK_PAD_ACT_SKIP] == SK_PAD_NONE && sk_pad_actions[SK_PAD_ACT_SKIP].scancode == SK_SC_SPACE);
    CHECK(c.bind[SK_PAD_ACT_ENTER] == SK_PAD_NONE); // Enter pauses the game's speech (the yellow P)
    for (int i = 0; i < SK_PAD_ACT_COUNT; ++i) CHECK(c.bind[i] != SK_PAD_LT && c.bind[i] != SK_PAD_RT && c.bind[i] != SK_PAD_BACK);
    CHECK(sk_pad_control_from_key("lt") == SK_PAD_LT && sk_pad_control_from_key("X") == SK_PAD_X);
    CHECK(sk_pad_control_from_key("nonsense") == -1);
}

void TestSyntheticKeysNeverReachTheGame() {
    CHECK(sk_key_is_synthetic(0xC3 /* VK_GAMEPAD_A */, 0));
    CHECK(sk_key_is_synthetic(0xCB /* VK_GAMEPAD_LEFT_THUMBSTICK_UP */, 0x48));
    CHECK(sk_key_is_synthetic(0xDA, 0x20));
    CHECK(sk_key_is_synthetic(0x41 /* A */, 0)); // no scan code: the game would read E0 00
    CHECK(!sk_key_is_synthetic(0x20 /* Space */, 0x39));
    CHECK(!sk_key_is_synthetic(0x26 /* Up */, 0x48));
    CHECK(!sk_key_is_synthetic(0x0D /* Enter */, 0x1C));
}

void TestPadSticksAndDeadzones() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    sk_pad_state_t s{};
    float x, y;
    sk_pad_radial(0.2f, 0.1f, 0.24f, &x, &y);
    CHECK(x == 0.0f && y == 0.0f);
    sk_pad_radial(1.0f, 0.0f, 0.24f, &x, &y);
    CHECK(std::fabs(x - 1.0f) < 1e-5f && y == 0.0f);
    sk_pad_input_t in{};
    in.ly = -0.15f; // drift at rest
    CHECK(Step(s, c, &in).key_count == 0);
    in.ly = -1.0f; // full up: the Up arrow, one key at a time
    sk_pad_output_t out = Step(s, c, &in);
    CHECK(out.key_count == 1 && HasKey(out, SK_SC_UP, 1));
    CHECK(out.dx == 0.0 && out.dy == 0.0); // the left stick never moves the cursor
    in.ly = -0.55f; // still held above the release point
    CHECK(Step(s, c, &in).key_count == 0);
    in.lx = -0.9f;
    in.ly = -0.5f; // turn left now dominates
    out = Step(s, c, &in);
    CHECK(HasKey(out, SK_SC_UP, 0) && HasKey(out, SK_SC_LEFT, 1));
    in.lx = 0.0f;
    in.ly = 0.0f;
    CHECK(HasKey(Step(s, c, &in), SK_SC_LEFT, 0));
    in.buttons = SK_PAD_BIT_UP; // the d-pad is the arrows too
    CHECK(HasKey(Step(s, c, &in), SK_SC_UP, 1));
    in.ly = -1.0f; // stick and d-pad on the same arrow: still one press
    CHECK(Step(s, c, &in).key_count == 0);
    in.buttons = 0;
    CHECK(Step(s, c, &in).key_count == 0);
    in.ly = 0.0f;
    CHECK(HasKey(Step(s, c, &in), SK_SC_UP, 0));
}

void TestLeftStickMovesTheCursorOnlyInTheGameMenus() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    sk_pad_state_t s{};
    sk_pad_input_t in{};
    in.lx = 1.0f;
    in.menu = 1;
    sk_pad_output_t out = Step(s, c, &in);
    CHECK(out.dx > 0.0 && out.dy == 0.0 && out.key_count == 0); // a cursor, no arrow key
    const double left_only = out.dx;
    sk_pad_state_t r{};
    sk_pad_input_t right{};
    right.rx = 1.0f;
    right.menu = 1;
    CHECK(Step(r, c, &right).dx == left_only); // the right stick as before, same speed
    sk_pad_state_t both_state{};
    in.rx = 1.0f;
    CHECK(Step(both_state, c, &in).dx == left_only); // both sticks: the speed does not add up
    in.rx = -1.0f;
    CHECK(std::fabs(Step(both_state, c, &in).dx) == left_only); // opposed or not, never the sum
    sk_pad_state_t g{};
    in = {};
    in.lx = 1.0f; // gameplay: the arrows, never the cursor
    out = Step(g, c, &in);
    CHECK(out.dx == 0.0 && HasKey(out, SK_SC_RIGHT, 1));
    in.rx = 1.0f;
    CHECK(Step(g, c, &in).dx > 0.0); // the right stick still moves it in gameplay
}

void TestLeavingAMenuDoesNotStepWithTheStickStillHeld() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    sk_pad_state_t s{};
    sk_pad_input_t in{};
    in.ly = -1.0f;
    in.menu = 1;
    CHECK(Step(s, c, &in).key_count == 0);
    in.menu = 0; // the menu closed under a held stick
    CHECK(Step(s, c, &in).key_count == 0);
    in.ly = 0.0f;
    CHECK(Step(s, c, &in).key_count == 0);
    in.ly = -1.0f;
    CHECK(HasKey(Step(s, c, &in), SK_SC_UP, 1)); // let go once: it steers again
}

void TestBNoLongerSkipsMovies() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    sk_pad_state_t s{};
    sk_pad_input_t in{};
    in.buttons = SK_PAD_BIT_START;
    CHECK(HasKey(Step(s, c, &in), SK_SC_ESCAPE, 1)); // Start is still the game's Esc
    in.buttons = 0;
    CHECK(HasKey(Step(s, c, &in), SK_SC_ESCAPE, 0));
    in.buttons = SK_PAD_BIT_B; // B has no game action by default: it sends nothing, in a movie or not
    CHECK(Step(s, c, &in).key_count == 0);
    sk_pad_config_t bound = c;
    bound.bind[SK_PAD_ACT_LEFT_CLICK] = SK_PAD_B;
    sk_pad_state_t b{};
    const sk_pad_output_t out = Step(b, bound, &in);
    CHECK(out.mouse_buttons == 1 && !HasKey(out, SK_SC_ESCAPE, 1)); // a bound B is only what it is bound to
}

void TestPadTriggersAndButtons() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    sk_pad_state_t s{};
    sk_pad_input_t in{};
    in.lt = 1.0f;
    in.rt = 1.0f; // no default function
    CHECK(Step(s, c, &in).mouse_buttons == 0 && s.actions == 0);
    in = {};
    in.buttons = SK_PAD_BIT_X;
    CHECK(Step(s, c, &in).mouse_buttons == 1);
    in.buttons = SK_PAD_BIT_X | SK_PAD_BIT_A; // independent buttons
    CHECK(Step(s, c, &in).mouse_buttons == 3);
    in.buttons = SK_PAD_BIT_A;
    CHECK(Step(s, c, &in).mouse_buttons == 2);
    in.buttons = SK_PAD_BIT_START;
    sk_pad_output_t out = Step(s, c, &in);
    CHECK(out.mouse_buttons == 0 && out.key_count == 1 && HasKey(out, SK_SC_ESCAPE, 1));
    in.buttons = 0;
    CHECK(HasKey(Step(s, c, &in), SK_SC_ESCAPE, 0));
    in.buttons = SK_PAD_BIT_B | SK_PAD_BIT_Y | SK_PAD_BIT_BACK; // unbound
    out = Step(s, c, &in);
    CHECK(out.key_count == 0 && out.mouse_buttons == 0);
    c.bind[SK_PAD_ACT_SKIP] = SK_PAD_Y; // Space only when the player binds it
    out = Step(s, c, &in);
    CHECK(out.key_count == 1 && HasKey(out, SK_SC_SPACE, 1));
    in = {};
    CHECK(HasKey(Step(s, c, &in), SK_SC_SPACE, 0));
    c.bind[SK_PAD_ACT_LEFT_CLICK] = SK_PAD_LT; // a trigger bound: threshold and hysteresis
    in.lt = 0.29f;
    CHECK(Step(s, c, &in).mouse_buttons == 0);
    in.lt = 0.35f;
    CHECK(Step(s, c, &in).mouse_buttons == 1);
    in.lt = 0.25f;
    CHECK(Step(s, c, &in).mouse_buttons == 1);
    in.lt = 0.15f;
    CHECK(Step(s, c, &in).mouse_buttons == 0);
}

void TestPadLetsGoOnFocusLossAndDisconnect() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    sk_pad_state_t s{};
    sk_pad_input_t in{};
    in.ly = -1.0f;
    in.buttons = SK_PAD_BIT_X | SK_PAD_BIT_START;
    CHECK(Step(s, c, &in).mouse_buttons == 1);
    const sk_pad_output_t out = Step(s, c, nullptr);
    CHECK(HasKey(out, SK_SC_UP, 0) && HasKey(out, SK_SC_ESCAPE, 0) && out.mouse_buttons == 0);
    CHECK(Step(s, c, nullptr).key_count == 0);
    c.enabled = 0;
    CHECK(Step(s, c, &in).key_count == 0);
}

void TestPadCursorSpeedIsTimeBased() {
    sk_pad_config_t c;
    sk_pad_config_defaults(&c);
    sk_pad_input_t in{};
    in.rx = 1.0f;
    double at60 = 0.0, at144 = 0.0, at30 = 0.0;
    sk_pad_state_t s{};
    for (int i = 0; i < 60; ++i) at60 += Step(s, c, &in, 1.0 / 60.0).dx;
    for (int i = 0; i < 144; ++i) at144 += Step(s, c, &in, 1.0 / 144.0).dx;
    for (int i = 0; i < 30; ++i) at30 += Step(s, c, &in, 1.0 / 30.0).dx;
    CHECK(std::fabs(at60 - at144) < 1e-6 && std::fabs(at60 - at30) < 1e-6);
    CHECK(std::fabs(at60 - sk_pad_cursor_speed(1.0f, 1.0f)) < 1e-6);
    in.rx = 0.1f; // inside the deadzone
    CHECK(Step(s, c, &in).dx == 0.0);
    in.rx = 0.0f;
    in.ry = 1.0f;
    const double down = Step(s, c, &in, 0.5).dy;
    c.cursor_speed = 2.0f;
    CHECK(std::fabs(Step(s, c, &in, 0.5).dy - 2.0 * down) < 1e-6);
}

void TestPresenterHasNoWin32MenuOrIniEditor() {
    const std::string win = ReadSource("src/runtime/present/present_win.c");
    for (const char* gone : {"TrackPopupMenu", "CreatePopupMenu", "AppendMenu", "notepad", "controller.ini",
                             "WritePrivateProfileString", "menu_click"})
        CHECK(win.find(gone) == std::string::npos);
    const std::string runtime = ReadSource("src/runtime/main.cpp");
    CHECK(runtime.find("present_pad_keys") == std::string::npos);
    CHECK(runtime.find("sk_fps_overlay_draw") == std::string::npos);
    CHECK(runtime.find("\"audio\"") == std::string::npos);
    CHECK(runtime.find("sk_audio_default_settings") != std::string::npos);
}

// Over the bars the focused game keeps its own pointer on both presenters: neither chooses the system pointer by position.
void TestPresentersKeepTheGamePointerOverTheBars() {
    for (const char* path : {"src/runtime/present/present_win.c", "src/runtime/present/present_sdl.c"}) {
        const std::string source = ReadSource(path);
        CHECK(source.find("sk_pointer_system_cursor(") != std::string::npos);
        CHECK(source.find("sk_pointer_press_accepted(") != std::string::npos);
        CHECK(source.find("on_bars(") == std::string::npos);
        CHECK(source.find("ClipCursor") == std::string::npos);
    }
    const std::string win = ReadSource("src/runtime/present/present_win.c");
    const size_t set = win.find("case WM_SETCURSOR");
    const size_t end = win.find("case WM_CLOSE");
    CHECK(set != std::string::npos && end != std::string::npos && set < end);
    const std::string handler = win.substr(set, end - set);
    CHECK(handler.find("sk_pointer_system_cursor(GetForegroundWindow() == h, menu_open())") != std::string::npos);
    CHECK(handler.find("GetCursorPos") == std::string::npos);
}

// The overlay is drawn after the movie's last picture and before the swap chain presents it; the subtitle itself is part of
// that overlay. The runtime must key it to the movie the game opened, not to the player run that starts after the open.
void TestMovieSubtitlesAreDrawnOverTheFinalPicture() {
    const std::string runtime = ReadSource("src/runtime/main.cpp");
    CHECK(runtime.find("BuildSubtitle(subtitle)") != std::string::npos);
    CHECK(runtime.find("f.subtitle = &subtitle") != std::string::npos);
    CHECK(runtime.find("VideoSubtitleTrack") != std::string::npos);
    CHECK(runtime.find("g_movie_serial") == std::string::npos);
    const std::string d3d = ReadSource("src/runtime/present/present_d3d.c");
    const size_t video = d3d.find("if (!enhanced_video(f, r, vivid)) ID3D11DeviceContext_Draw");
    const size_t overlay = d3d.find("if (present_title.overlay) present_title.overlay");
    const size_t present = d3d.find("IDXGISwapChain_Present");
    CHECK(video != std::string::npos && overlay != std::string::npos && present != std::string::npos);
    CHECK(video < overlay && overlay < present);
    const std::string panel = ReadSource("src/runtime/overlay_panel.cpp");
    CHECK(panel.find("if (f->subtitle && f->subtitle->text[0]) subtitle(background, *f->subtitle);") != std::string::npos);
}

} // namespace

int main() {
    TestMovieViewIsTheDecodersPicture();
    TestDestinationIsCentredAndKeepsTheShape();
    TestIntegerScalingIsWholeMultiples();
    TestTransitionsAndResizeFollowTheFrame();
    TestMouseReachesTheGuestThroughTheView();
    TestSaveMenuScroll();
    TestDialogueCaptions();
    TestGameMenuArt();
    TestGameMenuCursor();
    TestDisplayArithmetic();
#ifdef _WIN32
    CHECK(present_d3d_shader_check()); // nearest, bilinear, Catmull-Rom, sharp and CRT build
#endif
    TestMovieUnwidenIsExact();
    TestRenderResolutionsAreTheScenesSizes();
    TestFrameCounterCountsPresentedFrames();
    TestCounterBoxFollowsTheWindowNotTheGame();
    TestHotkeys();
    TestMenuFitsOrScrolls();
    TestSettingsMenu();
    TestPadDefaultsAreTheRequestedLayout();
    TestSyntheticKeysNeverReachTheGame();
    TestPadSticksAndDeadzones();
    TestLeftStickMovesTheCursorOnlyInTheGameMenus();
    TestLeavingAMenuDoesNotStepWithTheStickStillHeld();
    TestBNoLongerSkipsMovies();
    TestPadTriggersAndButtons();
    TestPadLetsGoOnFocusLossAndDisconnect();
    TestPadCursorSpeedIsTimeBased();
    TestPresenterHasNoWin32MenuOrIniEditor();
    TestPresentersKeepTheGamePointerOverTheBars();
    TestMovieSubtitlesAreDrawnOverTheFinalPicture();
    std::printf("present tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
