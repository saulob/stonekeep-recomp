// The F10 settings panel, the frame counter, the compass, the minimap, the objective's waypoint and the Map & Objectives
// panel: Dear ImGui on the presenter's device (Direct3D 11 on Windows, SDL GPU elsewhere), drawn into the back buffer
// before its Present (Trespasser's debug_menu_panel.cpp). Input never reaches ImGui: the menu's state is
// settings_menu.c's, the map panel's waypoint.c's.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <d3d11.h>
#else
#include <SDL3/SDL.h>
#endif
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include "backends/imgui_impl_dx11.h"
#else
#include "backends/imgui_impl_sdlgpu3.h"
#endif
#include "imgui.h"
#include "imgui_internal.h"

#include "compass_policy.h"
#include "minimap.h"
#include "menu_hd.h"
#include "overlay_panel.h"
#include "sprite_decode.h"

namespace {

struct Panel {
    ImGuiContext* context = nullptr;
    const void* device = nullptr;
    const void* device_context = nullptr;
    int target_format = 0;
    std::chrono::steady_clock::time_point last{};
    float scale = 0.0f;
    ImFont* vector = nullptr;
};

Panel g_panel;
op_translate_fn g_translate = nullptr;

const char* tr(const char* english) { return g_translate && english ? g_translate(english) : english; }

// The compass letters of the interface language; the policy's own letters when it has none.
std::string compass_letters(const char* name) {
    const std::string key = std::string("Compass::") + name;
    const char* shown = tr(key.c_str());
    return shown == key.c_str() ? std::string(name) : std::string(shown);
}

const ImVec4 kSection(0.95f, 0.72f, 0.30f, 1.0f);
const ImVec4 kSelected(1.0f, 1.0f, 1.0f, 1.0f);
const ImVec4 kWhite(1.0f, 1.0f, 1.0f, 1.0f);
// Stonekeep's accent (the launcher's).
const ImVec4 kAccent(0.93f, 0.55f, 0.20f, 1.0f);
const ImVec4 kPanelBackground(0.04f, 0.05f, 0.11f, 0.92f);
const ImVec4 kDim(0.64f, 0.66f, 0.76f, 1.0f);
const ImVec4 kTitleBackground(0.07f, 0.09f, 0.18f, 0.96f);
const ImVec4 kFocus(kAccent.x, kAccent.y, kAccent.z, 0.42f);
const ImU32 kCounterBackground = IM_COL32(7, 10, 22, 190);
const ImVec4 kNorth(1.0f, 0.42f, 0.36f, 1.0f);
const ImVec4 kWaypoint(MM_COLOR_WAYPOINT, 1.0f);
const ImVec4 kNoRoute(0.70f, 0.68f, 0.62f, 1.0f);
const ImVec4 kItemMark(1.0f, 215.0f / 255.0f, 0.0f, 1.0f);
const ImVec4 kRouteDoor(MM_COLOR_DOOR, 1.0f);

int g_imgui_errors;

void update_texture(ImTextureData* data) {
#ifdef _WIN32
    ImGui_ImplDX11_UpdateTexture(data);
#else
    ImGui_ImplSDLGPU3_UpdateTexture(data);
#endif
}

struct PreviewTexture {
    std::weak_ptr<const sk::SavePreview> source;
    ImTextureData texture;

    void release() {
        if (texture.GetTexID() == ImTextureID_Invalid) return;
        texture.UnusedFrames = 1;
        texture.SetStatus(ImTextureStatus_WantDestroy);
        update_texture(&texture);
        source.reset();
    }

    ImTextureID upload(const sk::PreviewPtr& image) {
        if (image && source.lock() == image) return texture.GetTexID();
        release();
        if (!image) return ImTextureID_Invalid;
        texture.Create(ImTextureFormat_RGBA32, static_cast<int>(image->width), static_cast<int>(image->height));
        auto* rgba = reinterpret_cast<ImU32*>(texture.Pixels);
        for (const auto rgb : image->pixels)
            *rgba++ = IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255);
        update_texture(&texture);
        texture.DestroyPixels();
        source = image;
        return texture.GetTexID();
    }
};

PreviewTexture g_previews[3];

void release_previews() {
    for (auto& preview : g_previews) preview.release();
}

// Item pictures, enlarged without filtering before the upload so the sampler's smoothing stays inside each original pixel.
const int kPictureZoom = 4;

struct ItemTexture {
    ImTextureData texture;
    const uint16_t* texels = nullptr;
    uint32_t palette = 0;

    void release() {
        if (texture.GetTexID() == ImTextureID_Invalid) return;
        texture.UnusedFrames = 1;
        texture.SetStatus(ImTextureStatus_WantDestroy);
        update_texture(&texture);
        texels = nullptr;
    }

    ImTextureID upload(const op_picture_t& p, const uint32_t* colours, uint32_t palette_key) {
        if (texels == p.texels && palette == palette_key && texture.GetTexID() != ImTextureID_Invalid) return texture.GetTexID();
        release();
        const int w = p.w * kPictureZoom, h = p.h * kPictureZoom;
        texture.Create(ImTextureFormat_RGBA32, w, h);
        auto* rgba = reinterpret_cast<ImU32*>(texture.Pixels);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint16_t t = p.texels[(y / kPictureZoom) * p.w + x / kPictureZoom];
                const uint32_t rgb = colours[t & 0xFF];
                *rgba++ = (t & SK_TEXEL_OPAQUE) ? IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255) : 0;
            }
        update_texture(&texture);
        texture.DestroyPixels();
        texels = p.texels;
        palette = palette_key;
        return texture.GetTexID();
    }
};

ItemTexture g_item_textures[INV_TYPES];
uint32_t g_item_palette_key;

void release_item_textures() {
    for (auto& t : g_item_textures) t.release();
}

uint32_t palette_key(const uint32_t* colours) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 256; ++i) h = (h ^ colours[i]) * 16777619u;
    return h;
}

void count_imgui_error(ImGuiContext*, void*, const char*) { g_imgui_errors++; }

bool current() {
    if (!g_panel.context) return false;
    ImGui::SetCurrentContext(g_panel.context);
    return true;
}

#ifdef _WIN32
void backend_shutdown() { ImGui_ImplDX11_Shutdown(); }
#else
void backend_shutdown() { ImGui_ImplSDLGPU3_Shutdown(); }
#endif

void shut_down() {
    if (!current()) return;
    release_previews();
    release_item_textures();
    if (g_panel.device) backend_shutdown();
    ImGui::DestroyContext(g_panel.context);
    g_panel = Panel();
}

void create_context() {
    g_panel.context = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_panel.context);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    ImGui::GetCurrentContext()->ErrorCallback = count_imgui_error;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange | ImGuiConfigFlags_NoMouse;
}

#ifdef _WIN32
bool rebind(ID3D11Device* device, ID3D11DeviceContext* context) {
    release_previews();
    ImGui_ImplDX11_Shutdown();
    if (!ImGui_ImplDX11_Init(device, context)) {
        g_panel.device = nullptr;
        shut_down();
        return false;
    }
    g_panel.device_context = context;
    return true;
}

bool start(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (g_panel.context && g_panel.device == device) {
        if (!current()) return false;
        return g_panel.device_context == context || rebind(device, context);
    }
    shut_down();
    create_context();
    if (!ImGui_ImplDX11_Init(device, context)) {
        ImGui::DestroyContext(g_panel.context);
        g_panel = Panel();
        return false;
    }
    g_panel.device = device;
    g_panel.device_context = context;
    g_panel.last = std::chrono::steady_clock::now();
    return true;
}
#else
// SDL GPU's backend makes its pipeline for one target format: another format (a new swap chain) starts it again.
bool start(SDL_GPUDevice* device, int format) {
    if (g_panel.context && g_panel.device == device && g_panel.target_format == format) return current();
    shut_down();
    create_context();
    ImGui_ImplSDLGPU3_InitInfo info = {};
    info.Device = device;
    info.ColorTargetFormat = static_cast<SDL_GPUTextureFormat>(format);
    info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    if (!ImGui_ImplSDLGPU3_Init(&info)) {
        ImGui::DestroyContext(g_panel.context);
        g_panel = Panel();
        return false;
    }
    g_panel.device = device;
    g_panel.target_format = format;
    g_panel.last = std::chrono::steady_clock::now();
    return true;
}
#endif

void apply_scale(float scale) {
    if (scale == g_panel.scale) return;
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    ImGui::StyleColorsDark(&style);
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
    g_panel.scale = scale;
}

float frame_seconds() {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - g_panel.last).count();
    g_panel.last = now;
    return dt < 1e-4f ? 1e-4f : dt > 0.25f ? 0.25f : dt;
}

const int kChromeColors = 7;
const int kChromeVars = 2;

// One look for every panel: the navy body, the accent border and rows, rounded.
void push_chrome(float em) {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanelBackground);
    ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Header, kFocus);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kFocus);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, kFocus);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, kTitleBackground);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, kTitleBackground);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, em * 0.35f);
}

void pop_chrome() {
    ImGui::PopStyleVar(kChromeVars);
    ImGui::PopStyleColor(kChromeColors);
}

dml_hits_t g_hits;

// The widest the open menu has been: a value that grows never makes the panel shrink back.
struct {
    bool open = false;
    float view_w = 0.0f, view_h = 0.0f, width = 0.0f;
} g_stable;

float stable_width(const op_frame_t* f, float width) {
    if (!g_stable.open || g_stable.view_w != f->view_w || g_stable.view_h != f->view_h) {
        g_stable.open = true;
        g_stable.view_w = f->view_w;
        g_stable.view_h = f->view_h;
        g_stable.width = 0.0f;
    }
    g_stable.width = fmaxf(g_stable.width, width);
    return g_stable.width;
}

float row_pitch() { return ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y; }

float row_height(const sm_row_t& r) {
    return r.kind == SM_ROW_SECTION ? ImGui::GetStyle().ItemSpacing.y + row_pitch() : row_pitch();
}

float value_width(const sm_row_t& r) { return r.value[0] ? ImGui::CalcTextSize(r.value).x : 0.0f; }

struct Table {
    float label_w = 0.0f, value_w = 0.0f, other_w = 0.0f, body_h = 0.0f;
};

Table measure(const op_frame_t* f) {
    Table t;
    for (int i = 0; i < f->row_count; i++) {
        const sm_row_t& r = f->rows[i];
        t.body_h += row_height(r);
        if (r.kind == SM_ROW_ITEM) {
            t.label_w = fmaxf(t.label_w, ImGui::CalcTextSize(r.text).x);
            t.value_w = fmaxf(t.value_w, value_width(r));
        } else {
            t.other_w = fmaxf(t.other_w, ImGui::CalcTextSize(r.text).x);
        }
    }
    return t;
}

float help_area_height(const op_frame_t* f) { return (float)f->help_lines * ImGui::GetTextLineHeightWithSpacing(); }

