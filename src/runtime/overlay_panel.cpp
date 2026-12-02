// The F10 settings panel and the frame counter: Dear ImGui on the presenter's D3D11 device, drawn into the back buffer
// before its Present (Trespasser's debug_menu_panel.cpp). Input never reaches ImGui: the menu's state is settings_menu.c's.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <d3d11.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <chrono>

#include "backends/imgui_impl_dx11.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "overlay_panel.h"

namespace {

struct Panel {
    ImGuiContext* context = nullptr;
    const void* device = nullptr;
    const void* device_context = nullptr;
    std::chrono::steady_clock::time_point last{};
    float scale = 0.0f;
};

Panel g_panel;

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

int g_imgui_errors;

void count_imgui_error(ImGuiContext*, void*, const char*) { g_imgui_errors++; }

bool current() {
    if (!g_panel.context) return false;
    ImGui::SetCurrentContext(g_panel.context);
    return true;
}

void shut_down() {
    if (!current()) return;
    if (g_panel.device) ImGui_ImplDX11_Shutdown();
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

bool rebind(ID3D11Device* device, ID3D11DeviceContext* context) {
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
    const char* title_text = f->title ? f->title : "Settings";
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

// The panel and the counter keep the font ImGui would choose, scaled by the DPI.
void fonts() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.Fonts->Fonts.empty()) io.Fonts->AddFontDefault();
}

bool shown(const op_frame_t* f) { return f->menu || (f->counter && f->counter[0]); }

void draw_ui(const op_frame_t* f) {
    frame_counter(ImGui::GetBackgroundDrawList(), f);
    if (f->menu) panel(f);
}

} // namespace

extern "C" void op_draw(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, int bb_w,
                        int bb_h, const op_frame_t* f) {
    ID3D11RenderTargetView* previous = nullptr;
    ID3D11DepthStencilView* previous_depth = nullptr;
    g_hits.valid = 0;
    if (!f->menu) g_stable.open = false;
    if (!device || !context || !target || bb_w <= 0 || bb_h <= 0 || f->view_w < 1.0f || f->view_h < 1.0f) return;
    if (!shown(f)) return;
    if (!start(device, context)) return;
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(f->view_w, f->view_h);
    io.DisplayFramebufferScale = ImVec2((float)bb_w / f->view_w, (float)bb_h / f->view_h);
    io.DeltaTime = frame_seconds();
    apply_scale(f->dpi_scale > 0.0f ? f->dpi_scale : 1.0f);
    fonts();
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

extern "C" void op_release(void) { shut_down(); }

extern "C" const dml_hits_t* op_hits(void) { return &g_hits; }

extern "C" int op_imgui_errors(void) { return g_imgui_errors; }