float footer_height(const op_frame_t* f, float wrap) {
    float h = help_area_height(f);
    if (f->help && f->help[0]) h += ImGui::CalcTextSize(f->help, nullptr, false, wrap).y + ImGui::GetStyle().ItemSpacing.y;
    return h;
}

void footer_text(const char* text, const ImVec4& colour, float wrap_x) {
    if (!text || !text[0]) return;
    ImGui::PushTextWrapPos(wrap_x);
    ImGui::TextColored(colour, "%s", text);
    ImGui::PopTextWrapPos();
}

// A row's label at the left, its value right-aligned: in the accent when it is on, dim otherwise.
void table_row(const sm_row_t& r, int id, ImVec2* lo, ImVec2* hi) {
    if (r.kind == SM_ROW_SECTION) {
        ImGui::Spacing();
        ImGui::TextColored(kSection, "%s", r.text);
        return;
    }
    ImGui::BeginDisabled(!r.enabled);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float inner = ImGui::GetFontSize() * 0.4f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushID(id);
    ImGui::Selectable("##row", false);
    ImGui::PopID();
    *lo = ImGui::GetItemRectMin();
    *hi = ImGui::GetItemRectMax();
    if (r.selected) dl->AddRectFilled(*lo, *hi, ImGui::GetColorU32(kFocus), ImGui::GetFontSize() * 0.25f);
    const float value_x = hi->x - inner - value_width(r);
    const float limit = r.value[0] ? value_x - ImGui::GetFontSize() * 0.5f : hi->x - inner;
    const ImVec4 clip(lo->x, at.y, limit, at.y + ImGui::GetTextLineHeight() + 1.0f);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(lo->x + inner, at.y), ImGui::GetColorU32(ImGuiCol_Text),
                r.text, nullptr, 0.0f, &clip);
    if (r.value[0])
        dl->AddText(ImVec2(value_x, at.y), ImGui::ColorConvertFloat4ToU32(r.lit ? kAccent : r.selected ? kSelected : kDim),
                    r.value);
    ImGui::EndDisabled();
    if (r.selected) ImGui::SetScrollHereY(0.5f);
}

void record_hit(const dml_rect_t& body, const sm_row_t& r, ImVec2 lo, ImVec2 hi, float panel_x, float panel_w) {
    if (r.kind != SM_ROW_ITEM || !r.enabled || g_hits.count >= DML_HITS_MAX) return;
    const float top = fmaxf(lo.y, body.y), bottom = fminf(hi.y, body.y + body.h);
    if (bottom <= top) return;
    g_hits.hit[g_hits.count].rect = dml_rect_t{panel_x, top, panel_w, bottom - top};
    g_hits.hit[g_hits.count].item = r.item;
    g_hits.count++;
}

// The close button: a square in the header's corner with a cross, lit under the pointer.
void close_button(const dml_rect_t& c, bool hot) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 lo(c.x, c.y), hi(c.x + c.w, c.y + c.h);
    const float m = c.w * 0.3f, t = fmaxf(1.5f, c.w * 0.08f);
    const ImU32 ink = ImGui::ColorConvertFloat4ToU32(hot ? kSelected : kAccent);
    dl->AddRectFilled(lo, hi, ImGui::ColorConvertFloat4ToU32(hot ? ImVec4(0.7f, 0.2f, 0.18f, 0.9f) : ImVec4(1, 1, 1, 0.08f)),
                      c.w * 0.15f);
    dl->AddLine(ImVec2(lo.x + m, lo.y + m), ImVec2(hi.x - m, hi.y - m), ink, t);
    dl->AddLine(ImVec2(hi.x - m, lo.y + m), ImVec2(lo.x + m, hi.y - m), ink, t);
}

// Where the frame counter's box goes for this frame; false when there is no counter.
bool counter_box(const op_frame_t* f, dml_counter_t* box) {
    if (!f->counter || !f->counter[0]) return false;
    const ImVec2 text = ImGui::CalcTextSize(f->counter);
    dml_counter_layout(f->view_w, ImGui::GetFontSize(), text.x, text.y, box);
    return true;
}

void frame_counter(ImDrawList* dl, const op_frame_t* f) {
    dml_counter_t c;
    if (!counter_box(f, &c)) return;
    const ImVec2 lo(c.box.x, c.box.y), hi(c.box.x + c.box.w, c.box.y + c.box.h);
    dl->AddRectFilled(lo, hi, kCounterBackground, c.rounding);
    dl->AddRect(lo, hi, ImGui::ColorConvertFloat4ToU32(kAccent), c.rounding, 0, 1.0f);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(lo.x + c.pad_x, lo.y + c.pad_y),
                ImGui::ColorConvertFloat4ToU32(kWhite), f->counter);
}

void panel(const op_frame_t* f) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float em = ImGui::GetFontSize(), pad = style.WindowPadding.x * 1.5f, gap = em * 1.5f;
    const char* title_text = f->title ? f->title : tr("Settings");
    Table t = measure(f);
    dml_counter_t counter;
    const float title_w = ImGui::CalcTextSize(title_text).x;
    const float content_w = fmaxf(t.other_w, t.label_w + (t.value_w > 0.0f ? gap + t.value_w : 0.0f)) + em * 0.8f;
    dml_params_t p;
    dml_layout_t l;
    memset(&p, 0, sizeof p);
    p.view_w = f->view_w;
    p.view_h = f->view_h;
    p.em = em;
    p.pad = pad;
    p.dock_right = 1;
    p.top_inset = counter_box(f, &counter) ? dml_counter_inset(&counter, f->view_w, f->view_h, em) : 0.0f;
    p.panel_w = stable_width(f, dml_panel_width(f->view_w, f->view_h, em, pad, em * 24.0f, content_w, title_w));
    p.body_h = t.body_h;
    p.footer_h = footer_height(f, dml_footer_width(p.panel_w, pad));
    dml_layout(&p, &l);

    memset(&g_hits, 0, sizeof g_hits);
    g_hits.valid = 1;
    g_hits.panel = l.panel;
    g_hits.close = l.close;
    g_hits.has_close = 1;

    push_chrome(em);
    ImGui::SetNextWindowPos(ImVec2(l.panel.x, l.panel.y));
    ImGui::SetNextWindowSize(ImVec2(l.panel.w, l.panel.h));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("###menu", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const bool hot = f->pointer && dml_contains(&l.close, f->pointer_x, f->pointer_y);
        const ImU32 rule = ImGui::GetColorU32(ImGuiCol_Separator);
        dl->AddText(ImVec2(l.title.x, l.title.y + (l.title.h - em) * 0.5f), ImGui::ColorConvertFloat4ToU32(kAccent),
                    title_text);
        close_button(l.close, hot);
        dl->AddLine(ImVec2(l.header.x, l.header.y + l.header.h), ImVec2(l.header.x + l.header.w, l.header.y + l.header.h),
                    rule);

        ImGui::SetCursorScreenPos(ImVec2(l.body.x, l.body.y));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 0.0f));
        if (ImGui::BeginChild("##body", ImVec2(l.body.w, l.body.h), ImGuiChildFlags_AlwaysUseWindowPadding,
                              ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse)) {
            for (int i = 0; i < f->row_count; i++) {
                ImVec2 lo(0.0f, 0.0f), hi(0.0f, 0.0f);
                table_row(f->rows[i], i, &lo, &hi);
                record_hit(l.body, f->rows[i], lo, hi, l.panel.x, l.panel.w);
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();

        const float rule_y = l.body.y + l.body.h + (l.footer.y - l.body.y - l.body.h) * 0.5f;
        dl->AddLine(ImVec2(l.panel.x, rule_y), ImVec2(l.panel.x + l.panel.w, rule_y), rule);
        const float wrap = pad + l.footer.w, area = help_area_height(f);
        const char* note = f->context_help;
        g_hits.help = dml_rect_t{l.footer.x, l.footer.y, l.footer.w, area};
        ImGui::SetCursorScreenPos(ImVec2(l.footer.x, l.footer.y));
        ImGui::Dummy(ImVec2(l.footer.w, area));
        if (note && note[0]) {
            const ImVec4 clip(l.footer.x, l.footer.y, l.footer.x + l.footer.w, l.footer.y + area);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(l.footer.x, l.footer.y),
                        ImGui::ColorConvertFloat4ToU32(kDim), note, nullptr, l.footer.w, &clip);
        }
        if (f->help && f->help[0]) {
            ImGui::SetCursorScreenPos(ImVec2(l.footer.x, l.footer.y + area));
            footer_text(f->help, kDim, wrap);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    pop_chrome();
}

// ImGui's built-in fonts draw ASCII only: a system font merged behind them (Segoe UI; on Linux the launcher's DejaVu Sans,
// else Noto Sans or Liberation Sans) draws the accented letters of the translated text.
std::string letters_font() {
    std::error_code ec;
#ifdef _WIN32
    const char* windir = getenv("WINDIR");
    const std::string path = std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\segoeui.ttf";
    return std::filesystem::exists(path, ec) ? path : std::string();
#else
    static const char* const k_candidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",  "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",       "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/liberation/LiberationSans-Regular.ttf"};
    for (const char* candidate : k_candidates)
        if (std::filesystem::exists(candidate, ec)) return candidate;
    return std::string();
#endif
}

void merge_letters(ImGuiIO& io) {
    const std::string path = letters_font();
    if (path.empty()) return;
    ImFontConfig config;
    config.MergeMode = true;
    io.Fonts->AddFontFromFileTTF(path.c_str(), 0.0f, &config);
}

// The panel and the counter keep the font ImGui would choose, scaled by the DPI; the compass needs one that scales.
void fonts() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.Fonts->Fonts.empty()) {
        io.Fonts->AddFontDefault();
        merge_letters(io);
    }
    if (!g_panel.vector) {
        g_panel.vector = io.Fonts->AddFontDefaultVector();
        merge_letters(io);
    }
}

op_hud_stats_t g_hud_stats;
unsigned g_subtitle_draws;

ImU32 colour(const ImVec4& c, float alpha) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * alpha)); }

void outlined_text(ImDrawList* dl, float px, float centre_x, float y, const ImVec4& c, float alpha, const char* text,
                   const cp_layout_t& l) {
    const ImVec2 size = g_panel.vector->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
    const ImVec2 at(floorf(centre_x - size.x * 0.5f), floorf(y));
    const ImU32 dark = colour(ImVec4(0.0f, 0.0f, 0.0f, 0.85f), alpha);
    const float o = l.line_px;
    const ImVec2 around[] = { ImVec2(-o, 0.0f), ImVec2(o, 0.0f),  ImVec2(0.0f, -o), ImVec2(0.0f, o),
                              ImVec2(-o, -o),   ImVec2(o, -o),    ImVec2(-o, o),    ImVec2(o, o * 1.5f) };
    for (const ImVec2& d : around) dl->AddText(g_panel.vector, px, ImVec2(at.x + d.x, at.y + d.y), dark, text);
    dl->AddText(g_panel.vector, px, at, colour(c, alpha), text);
}

void outlined_line(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, const cp_layout_t& l) {
    dl->AddLine(a, b, colour(ImVec4(0.0f, 0.0f, 0.0f, 0.7f), alpha), l.line_px * 3.0f);
    dl->AddLine(a, b, colour(kWhite, alpha), l.line_px);
}

void hud_layout(const op_hud_t& h, cp_layout_t* l) { cp_layout_in(h.picture_x, h.picture_y, h.picture_w, h.picture_h, l); }

// Trespasser's strip: a shade fading out to both ends, the ticks and names, the fixed marker in the middle.
void compass(ImDrawList* dl, const op_hud_t& h) {
    cp_layout_t l;
    hud_layout(h, &l);
    const float alpha = h.compass_alpha, bottom = l.top + l.height, k = l.height * 0.18f;
    const ImU32 clear = colour(ImVec4(0.0f, 0.0f, 0.0f, 0.0f), 1.0f);
    const ImU32 shade = colour(ImVec4(0.0f, 0.0f, 0.0f, 0.3f), alpha);
    cp_tick_t ticks[CP_TICKS_MAX];
    dl->AddRectFilledMultiColor(ImVec2(l.left, l.top), ImVec2(l.centre, bottom), clear, shade, shade, clear);
    dl->AddRectFilledMultiColor(ImVec2(l.centre, l.top), ImVec2(l.right, bottom), shade, clear, clear, shade);
    const int n = cp_ticks(h.heading, ticks, CP_TICKS_MAX);
    for (int i = 0; i < n; i++) {
        int side;
        const float x = cp_strip_x(&l, ticks[i].relative, &side), fade = cp_edge_fade(ticks[i].relative) * alpha;
        if (fade <= 0.01f) continue;
        if (!ticks[i].name) {
            outlined_line(dl, ImVec2(x, bottom - l.height * 0.32f), ImVec2(x, bottom - l.height * 0.1f), fade, l);
            continue;
        }
        const float px = ticks[i].cardinal ? l.label_px : l.small_px;
        outlined_text(dl, px, x, l.top + (l.height - px) * 0.5f, ticks[i].north ? kNorth : kWhite, fade,
                      compass_letters(ticks[i].name).c_str(), l);
    }
    dl->AddTriangleFilled(ImVec2(l.centre - k * 1.4f, l.top - k * 0.2f), ImVec2(l.centre + k * 1.4f, l.top - k * 0.2f),
                          ImVec2(l.centre, l.top + k * 1.3f), colour(ImVec4(0.0f, 0.0f, 0.0f, 0.7f), alpha));
    dl->AddTriangleFilled(ImVec2(l.centre - k, l.top), ImVec2(l.centre + k, l.top), ImVec2(l.centre, l.top + k),
                          colour(kWhite, alpha));
}

void diamond(ImDrawList* dl, ImVec2 c, float k, const ImVec4& fill, float alpha, float line) {
    const ImVec2 p[4] = { ImVec2(c.x, c.y - k), ImVec2(c.x + k, c.y), ImVec2(c.x, c.y + k), ImVec2(c.x - k, c.y) };
    dl->AddQuadFilled(p[0], p[1], p[2], p[3], colour(fill, alpha));
    dl->AddQuad(p[0], p[1], p[2], p[3], colour(ImVec4(0.0f, 0.0f, 0.0f, 0.8f), alpha), line * 1.5f);
}

// The waypoint on the strip: a diamond, or past an end an arrow there pointing the way to turn.
void compass_waypoint(ImDrawList* dl, const op_hud_t& h) {
    cp_layout_t l;
    int side;
    hud_layout(h, &l);
    const float alpha = h.compass_alpha, x = cp_strip_x(&l, h.target_relative, &side), k = l.height * 0.24f;
    const float y = l.top + l.height - k * 0.3f;
    if (!side) {
        diamond(dl, ImVec2(x, y), k, kWaypoint, alpha, l.line_px);
        return;
    }
    const float tip = x + side * k * 0.9f, back = x - side * k * 0.7f;
    const ImVec2 a(back, y - k), b(tip, y), c(back, y + k);
    dl->AddTriangleFilled(a, b, c, colour(kWaypoint, alpha));
    dl->AddTriangle(a, b, c, colour(ImVec4(0.0f, 0.0f, 0.0f, 0.8f), alpha), l.line_px * 1.5f);
}

// A chevron for the next step: 0 ahead (up), 1 left, 2 behind (down), 3 right.
void chevron(ImDrawList* dl, ImVec2 c, float k, int turn, float alpha, float line) {
    static const float dirs[4][2] = { { 0.0f, -1.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f } };
    const float dx = dirs[turn & 3][0], dy = dirs[turn & 3][1];
    const ImVec2 tip(c.x + dx * k, c.y + dy * k);
    const ImVec2 a(c.x - dx * k * 0.2f - dy * k, c.y - dy * k * 0.2f + dx * k);
    const ImVec2 b(c.x - dx * k * 0.2f + dy * k, c.y - dy * k * 0.2f - dx * k);
    const ImVec2 points[3] = { a, tip, b };
    dl->AddPolyline(points, 3, colour(ImVec4(0.0f, 0.0f, 0.0f, 0.75f), alpha), 0, line * 4.5f);
    dl->AddPolyline(points, 3, colour(kWaypoint, alpha), 0, line * 2.2f);
}

// Under the strip: the next step's direction (with the route) or the waypoint's diamond, then its distance in steps; under
// that the objective. A notice takes the first line while it shows.
void waypoint_line(ImDrawList* dl, const op_hud_t& h) {
    cp_layout_t l;
    hud_layout(h, &l);
    const float px = l.small_px, k = px * 0.42f, y = l.text_y + px * 0.5f, second = l.text_y + px * 1.45f;
    const bool notice = h.notice[0] && h.notice_alpha > 0.01f, first = notice || (h.waypoint && h.distance[0]);
    if (h.objective[0]) outlined_text(dl, px, l.centre, first ? second : l.text_y, kWhite, h.waypoint_alpha, h.objective, l);
    if (notice) {
        outlined_text(dl, px, l.centre, l.text_y, kWaypoint, h.notice_alpha, h.notice, l);
        return;
    }
    if (!h.waypoint || !h.distance[0]) return;
    const float alpha = h.waypoint_alpha, text_w = g_panel.vector->CalcTextSizeA(px, FLT_MAX, 0.0f, h.distance).x;
    const float icon_x = l.centre - (text_w + k * 3.0f) * 0.5f + k;
    const ImVec4& ink = h.path ? kWaypoint : kNoRoute;
    if (h.route && h.path && h.next_turn >= 0) chevron(dl, ImVec2(icon_x, y), k * 1.1f, h.next_turn, alpha, l.line_px);
    else diamond(dl, ImVec2(icon_x, y), k * 0.9f, ink, alpha, l.line_px);
    outlined_text(dl, px, icon_x + k * 2.0f + text_w * 0.5f, l.text_y, ink, alpha, h.distance, l);
}

void fill_polygon(ImDrawList* dl, const minimap_point_t* pts, int n, ImU32 col) {
    for (int i = 0; i < n; i++) dl->PathLineTo(ImVec2(pts[i].x, pts[i].y));
    dl->PathFillConvex(col);
}

bool place_minimap(const op_hud_t& h, minimap_frame_t* fr) {
    const minimap_rect_t pic = { h.picture_x, h.picture_y, h.picture_w, h.picture_h };
    float px, py;
    minimap_cell_centre(h.nav->x, h.nav->y, &px, &py);
    return minimap_place_facing(&pic, px, py, h.heading, MM_ZOOM, fr) != 0;
}

void edge(ImDrawList* dl, const minimap_frame_t& fr, int x, int y, int d, float from, float to, float thickness, ImU32 col) {
    minimap_point_t pts[MM_CLIP_MAX];
    const int n = minimap_edge_polygon(&fr, x, y, d, from, to, thickness, pts);
    if (n >= 3) fill_polygon(dl, pts, n, col);
}

// A closed door is a bar across the whole side, an open one its two jambs: told apart at a glance, walls left plain.
void cell_sides(ImDrawList* dl, const minimap_frame_t& fr, const op_hud_t& h, int x, int y, float wall, float door,
                ImU32 wall_col, ImU32 door_col) {
    for (int d = 0; d < 4; d++) {
        switch (minimap_side(h.nav, x, y, d, h.reveal)) {
        case NAV_EDGE_WALL: edge(dl, fr, x, y, d, 0.0f, 1.0f, wall, wall_col); break;
        case NAV_EDGE_DOOR_CLOSED: edge(dl, fr, x, y, d, 0.0f, 1.0f, door, door_col); break;
        case NAV_EDGE_DOOR_OPEN:
            edge(dl, fr, x, y, d, 0.0f, MM_JAMB_K, door, door_col);
            edge(dl, fr, x, y, d, 1.0f - MM_JAMB_K, 1.0f, door, door_col);
            break;
        default: continue;
        }
        g_hud_stats.edges++;
    }
}

// Dashes along a to b, the pattern carried on from the last segment so corners do not restart it.
void dashed(ImDrawList* dl, ImVec2 a, ImVec2 b, float dash, float gap, float* phase, ImU32 ink, ImU32 edge, float width) {
    const float dx = b.x - a.x, dy = b.y - a.y, length = sqrtf(dx * dx + dy * dy), period = dash + gap;
    if (!(length > 0.01f) || !(period > 0.0f)) return;
    for (float at = -*phase; at < length; at += period) {
        const float from = fmaxf(at, 0.0f), to = fminf(at + dash, length);
        if (to <= from) continue;
        const ImVec2 p(a.x + dx * from / length, a.y + dy * from / length), q(a.x + dx * to / length, a.y + dy * to / length);
        dl->AddLine(p, q, edge, width * 2.4f);
        dl->AddLine(p, q, ink, width);
    }
    *phase = fmodf(*phase + length, period);
}

ImU32 route_ink(unsigned step, float alpha) {
    if (step & ROUTE_STEP_DOOR) return colour(kRouteDoor, alpha);
    return colour(kWaypoint, step & ROUTE_STEP_UNEXPLORED ? alpha * 0.55f : alpha);
}

// The route through the cells' centres from the party towards the waypoint, dashed, cut to the circle, and only as far as the
// cells the minimap shows: the way through unexplored ground stays the next step's secret.
void minimap_route(ImDrawList* dl, const minimap_frame_t& fr, const op_hud_t& h) {
    const route_t& r = *h.path;
    const float width = fmaxf(fr.scale * 0.09f, 1.6f), dash = fr.scale * 0.30f, gap = fr.scale * 0.20f;
    const ImU32 edge = colour(ImVec4(0.0f, 0.0f, 0.0f, 0.7f), h.minimap_alpha);
    float phase = 0.0f;
    for (int i = 1; i < r.count && minimap_cell_shown(h.nav, r.x[i], r.y[i], h.reveal); i++) {
        float ax, ay, bx, by;
        minimap_point_t a, b;
        minimap_cell_centre(r.x[i - 1], r.y[i - 1], &ax, &ay);
        minimap_cell_centre(r.x[i], r.y[i], &bx, &by);
        minimap_to_screen(&fr, ax, ay, &a.x, &a.y);
        minimap_to_screen(&fr, bx, by, &b.x, &b.y);
        const float whole = hypotf(b.x - a.x, b.y - a.y);
        if (!minimap_clip_segment(&fr, MM_ROUTE_INSET, &a, &b)) {
            phase = fmodf(phase + whole, dash + gap);
            continue;
        }
        dashed(dl, ImVec2(a.x, a.y), ImVec2(b.x, b.y), dash, gap, &phase, route_ink(r.step[i], h.minimap_alpha), edge, width);
        g_hud_stats.route_segments++;
        if (r.step[i] & ROUTE_STEP_DOOR) {
            minimap_point_t m{ (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f }, n = m;
            if (minimap_clip_segment(&fr, MM_ROUTE_INSET, &m, &n))
                dl->AddCircle(ImVec2(m.x, m.y), fr.scale * 0.16f, colour(kRouteDoor, h.minimap_alpha), 12, width);
        }
    }
}

void minimap_waypoint_marker(ImDrawList* dl, const minimap_frame_t& fr, const op_hud_t& h) {
    float wx, wy;
    minimap_marker_t m;
    minimap_cell_centre(h.target_x, h.target_y, &wx, &wy);
    minimap_waypoint(&fr, wx, wy, &m);
    if (m.icon == MM_ICON_DIAMOND) {
        diamond(dl, ImVec2(m.x, m.y), fr.radius * MM_WAYPOINT_K, kWaypoint, h.minimap_alpha, 1.0f);
        return;
    }
    minimap_point_t t[3];
    minimap_arrow(m.x, m.y, m.dir_x, m.dir_y, fr.radius * MM_EDGE_ARROW_K, t);
    const ImVec2 tip(t[0].x, t[0].y), a(t[1].x, t[1].y), b(t[2].x, t[2].y);
    dl->AddTriangleFilled(a, tip, b, colour(kWaypoint, h.minimap_alpha));
    dl->AddTriangle(a, tip, b, colour(ImVec4(0.0f, 0.0f, 0.0f, 0.8f), h.minimap_alpha), 1.5f);
}

// Item Highlight's seen floor items: one yellow dot a cell holding a seen item, under the objective's marker.
void minimap_items(ImDrawList* dl, const minimap_frame_t& fr, const op_hud_t& h) {
    const ImU32 ink = colour(kItemMark, h.minimap_alpha), edge = colour(ImVec4(0.0f, 0.0f, 0.0f, 0.9f), h.minimap_alpha);
    for (int i = 0; i < h.map_items->count; ++i) {
        minimap_point_t at;
        float r;
        if (!minimap_item_marker(&fr, h.nav, h.map_items->cell[i].x, h.map_items->cell[i].y, &at, &r)) continue;
        dl->AddCircleFilled(ImVec2(at.x, at.y), r * 1.3f, edge, 16);
        dl->AddCircleFilled(ImVec2(at.x, at.y), r, ink, 16);
    }
}

void minimap(ImDrawList* dl, const op_hud_t& h) {
    minimap_frame_t fr;
    int x0, y0, x1, y1;
    if (!place_minimap(h, &fr)) return;
    const float a = h.minimap_alpha, radius = fr.radius, cx = fr.cx, cy = fr.cy;
    cp_layout_t l;
    hud_layout(h, &l);
    dl->AddCircleFilled(ImVec2(cx, cy), radius, colour(ImVec4(0.04f, 0.05f, 0.08f, 0.62f), a), MM_CLIP_SIDES);
    const ImDrawListFlags flags = dl->Flags;
    if (minimap_visible_cells(&fr, h.nav->width, h.nav->height, &x0, &y0, &x1, &y1)) {
        const float wall = minimap_thickness(&fr, MM_WALL_K, MM_WALL_MIN_PX), door = minimap_thickness(&fr, MM_DOOR_K, MM_DOOR_MIN_PX);
        const ImU32 floor_col[3] = { 0, colour(ImVec4(MM_COLOR_FLOOR_UNKNOWN, 0.85f), a), colour(ImVec4(MM_COLOR_FLOOR, 0.9f), a) };
        const ImU32 wall_col[3] = { 0, colour(ImVec4(MM_COLOR_WALL_UNKNOWN, 0.6f), a), colour(ImVec4(MM_COLOR_WALL, 1.0f), a) };
        const ImU32 door_col[3] = { 0, colour(ImVec4(MM_COLOR_DOOR_UNKNOWN, 0.7f), a), colour(ImVec4(MM_COLOR_DOOR, 1.0f), a) };
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                minimap_point_t pts[MM_CLIP_MAX];
                const minimap_cell_look_t look = minimap_cell_look(h.nav, x, y, h.reveal);
                if (look == MM_CELL_HIDDEN) continue;
                const int n = minimap_cell_polygon(&fr, x, y, pts);
                if (n < 3) continue;
                fill_polygon(dl, pts, n, floor_col[look]);
                g_hud_stats.cells++;
            }
        dl->Flags = flags;
        // A side shared with an explored cell is drawn again over the subdued one, so explored walls are never dimmed.
        for (int look = MM_CELL_UNEXPLORED; look <= MM_CELL_EXPLORED; look++)
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++)
                    if (minimap_cell_look(h.nav, x, y, h.reveal) == look)
                        cell_sides(dl, fr, h, x, y, wall, door, wall_col[look], door_col[look]);
    }

    if (h.highlight && h.map_items) minimap_items(dl, fr, h);
    if (h.waypoint && h.route && h.path) minimap_route(dl, fr, h);
    if (h.waypoint) minimap_waypoint_marker(dl, fr, h);

    float dx, dy;
    minimap_point_t t[4];
    minimap_heading_dir(0.0f, &dx, &dy);
    minimap_player_shape(cx, cy, dx, dy, radius * MM_PLAYER_K, t);
    const ImVec2 arrow[4] = { ImVec2(t[0].x, t[0].y), ImVec2(t[1].x, t[1].y), ImVec2(t[2].x, t[2].y), ImVec2(t[3].x, t[3].y) };
    // Each half's sharp tip pushed an anti-aliased fringe past the outline; the outline alone smooths the edges.
    const ImU32 fill = colour(ImVec4(MM_COLOR_PLAYER, 1.0f), a);
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    dl->AddTriangleFilled(arrow[0], arrow[1], arrow[2], fill);
    dl->AddTriangleFilled(arrow[0], arrow[2], arrow[3], fill);
    dl->Flags = flags;
    dl->AddPolyline(arrow, 4, colour(ImVec4(0.0f, 0.0f, 0.0f, 0.95f), a), ImDrawFlags_Closed, 1.6f);

    dl->AddCircle(ImVec2(cx, cy), radius, colour(ImVec4(0.03f, 0.04f, 0.03f, 0.95f), a), MM_CLIP_SIDES, 3.0f);
    dl->AddCircle(ImVec2(cx, cy), radius - 1.5f, colour(ImVec4(0.78f, 0.84f, 0.72f, 0.55f), a), MM_CLIP_SIDES, 1.0f);
    float nx, ny;
    minimap_north(&fr, &nx, &ny);
    outlined_text(dl, l.small_px, nx, ny - l.small_px * 0.5f, kNorth, a, "N", l);
}

const ImVec4 kHealthFill(0.78f, 0.10f, 0.10f, 1.0f);
const ImVec4 kHealthBack(0.06f, 0.04f, 0.04f, 0.82f);
const ImVec4 kHealthEdge(0.85f, 0.80f, 0.74f, 0.55f);

struct enemy_layout_t {
    float x0, y0, x1, y1;       // the whole stack
    float row_h, bar_h, px, pad;
};

// The stack of bars sits at the picture's top right, under the strip's height; every size follows the strip's own.
bool enemy_layout(const op_hud_t& h, enemy_layout_t* e) {
    cp_layout_t l;
    if (h.enemy_count <= 0 || !(h.picture_w > 0.0f) || !(h.picture_h > 0.0f)) return false;
    hud_layout(h, &l);
    e->px = l.small_px;
    e->pad = l.small_px * 0.55f;
    e->bar_h = l.small_px * 0.62f;
    e->row_h = l.small_px * 1.55f + e->bar_h + e->pad;
    const float width = fminf(l.small_px * 13.0f, h.picture_w * 0.36f);
    e->x1 = h.picture_x + h.picture_w - l.small_px;
    e->x0 = e->x1 - width;
    e->y0 = h.picture_y + l.top + l.height + l.small_px * 0.8f;
    e->y1 = e->y0 + e->row_h * static_cast<float>(h.enemy_count);
    return true;
}

void enemy_text(ImDrawList* dl, float px, ImVec2 at, const ImVec4& c, const char* text, float o) {
    const ImU32 dark = colour(ImVec4(0.0f, 0.0f, 0.0f, 0.85f), 1.0f);
    const ImVec2 around[] = { ImVec2(-o, 0.0f), ImVec2(o, 0.0f), ImVec2(0.0f, -o), ImVec2(0.0f, o) };
    for (const ImVec2& d : around) dl->AddText(g_panel.vector, px, ImVec2(at.x + d.x, at.y + d.y), dark, text);
    dl->AddText(g_panel.vector, px, at, colour(c, 1.0f), text);
}

// One bar for each creature: its name, "36 / 50 HP" when the maximum is known (the current health alone otherwise), and a
// red fill of the share left. Bars are tied to the creatures in reach, not to their sprites.
void enemy_bars(ImDrawList* dl, const op_hud_t& h) {
    enemy_layout_t e;
    cp_layout_t l;
    if (!enemy_layout(h, &e)) return;
    hud_layout(h, &l);
    for (int i = 0; i < h.enemy_count; ++i) {
        const eh_enemy_t& m = h.enemy[i];
        char value[32];
        if (m.max_health > 0) snprintf(value, sizeof value, "%d / %d HP", m.health, m.max_health);
        else snprintf(value, sizeof value, "%d HP", m.health);
        const float top = e.y0 + e.row_h * static_cast<float>(i), text_y = top;
        const ImVec2 value_size = g_panel.vector->CalcTextSizeA(e.px, FLT_MAX, 0.0f, value);
        enemy_text(dl, e.px, ImVec2(e.x0, text_y), kWhite, m.name[0] ? m.name : tr("Enemy"), l.line_px);
        enemy_text(dl, e.px, ImVec2(e.x1 - value_size.x, text_y), kWhite, value, l.line_px);
        if (m.max_health <= 0) continue;
        const float by = top + e.px * 1.45f;
        const ImVec2 a(e.x0, by), b(e.x1, by + e.bar_h);
        const float share = fminf(1.0f, fmaxf(0.0f, static_cast<float>(m.health) / static_cast<float>(m.max_health)));
        dl->AddRectFilled(a, b, colour(kHealthBack, 1.0f));
        if (share > 0.0f) dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * share, b.y), colour(kHealthFill, 1.0f));
        dl->AddRect(a, b, colour(kHealthEdge, 1.0f), 0.0f, 0, fmaxf(1.0f, l.line_px * 0.7f));
    }
}

void hud(ImDrawList* dl, const op_hud_t* h) {
    if (!h || !h->nav || !h->nav->valid) return;
    const auto start = std::chrono::steady_clock::now();
    if (h->minimap) minimap(dl, *h);
    if (h->compass) compass(dl, *h);
    if (h->compass && h->waypoint) compass_waypoint(dl, *h);
    if (h->waypoint || h->objective[0] || h->notice[0]) waypoint_line(dl, *h);
    if (h->enemy_count > 0) enemy_bars(dl, *h);
    g_hud_stats.frames++;
    g_hud_stats.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void subtitle(ImDrawList* dl, const op_subtitle_t& s) {
    ++g_subtitle_draws;
    cp_layout_t l;
    cp_layout_in(s.picture_x, s.picture_y, s.picture_w, s.picture_h, &l);
    const float px = l.label_px * 1.15f;
    std::vector<std::string> lines;
    for (const char* at = s.text; *at;) {
        const char* end = strchr(at, '\n');
        lines.emplace_back(at, end ? static_cast<size_t>(end - at) : strlen(at));
        at = end ? end + 1 : at + lines.back().size();
    }
    float y = s.picture_y + s.picture_h - (static_cast<float>(lines.size()) + 0.6f) * px * 1.25f;
    for (const std::string& line : lines) {
        outlined_text(dl, px, l.centre, y, kWhite, 1.0f, line.c_str(), l);
        y += px * 1.25f;
    }
}

bool hud_shown(const op_hud_t* h) {
    return h && h->nav && h->nav->valid && (h->compass || h->minimap || h->waypoint || h->notice[0] || h->objective[0] || h->enemy_count > 0);
}

// ---- the map panel: the floor north up, the same colours as the minimap

ImVec2 map_point(const op_map_t& m, float x, float y) { return ImVec2(m.view.x0 + x * m.view.cell, m.view.y0 + y * m.view.cell); }

void map_side(ImDrawList* dl, const op_map_t& m, int x, int y, int d, float from, float to, float k, ImU32 col) {
    const float t = k * 0.5f;
    float x0, y0, x1, y1;
    switch (d) {
    case NAV_NORTH: x0 = x + from, x1 = x + to, y0 = y - t, y1 = y + t; break;
    case NAV_SOUTH: x0 = x + from, x1 = x + to, y0 = y + 1 - t, y1 = y + 1 + t; break;
    case NAV_WEST: x0 = x - t, x1 = x + t, y0 = y + from, y1 = y + to; break;
    default: x0 = x + 1 - t, x1 = x + 1 + t, y0 = y + from, y1 = y + to; break;
    }
    dl->AddRectFilled(map_point(m, x0, y0), map_point(m, x1, y1), col);
}

void map_cell_sides(ImDrawList* dl, const op_map_t& m, int x, int y, float wall, float door, ImU32 wall_col, ImU32 door_col) {
    for (int d = 0; d < 4; d++) switch (minimap_side(m.nav, x, y, d, m.reveal)) {
        case NAV_EDGE_WALL: map_side(dl, m, x, y, d, 0.0f, 1.0f, wall, wall_col); break;
        case NAV_EDGE_DOOR_CLOSED: map_side(dl, m, x, y, d, 0.0f, 1.0f, door, door_col); break;
        case NAV_EDGE_DOOR_OPEN:
            map_side(dl, m, x, y, d, 0.0f, MM_JAMB_K, door, door_col);
            map_side(dl, m, x, y, d, 1.0f - MM_JAMB_K, 1.0f, door, door_col);
            break;
        default: break;
        }
}

void map_route(ImDrawList* dl, const op_map_t& m) {
    const route_t& r = *m.path;
    const float cell = m.view.cell, width = fmaxf(cell * 0.09f, 1.6f);
    const ImU32 edge = colour(ImVec4(0.0f, 0.0f, 0.0f, 0.7f), 1.0f);
    float phase = 0.0f;
    for (int i = 1; i < r.count && minimap_cell_shown(m.nav, r.x[i], r.y[i], m.reveal); i++) {
        const ImVec2 a = map_point(m, r.x[i - 1] + 0.5f, r.y[i - 1] + 0.5f), b = map_point(m, r.x[i] + 0.5f, r.y[i] + 0.5f);
        dashed(dl, a, b, cell * 0.30f, cell * 0.20f, &phase, route_ink(r.step[i], 1.0f), edge, width);
        if (r.step[i] & ROUTE_STEP_DOOR)
            dl->AddCircle(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), cell * 0.16f, colour(kRouteDoor, 1.0f), 12, width);
    }
}

void map_close_box(ImDrawList* dl, const wp_rect_t& c) {
    const ImVec2 lo(c.x, c.y), hi(c.x + c.w, c.y + c.h);
    const float in = c.w * 0.3f, t = fmaxf(1.5f, c.w * 0.08f);
    dl->AddRectFilled(lo, hi, ImGui::ColorConvertFloat4ToU32(ImVec4(1, 1, 1, 0.08f)), c.w * 0.15f);
    dl->AddLine(ImVec2(lo.x + in, lo.y + in), ImVec2(hi.x - in, hi.y - in), ImGui::ColorConvertFloat4ToU32(kAccent), t);
    dl->AddLine(ImVec2(hi.x - in, lo.y + in), ImVec2(lo.x + in, hi.y - in), ImGui::ColorConvertFloat4ToU32(kAccent), t);
}

void map_panel(ImDrawList* dl, const op_map_t& m) {
    const wp_map_layout_t& l = m.layout;
    const wp_rect_t& p = l.panel;
    const float round = l.text_px * 0.35f, cell = m.view.cell;
    dl->AddRectFilled(ImVec2(p.x, p.y), ImVec2(p.x + p.w, p.y + p.h), ImGui::ColorConvertFloat4ToU32(kPanelBackground), round);
    dl->AddRect(ImVec2(p.x, p.y), ImVec2(p.x + p.w, p.y + p.h), ImGui::ColorConvertFloat4ToU32(kAccent), round, 0, 1.0f);
    dl->AddText(g_panel.vector, l.title_px, ImVec2(p.x + l.text_px, l.title.y + (l.title.h - l.title_px) * 0.5f),
                ImGui::ColorConvertFloat4ToU32(kAccent), m.title);
    map_close_box(dl, l.close);
    const ImVec2 lo(l.map.x, l.map.y), hi(l.map.x + l.map.w, l.map.y + l.map.h);
    dl->AddRectFilled(lo, hi, colour(ImVec4(0.02f, 0.03f, 0.05f, 1.0f), 1.0f));
    dl->PushClipRect(lo, hi, true);
    const int x0 = std::max(0, static_cast<int>(floorf((l.map.x - m.view.x0) / cell)));
    const int y0 = std::max(0, static_cast<int>(floorf((l.map.y - m.view.y0) / cell)));
    const int x1 = std::min(m.nav->width - 1, static_cast<int>(floorf((hi.x - m.view.x0) / cell)));
    const int y1 = std::min(m.nav->height - 1, static_cast<int>(floorf((hi.y - m.view.y0) / cell)));
    const ImU32 floor_col[3] = { 0, colour(ImVec4(MM_COLOR_FLOOR_UNKNOWN, 0.85f), 1.0f), colour(ImVec4(MM_COLOR_FLOOR, 0.9f), 1.0f) };
    const ImU32 wall_col[3] = { 0, colour(ImVec4(MM_COLOR_WALL_UNKNOWN, 0.6f), 1.0f), colour(ImVec4(MM_COLOR_WALL, 1.0f), 1.0f) };
    const ImU32 door_col[3] = { 0, colour(ImVec4(MM_COLOR_DOOR_UNKNOWN, 0.7f), 1.0f), colour(ImVec4(MM_COLOR_DOOR, 1.0f), 1.0f) };
    const float wall = fmaxf(MM_WALL_K, MM_WALL_MIN_PX / cell), door = fmaxf(MM_DOOR_K, MM_DOOR_MIN_PX / cell);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            const minimap_cell_look_t look = minimap_cell_look(m.nav, x, y, m.reveal);
            if (look != MM_CELL_HIDDEN) dl->AddRectFilled(map_point(m, x, y), map_point(m, x + 1, y + 1), floor_col[look]);
        }
    for (int look = MM_CELL_UNEXPLORED; look <= MM_CELL_EXPLORED; look++)
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                if (minimap_cell_look(m.nav, x, y, m.reveal) == look) map_cell_sides(dl, m, x, y, wall, door, wall_col[look], door_col[look]);
    if (m.path) map_route(dl, m);
    if (m.target) diamond(dl, map_point(m, m.target_x + 0.5f, m.target_y + 0.5f), cell * 0.3f, kWaypoint, 1.0f, 1.0f);
    {
        float dx, dy;
        minimap_point_t t[4];
        const ImVec2 c = map_point(m, m.nav->x + 0.5f, m.nav->y + 0.5f);
        minimap_heading_dir(m.nav->heading, &dx, &dy);
        minimap_player_shape(c.x, c.y, dx, dy, cell * 0.36f, t);
        const ImVec2 arrow[4] = { ImVec2(t[0].x, t[0].y), ImVec2(t[1].x, t[1].y), ImVec2(t[2].x, t[2].y), ImVec2(t[3].x, t[3].y) };
        dl->AddTriangleFilled(arrow[0], arrow[1], arrow[2], colour(ImVec4(MM_COLOR_PLAYER, 1.0f), 1.0f));
        dl->AddTriangleFilled(arrow[0], arrow[2], arrow[3], colour(ImVec4(MM_COLOR_PLAYER, 1.0f), 1.0f));
        dl->AddPolyline(arrow, 4, colour(ImVec4(0.0f, 0.0f, 0.0f, 0.95f), 1.0f), ImDrawFlags_Closed, 1.6f);
    }
    dl->PopClipRect();
    const ImVec4 clip(l.footer.x, l.footer.y, l.footer.x + l.footer.w, l.footer.y + l.footer.h);
    const float gap = l.text_px * 0.35f;
    float y = l.footer.y;
    const struct {
        const char* text;
        const ImVec4* ink;
    } lines[] = { { m.objective, &kWaypoint }, { m.instruction, &kWhite }, { m.note, &kDim }, { m.done, &kDim },
                  { m.pending, &kDim }, { m.help, &kDim } };
    for (const auto& line : lines) {
        if (!line.text || !line.text[0]) continue;
        dl->AddText(g_panel.vector, l.text_px, ImVec2(l.footer.x, y), colour(*line.ink, 1.0f), line.text, nullptr, l.footer.w,
                    &clip);
        y += g_panel.vector->CalcTextSizeA(l.text_px, FLT_MAX, l.footer.w, line.text).y + gap;
    }
}

// ---- Item Highlight: a yellow line along the part of each floor item's sprite that still shows

bool highlight_shown(const op_hud_t* h) {
    return h && h->highlight && h->items.count > 0 && h->outline && h->outline->count > 0 && h->picture_w > 0.0f &&
           h->picture_h > 0.0f;
}

void highlight(ImDrawList* dl, const op_hud_t* h) {
    if (!highlight_shown(h)) return;
    cp_layout_t l;
    cp_layout_in(h->picture_x, h->picture_y, h->picture_w, h->picture_h, &l);
    const float sx = h->picture_w / static_cast<float>(GS_W), sy = h->picture_h / static_cast<float>(GS_H);
    const float thin = fmaxf(1.5f, sy * 0.33f);
    dl->PushClipRect(ImVec2(h->picture_x, h->picture_y), ImVec2(h->picture_x + h->picture_w, h->picture_y + h->picture_h), true);
    const io_outline_t& o = *h->outline;
    for (int i = 0; i < o.count; ++i) {
        const io_segment_t& g = o.seg[i];
        const bool hot = g.item == h->items.hovered;
        dl->AddLine(ImVec2(h->picture_x + g.x0 * sx, h->picture_y + g.y0 * sy), ImVec2(h->picture_x + g.x1 * sx, h->picture_y + g.y1 * sy),
                    colour(kItemMark, hot ? 0.95f : 0.7f), hot ? thin * 1.5f : thin);
    }
    if (h->items.hovered >= 0 && h->item_name[0]) {
        const ih_item_t& it = h->items.item[h->items.hovered];
        const float px = l.small_px, y = fmaxf(h->picture_y, h->picture_y + it.sy0 * sy - px * 1.4f);
        outlined_text(dl, px, h->picture_x + (it.sx0 + it.sx1 + 1) * 0.5f * sx, y, kWhite, 1.0f, h->item_name, l);
    }
    dl->PopClipRect();
}

// ---- the modern inventory: tabs, search, a grid of the backpack's stacks, the selected stack and the hand

inv_hits_t g_inv_hits;

void inv_hit(int kind, int value, const inv_rect_t& r) {
    if (g_inv_hits.count >= INV_HIT_MAX) return;
    g_inv_hits.hit[g_inv_hits.count++] = { kind, value, r.x, r.y, r.x + r.w, r.y + r.h };
}

ImVec2 lo_of(const inv_rect_t& r) { return ImVec2(r.x, r.y); }
ImVec2 hi_of(const inv_rect_t& r) { return ImVec2(r.x + r.w, r.y + r.h); }

const ImVec4 kCategoryInk[INV_CAT_COUNT] = {
    ImVec4(0.64f, 0.66f, 0.76f, 1.0f), ImVec4(0.86f, 0.36f, 0.30f, 1.0f), ImVec4(0.55f, 0.66f, 0.80f, 1.0f),
    ImVec4(0.45f, 0.78f, 0.42f, 1.0f), ImVec4(0.95f, 0.80f, 0.35f, 1.0f), ImVec4(0.66f, 0.50f, 0.92f, 1.0f),
    ImVec4(0.72f, 0.62f, 0.48f, 1.0f) };

void inv_button(ImDrawList* dl, const op_inventory_t& v, const inv_rect_t& r, const char* text, bool lit, bool enabled,
                int kind, int value) {
    const float round = v.layout.text_px * 0.3f, px = v.layout.text_px;
    dl->AddRectFilled(lo_of(r), hi_of(r), colour(lit ? kFocus : ImVec4(1.0f, 1.0f, 1.0f, 0.06f), 1.0f), round);
    dl->AddRect(lo_of(r), hi_of(r), colour(enabled ? kAccent : kDim, enabled ? 0.9f : 0.35f), round, 0, v.layout.line_px);
    if (text && text[0]) {
        const ImVec2 size = g_panel.vector->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
        const ImVec4 clip(r.x, r.y, r.x + r.w, r.y + r.h);
        dl->AddText(g_panel.vector, px, ImVec2(r.x + fmaxf(px * 0.4f, (r.w - size.x) * 0.5f), r.y + (r.h - size.y) * 0.5f),
                    colour(enabled ? (lit ? kSelected : kWhite) : kDim, enabled ? 1.0f : 0.6f), text, nullptr, 0.0f, &clip);
    }
    if (enabled) inv_hit(kind, value, r);
}

void inv_text(ImDrawList* dl, float px, ImVec2 at, const ImVec4& ink, const char* text, const inv_rect_t& box, float wrap) {
    const ImVec4 clip(box.x, box.y, box.x + box.w, box.y + box.h);
    dl->AddText(g_panel.vector, px, at, colour(ink, 1.0f), text, nullptr, wrap, &clip);
}

const op_picture_t* inv_picture_of(const op_inventory_t& v, int type) {
    if (!v.pictures || !v.palette || type < 0 || type >= INV_TYPES) return nullptr;
    const op_picture_t& p = v.pictures[type];
    return p.w > 0 && p.h > 0 && p.texels ? &p : nullptr;
}

// The item's picture fitted into the box, its proportions kept; whole multiples of its pixels once it is enlarged twice.
bool inv_picture(ImDrawList* dl, const op_inventory_t& v, int type, const inv_rect_t& box, float alpha) {
    const op_picture_t* p = inv_picture_of(v, type);
    if (!p || box.w <= 1.0f || box.h <= 1.0f) return false;
    float k = fminf(box.w / static_cast<float>(p->w), box.h / static_cast<float>(p->h));
    if (k >= 2.0f) k = floorf(k);
    const float w = p->w * k, h = p->h * k, x = floorf(box.x + (box.w - w) * 0.5f), y = floorf(box.y + (box.h - h) * 0.5f);
    const ImTextureID id = g_item_textures[type].upload(*p, v.palette, g_item_palette_key);
    if (id == ImTextureID_Invalid) return false;
    dl->AddImage(ImTextureRef(id), ImVec2(x, y), ImVec2(x + w, y + h), ImVec2(0, 0), ImVec2(1, 1), colour(kWhite, alpha));
    return true;
}

void inv_glow(ImDrawList* dl, const inv_rect_t& r, float round, float line) {
    for (int i = 3; i >= 1; --i) {
        const float grow = line * 1.6f * static_cast<float>(i);
        dl->AddRect(ImVec2(r.x - grow, r.y - grow), ImVec2(r.x + r.w + grow, r.y + r.h + grow), colour(kAccent, 0.16f * (4 - i)),
                    round + grow, 0, line * 2.0f);
    }
    dl->AddRect(lo_of(r), hi_of(r), colour(ImVec4(1.0f, 0.86f, 0.55f, 1.0f), 1.0f), round, 0, line * 2.0f);
}

void inv_count(ImDrawList* dl, float px, const inv_rect_t& r, int count) {
    char text[16];
    snprintf(text, sizeof text, "%d", count);
    const float in = px * 0.18f;
    const ImVec2 size = g_panel.vector->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
    const ImVec2 at(r.x + r.w - size.x - in * 2.0f, r.y + r.h - size.y - in);
    dl->AddRectFilled(ImVec2(at.x - in, at.y), ImVec2(at.x + size.x + in, at.y + size.y), kCounterBackground, px * 0.25f);
    dl->AddText(g_panel.vector, px, at, colour(kSection, 1.0f), text);
}

// A square with the item's picture alone; its name is only in the details.
void inv_cell(ImDrawList* dl, const op_inventory_t& v, int index, const inv_rect_t& r) {
    const inv_layout_t& l = v.layout;
    const inv_entry_t& e = v.snap->entry[v.order[index]];
    const bool selected = index == v.ui->cursor, hovered = index == v.ui->hover, dragged = v.ui->drag && index == v.ui->press;
    const float round = l.text_px * 0.3f, px = l.text_px, in = px * 0.3f;
    const int category = e.thing.category >= 0 && e.thing.category < INV_CAT_COUNT ? e.thing.category : INV_CAT_MISC;
    dl->AddRectFilled(lo_of(r), hi_of(r), colour(ImVec4(1.0f, 1.0f, 1.0f, hovered ? 0.11f : 0.05f), dragged ? 0.5f : 1.0f), round);
    dl->AddRectFilled(ImVec2(r.x + round, r.y + r.h - px * 0.16f), ImVec2(r.x + r.w - round, r.y + r.h), colour(kCategoryInk[category], 0.8f));
    const inv_rect_t art = { r.x + in, r.y + in, r.w - in * 2.0f, r.h - in * 2.0f };
    if (!inv_picture(dl, v, e.thing.type, art, dragged ? 0.4f : 1.0f))
        diamond(dl, ImVec2(art.x + art.w * 0.5f, art.y + art.h * 0.5f), art.h * 0.18f, kCategoryInk[category], 0.8f, l.line_px);
    if (e.count > 1) inv_count(dl, px * 0.85f, r, e.count);
    if (selected) inv_glow(dl, r, round, l.line_px);
    else dl->AddRect(lo_of(r), hi_of(r), colour(kDim, 0.3f), round, 0, l.line_px);
}

// The region the pad is in, framed: the grid, the party's slots or the actions.
void inv_focus(ImDrawList* dl, const op_inventory_t& v, const inv_rect_t& r, int region) {
    if (v.ui->focus != region) return;
    const float grow = v.layout.line_px * 2.0f;
    dl->AddRect(ImVec2(r.x - grow, r.y - grow), ImVec2(r.x + r.w + grow, r.y + r.h + grow), colour(kAccent, 0.9f), v.layout.text_px * 0.3f, 0,
                v.layout.line_px * 2.0f);
}

void inv_grid(ImDrawList* dl, const op_inventory_t& v) {
    const inv_layout_t& l = v.layout;
    const float gap = l.text_px * 0.25f;
    dl->AddRectFilled(lo_of(l.grid), hi_of(l.grid), colour(ImVec4(0.02f, 0.03f, 0.05f, 0.85f), 1.0f), l.text_px * 0.3f);
    inv_focus(dl, v, l.grid, INV_FOCUS_GRID);
    if (v.shown <= 0) {
        if (v.empty) inv_text(dl, l.text_px, ImVec2(l.grid.x + l.text_px, l.grid.y + l.text_px), kDim, v.empty, l.grid, l.grid.w - l.text_px * 2.0f);
        return;
    }
    const int columns = std::max(1, l.columns), rows = std::max(1, l.rows), top = std::max(0, v.ui->top);
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column) {
            const int index = (top + row) * columns + column;
            if (index >= v.shown) break;
            const inv_rect_t cell = { l.grid.x + column * l.cell_w + gap, l.grid.y + row * l.cell_h + gap, l.cell_w - gap * 2.0f,
                                      l.cell_h - gap * 2.0f };
            inv_cell(dl, v, index, cell);
            inv_hit(INV_HIT_CELL, index, { l.grid.x + column * l.cell_w, l.grid.y + row * l.cell_h, l.cell_w, l.cell_h });
        }
    const int total = (v.shown + columns - 1) / columns;
    const float k = l.text_px * 0.45f, x = l.grid.x + l.grid.w - k * 1.6f;
    if (top > 0) {
        dl->AddTriangleFilled(ImVec2(x - k, l.grid.y + k * 1.8f), ImVec2(x + k, l.grid.y + k * 1.8f), ImVec2(x, l.grid.y + k * 0.4f),
                              colour(kAccent, 1.0f));
        inv_hit(INV_HIT_SCROLL_UP, 0, { x - k * 1.6f, l.grid.y, k * 3.2f, k * 2.4f });
    }
    if (top + rows < total) {
        const float b = l.grid.y + l.grid.h;
        dl->AddTriangleFilled(ImVec2(x - k, b - k * 1.8f), ImVec2(x, b - k * 0.4f), ImVec2(x + k, b - k * 1.8f), colour(kAccent, 1.0f));
        inv_hit(INV_HIT_SCROLL_DOWN, 0, { x - k * 1.6f, b - k * 2.4f, k * 3.2f, k * 2.4f });
    }
}

// Each character: the name (marked when the game has them selected), then the six slots, two by three, each labelled
// with its picture.
void inv_party(ImDrawList* dl, const op_inventory_t& v) {
    const inv_layout_t& l = v.layout;
    int present = 0;
    for (int m = 0; m < INV_MEMBERS; ++m) present += v.members[m] != nullptr;
    const float px = l.text_px, gap = px * 0.2f, column_w = l.party.w / static_cast<float>(std::max(present, 2));
    const float name_h = px * INV_PARTY_NAME_LINES, slot_h = px * INV_PARTY_SLOT_LINES, label_px = px * 0.78f;
    dl->AddRectFilled(lo_of(l.party), hi_of(l.party), colour(ImVec4(0.02f, 0.03f, 0.05f, 0.85f), 1.0f), px * 0.3f);
    inv_focus(dl, v, l.party, INV_FOCUS_PARTY);
    int shown_at = 0;
    for (int m = 0; m < INV_MEMBERS; ++m) {
        if (!v.members[m]) continue;
        const float x = l.party.x + column_w * shown_at++ + gap, w = column_w - gap * 2.0f;
        const inv_rect_t whole = { x, l.party.y + gap, w, l.party.h - gap * 2.0f };
        if (m == v.ui->member) dl->AddRect(lo_of(whole), hi_of(whole), colour(kAccent, 0.75f), px * 0.3f, 0, l.line_px * 1.5f);
        char name[INV_NAME_MAX * 2];
        const bool chosen = v.snap && v.snap->selected == m && v.chosen;
        snprintf(name, sizeof name, "%s%s%s", v.members[m], chosen ? " " : "", chosen ? v.chosen : "");
        inv_button(dl, v, { x, whole.y, w, name_h - gap }, name, m == v.ui->member, true, INV_HIT_MEMBER, m);
        const float box_w = fminf((w - gap) * 0.5f, slot_h * 1.8f), box_x = x + (w - box_w * 2.0f - gap) * 0.5f;
        for (int k = 0; k < INV_SLOTS; ++k) {
            const inv_rect_t r = { box_x + (k % 2) * (box_w + gap), whole.y + name_h + (k / 2) * slot_h, box_w, slot_h - gap };
            const bool lit = (m == v.ui->member && k == v.ui->slot) ||
                             (v.ui->focus == INV_FOCUS_PARTY && v.ui->party_cursor == m * INV_SLOTS + k),
                       filled = v.equipped[m][k] != nullptr;
            dl->AddRectFilled(lo_of(r), hi_of(r), colour(ImVec4(1.0f, 1.0f, 1.0f, filled ? 0.07f : 0.03f), 1.0f), px * 0.25f);
            inv_text(dl, label_px, ImVec2(r.x + px * 0.25f, r.y + px * 0.12f), filled ? kSection : kDim, v.slot_names[k] ? v.slot_names[k] : "",
                     r, 0.0f);
            const inv_rect_t art = { r.x + px * 0.2f, r.y + label_px * 1.15f, r.w - px * 0.4f, r.h - label_px * 1.15f - px * 0.15f };
            const int type = v.snap ? v.snap->member[m].slot[k].type : -1;
            if (filled && !inv_picture(dl, v, type, art, 1.0f))
                inv_text(dl, label_px, ImVec2(art.x, art.y), kWhite, v.equipped[m][k], art, art.w);
            if (lit) inv_glow(dl, r, px * 0.25f, l.line_px);
            inv_hit(INV_HIT_SLOT, m * INV_SLOTS + k, r);
        }
    }
}

void inv_side(ImDrawList* dl, const op_inventory_t& v) {
    const inv_layout_t& l = v.layout;
    const float px = l.text_px, in = px * 0.5f;
    const inv_rect_t info = { l.side.x, l.side.y, l.side.w, l.offers.y - l.side.y - px * 0.4f };
    dl->AddRectFilled(lo_of(info), hi_of(info), colour(ImVec4(1.0f, 1.0f, 1.0f, 0.04f), 1.0f), px * 0.3f);
    float y = info.y + in;
    if (v.detail_title[0]) {
        const inv_rect_t box = { info.x + in, y, info.w - in * 2.0f, info.h - in };
        inv_text(dl, l.title_px * 0.9f, ImVec2(box.x, y), kAccent, v.detail_title, box, box.w);
        y += g_panel.vector->CalcTextSizeA(l.title_px * 0.9f, FLT_MAX, box.w, v.detail_title).y + px * 0.4f;
    }
    if (v.detail[0] && y < info.y + info.h) {
        const inv_rect_t box = { info.x + in, y, info.w - in * 2.0f, info.y + info.h - y - in * 0.5f };
        inv_text(dl, px, ImVec2(box.x, y), kWhite, v.detail, box, box.w);
    }
    const bool acting = v.ui->focus == INV_FOCUS_ACTIONS;
    inv_focus(dl, v, { l.offers.x, l.offers.y, l.offers.w, l.drop.y + l.drop.h - l.offers.y }, INV_FOCUS_ACTIONS);
    const float bar = (l.offers.h - px * 0.24f * (INV_OFFERS_MAX - 1)) / INV_OFFERS_MAX;
    for (int i = 0; i < v.offers && i < INV_OFFERS_MAX; ++i) {
        const inv_rect_t r = { l.offers.x, l.offers.y + i * (l.offers.h - bar) / (INV_OFFERS_MAX - 1), l.offers.w, bar };
        inv_button(dl, v, r, v.offer[i], i == v.ui->offer, v.can_offer != 0, INV_HIT_OFFER, i);
    }
    dl->AddRectFilled(lo_of(l.hand), hi_of(l.hand), colour(ImVec4(1.0f, 1.0f, 1.0f, 0.06f), 1.0f), px * 0.3f);
    dl->AddRect(lo_of(l.hand), hi_of(l.hand), colour(kSection, 0.6f), px * 0.3f, 0, l.line_px);
    const bool holding = v.snap && inv_hand_holding(v.snap);
    const float art_w = holding ? fminf(l.hand.h * 1.6f, l.hand.w * 0.35f) : 0.0f;
    if (holding)
        inv_picture(dl, v, v.snap->hand.type, { l.hand.x + l.hand.w - art_w - in * 0.5f, l.hand.y + in * 0.3f, art_w, l.hand.h - in * 0.6f }, 1.0f);
    const inv_rect_t words = { l.hand.x, l.hand.y, l.hand.w - art_w - in, l.hand.h };
    if (v.hand) inv_text(dl, px, ImVec2(l.hand.x + in, l.hand.y + in * 0.6f), kSection, v.hand, words, words.w - in);
    inv_hit(INV_HIT_HAND, 0, l.hand);
    inv_button(dl, v, l.primary, v.primary, acting && v.ui->offer == v.offers && v.ui->slot < 0, v.can_primary != 0, INV_HIT_PRIMARY, 0);
    inv_button(dl, v, l.store_end, v.store_end, false, v.can_store_end != 0, INV_HIT_STORE_END, 0);
    inv_button(dl, v, l.drop, v.drop, acting && v.ui->offer == v.offers + 1 && v.ui->slot < 0, v.can_drop != 0, INV_HIT_DROP, 0);
}

// The prompts as key caps with their action, over the footer's lines; returns whether they all fit at this size.
bool inv_prompt_line(ImDrawList* dl, const op_inventory_t& v, float px, bool draw) {
    const inv_rect_t& box = v.layout.footer;
    const float in = px * 0.35f, line_h = px * INV_FOOTER_LINE, cap_h = px * 1.35f, right = box.x + box.w;
    float x = box.x, y = box.y;
    for (int i = 0; i < v.prompts; ++i) {
        const op_prompt_t& p = v.prompt[i];
        const char* action = p.action ? p.action : "";
        const ImVec2 key = g_panel.vector->CalcTextSizeA(px, FLT_MAX, 0.0f, p.key), text = g_panel.vector->CalcTextSizeA(px, FLT_MAX, 0.0f, action);
        const float cap_w = fmaxf(key.x + in * 2.0f, cap_h), width = cap_w + in + text.x;
        if (x > box.x && x + width > right) {
            x = box.x;
            y += line_h;
        }
        if (x + width > right + 0.5f || y + cap_h > box.y + box.h + 0.5f) return false;
        if (draw) {
            const ImVec2 lo(x, y), hi(x + cap_w, y + cap_h);
            dl->AddRectFilled(lo, hi, colour(ImVec4(1.0f, 1.0f, 1.0f, 0.10f), 1.0f), px * 0.25f);
            dl->AddRect(lo, hi, colour(kAccent, 0.8f), px * 0.25f, 0, v.layout.line_px);
            dl->AddText(g_panel.vector, px, ImVec2(x + (cap_w - key.x) * 0.5f, y + (cap_h - key.y) * 0.5f), colour(kWhite, 1.0f), p.key);
            dl->AddText(g_panel.vector, px, ImVec2(x + cap_w + in, y + (cap_h - text.y) * 0.5f), colour(kDim, 1.0f), action);
        }
        x += width + px * 0.9f;
    }
    return true;
}

void inv_footer(ImDrawList* dl, const op_inventory_t& v) {
    const inv_layout_t& l = v.layout;
    if (v.status && v.status[0]) {
        inv_text(dl, l.text_px, ImVec2(l.footer.x, l.footer.y), kSection, v.status, l.footer, l.footer.w);
        return;
    }
    float px = l.text_px;
    while (px > l.text_px * 0.45f && !inv_prompt_line(dl, v, px, false)) px *= 0.94f;
    inv_prompt_line(dl, v, px, true);
}

void inventory_panel(ImDrawList* dl, const op_inventory_t& v, const op_frame_t* f) {
    const inv_layout_t& l = v.layout;
    const inv_rect_t& p = l.panel;
    const float round = l.text_px * 0.35f, px = l.text_px;
    g_inv_hits.count = 0;
    if (v.palette) g_item_palette_key = palette_key(v.palette);
    dl->AddRectFilled(lo_of(p), hi_of(p), colour(kPanelBackground, 1.0f), round);
    dl->AddRect(lo_of(p), hi_of(p), colour(kAccent, 1.0f), round, 0, l.line_px);
    dl->AddText(g_panel.vector, l.title_px, ImVec2(p.x + px * 0.6f, l.title.y + (l.title.h - l.title_px) * 0.5f), colour(kAccent, 1.0f),
                v.title ? v.title : "");
    map_close_box(dl, { l.close.x, l.close.y, l.close.w, l.close.h });
    inv_hit(INV_HIT_CLOSE, 0, l.close);
    const float tab_w = l.tabs.w / static_cast<float>(INV_CAT_COUNT), gap = px * 0.2f;
    for (int i = 0; i < INV_CAT_COUNT; ++i) {
        const inv_rect_t r = { l.tabs.x + tab_w * i + gap, l.tabs.y, tab_w - gap * 2.0f, l.tabs.h };
        inv_button(dl, v, r, v.tabs[i], i == v.ui->category, true, INV_HIT_TAB, i);
    }
    inv_button(dl, v, l.search, v.search, v.ui->searching != 0, true, INV_HIT_SEARCH, 0);
    inv_button(dl, v, l.sort, v.sort, false, true, INV_HIT_SORT, 0);
    inv_button(dl, v, l.classic, v.classic, false, true, INV_HIT_CLASSIC, 0);
    inv_grid(dl, v);
    inv_party(dl, v);
    inv_side(dl, v);
    inv_footer(dl, v);
    if (v.ui->drag && v.ui->press >= 0 && v.ui->press < v.shown && f->pointer) {
        const float side = l.cell_w * 0.8f;
        const inv_rect_t art = { f->pointer_x - side * 0.5f, f->pointer_y - side * 0.5f, side, side };
        const char* name = v.names ? v.names[v.order[v.ui->press]] : nullptr;
        if (!inv_picture(dl, v, v.snap->entry[v.order[v.ui->press]].thing.type, art, 0.9f) && name) {
            const ImVec2 at(f->pointer_x + px, f->pointer_y + px * 0.5f), size = g_panel.vector->CalcTextSizeA(px, FLT_MAX, 0.0f, name);
            dl->AddRectFilled(ImVec2(at.x - px * 0.3f, at.y - px * 0.2f), ImVec2(at.x + size.x + px * 0.3f, at.y + size.y + px * 0.2f),
                              colour(kTitleBackground, 1.0f), round);
            dl->AddText(g_panel.vector, px, at, colour(kSelected, 1.0f), name);
        }
    }
}

bool shown(const op_frame_t* f) {
    if (!f->game_menu && current()) release_previews();
    return f->game_menu || f->dialogue || f->menu || f->map || (f->counter && f->counter[0]) || hud_shown(f->hud) ||
           highlight_shown(f->hud) || f->inventory || (f->subtitle && f->subtitle->text[0]);
}

void draw_ui(const op_frame_t* f) {
    ImDrawList* background = ImGui::GetBackgroundDrawList();
    if (f->dialogue) f->dialogue->draw(background);
    if (f->game_menu) {
        uint64_t textures[3];
        for (int i = 0; i < 3; ++i) {
            const int slot = f->game_menu->first_slot + i;
            textures[i] = g_previews[slot % 3].upload(f->game_menu->rows[i].preview);
        }
        f->game_menu->draw(background, textures);
    }
    hud(background, f->hud);
    highlight(background, f->hud);
    if (f->subtitle && f->subtitle->text[0]) subtitle(background, *f->subtitle);
    if (f->map && f->map->nav && f->map->nav->valid) map_panel(background, *f->map);
    if (f->inventory && f->inventory->snap && f->inventory->ui) inventory_panel(background, *f->inventory, f);
    frame_counter(background, f);
    if (f->menu) panel(f);
}

} // namespace

static bool begin_frame(const op_frame_t* f, int bb_w, int bb_h) {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(f->view_w, f->view_h);
    io.DisplayFramebufferScale = ImVec2((float)bb_w / f->view_w, (float)bb_h / f->view_h);
    io.DeltaTime = frame_seconds();
    apply_scale(f->dpi_scale > 0.0f ? f->dpi_scale : 1.0f);
    fonts();
    return true;
}

#ifndef _WIN32
extern "C" void op_draw(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, int target_format,
                        int bb_w, int bb_h, const op_frame_t* f) {
    g_hits.valid = 0;
    g_inv_hits.count = 0;
    if (!f->menu) g_stable.open = false;
    if (!device || !cmd || !target || bb_w <= 0 || bb_h <= 0 || f->view_w < 1.0f || f->view_h < 1.0f) return;
    if (!shown(f)) return;
    if (!start(device, target_format)) return;
    begin_frame(f, bb_w, bb_h);
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui::NewFrame();
    draw_ui(f);
    ImGui::Render();
    ImDrawData* data = ImGui::GetDrawData();
    ImGui_ImplSDLGPU3_PrepareDrawData(data, cmd);
    SDL_GPUColorTargetInfo color = {};
    color.texture = target;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
    if (!pass) return;
    ImGui_ImplSDLGPU3_RenderDrawData(data, cmd, pass);
    SDL_EndGPURenderPass(pass);
}
#else
extern "C" void op_draw(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, int bb_w,
                        int bb_h, const op_frame_t* f) {
    ID3D11RenderTargetView* previous = nullptr;
    ID3D11DepthStencilView* previous_depth = nullptr;
    g_hits.valid = 0;
    g_inv_hits.count = 0;
    if (!f->menu) g_stable.open = false;
    if (!device || !context || !target || bb_w <= 0 || bb_h <= 0 || f->view_w < 1.0f || f->view_h < 1.0f) return;
    if (!shown(f)) return;
    if (!start(device, context)) return;
    begin_frame(f, bb_w, bb_h);
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    draw_ui(f);
    ImGui::Render();
    context->OMGetRenderTargets(1, &previous, &previous_depth);
    context->OMSetRenderTargets(1, &target, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    context->OMSetRenderTargets(1, &previous, previous_depth);
    if (previous) previous->Release();
    if (previous_depth) previous_depth->Release();
}
#endif

extern "C" void op_release(void) { shut_down(); }

extern "C" void op_set_translate(op_translate_fn translate) { g_translate = translate; }

extern "C" const dml_hits_t* op_hits(void) { return &g_hits; }

extern "C" const inv_hits_t* op_inventory_hits(void) { return &g_inv_hits; }

extern "C" int op_imgui_errors(void) { return g_imgui_errors; }

extern "C" op_hud_stats_t op_hud_stats(void) { return g_hud_stats; }

extern "C" unsigned op_subtitle_draws(void) { return g_subtitle_draws; }

extern "C" int op_hud_compass_box(const op_hud_t* hud, float* x0, float* y0, float* x1, float* y1) {
    cp_layout_t l;
    if (!hud || !(hud->picture_w > 0.0f) || !(hud->picture_h > 0.0f)) return 0;
    hud_layout(*hud, &l);
    *x0 = l.left;
    *x1 = l.right;
    *y0 = l.top - l.height * 0.1f;
    *y1 = l.top + l.height;
    return 1;
}

extern "C" int op_hud_enemy_box(const op_hud_t* hud, float* x0, float* y0, float* x1, float* y1) {
    enemy_layout_t e;
    if (!hud || !enemy_layout(*hud, &e)) return 0;
    *x0 = e.x0;
    *y0 = e.y0;
    *x1 = e.x1;
    *y1 = e.y1;
    return 1;
}

extern "C" int op_hud_waypoint_box(const op_hud_t* hud, float* x0, float* y0, float* x1, float* y1) {
    cp_layout_t l;
    if (!hud || !(hud->picture_w > 0.0f) || !(hud->picture_h > 0.0f)) return 0;
    hud_layout(*hud, &l);
    const float half = hud->objective[0] ? fmaxf(l.height * 3.0f, (l.right - l.left) * 0.5f) : l.height * 3.0f;
    *x0 = l.centre - half;
    *x1 = l.centre + half;
    *y0 = l.text_y - l.small_px * 0.45f; /* the mitred outline of an upward chevron */
    *y1 = l.text_y + l.small_px * (hud->objective[0] ? 2.75f : 1.3f);
    return 1;
}

extern "C" int op_hud_minimap_circle(const op_hud_t* hud, float* cx, float* cy, float* radius) {
    minimap_frame_t fr;
    const minimap_rect_t pic = { hud ? hud->picture_x : 0.0f, hud ? hud->picture_y : 0.0f, hud ? hud->picture_w : 0.0f,
                                 hud ? hud->picture_h : 0.0f };
    if (!minimap_place(&pic, 0.0f, 0.0f, MM_ZOOM, &fr)) return 0;
    *cx = fr.cx;
    *cy = fr.cy;
    *radius = fr.radius;
    return 1;
}

extern "C" void op_hud_set_waypoint(op_hud_t* hud, const wp_state_t* w, const nav_snapshot_t* s, int route, const char* no_route,
                                    const char* here, const char* step, const char* steps) {
    const wp_status_t status = wp_status(w, s);
    if (status != WP_STATUS_ROUTE && status != WP_STATUS_NO_ROUTE) return;
    hud->waypoint = 1;
    hud->route = route;
    hud->target_x = w->target.x;
    hud->target_y = w->target.y;
    hud->target_relative = cp_relative(cp_bearing_cells(s->x, s->y, w->target.x, w->target.y), s->heading);
    hud->path = status == WP_STATUS_ROUTE ? &w->route : nullptr;
    hud->next_turn = wp_next_turn(w, s);
    if (!hud->path) snprintf(hud->distance, sizeof hud->distance, "%s", no_route);
    else if (wp_arrived(w, s)) snprintf(hud->distance, sizeof hud->distance, "%s", here);
    else snprintf(hud->distance, sizeof hud->distance, "%d %s", w->route.steps, w->route.steps == 1 ? step : steps);
}

extern "C" int op_map_build(op_map_t* m, wp_map_t* map, const wp_state_t* w, const nav_snapshot_t* s, int reveal, float x, float y,
                            float width, float height) {
    *m = op_map_t{};
    if (!map->open || !s->valid || !wp_map_layout(x, y, width, height, &m->layout)) return 0;
    wp_map_follow(map, &m->layout, s->width, s->height);
    wp_map_view(map, &m->layout, s->width, s->height, &m->view);
    m->nav = s;
    m->reveal = reveal;
    m->target = wp_active(w, s);
    m->target_x = w->target.x;
    m->target_y = w->target.y;
    m->path = wp_status(w, s) == WP_STATUS_ROUTE ? &w->route : nullptr;
    return 1;
}
