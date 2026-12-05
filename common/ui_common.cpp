#include "ui_common.h"
#include "imgui_internal.h"
#include "platform.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <atomic>
#include <thread>
#ifdef _WIN32
#include <SDL_syswm.h>
#include <windows.h>
#endif

namespace ui {
float base_size = 18.0f;
ImFont* font_text = nullptr;
ImFont* font_pixel = nullptr;
ImFont* font_head = nullptr;

static ImFont* load_one(const std::vector<std::string>& cands, float size, const ImWchar* ranges, bool pixel) {
    ImGuiIO& io = ImGui::GetIO();
    for (auto& c : cands) {
        if (!plat::file_exists(c)) continue;
        std::vector<uint8_t> data;
        if (!plat::read_file(c, data) || data.empty()) continue;
        ImFontConfig cfg;
        cfg.OversampleH = pixel ? 1 : 2;
        cfg.OversampleV = 1;
        cfg.PixelSnapH = pixel;
        // ImGui keeps the pointer: give it its own copy
        void* mem = IM_ALLOC(data.size());
        memcpy(mem, data.data(), data.size());
        if (ImFont* f = io.Fonts->AddFontFromMemoryTTF(mem, (int)data.size(), size, &cfg, ranges)) return f;
    }
    return nullptr;
}

void load_fonts(const std::string& base, float size) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x2010, 0x2027, 0x2190, 0x21FF, 0x25A0, 0x25FF, 0x2600, 0x26FF, 0};
    font_text = load_one({plat::join(base, "assets/fonts/DejaVuSans.ttf"), plat::join(base, "fonts/DejaVuSans.ttf"),
#ifdef _WIN32
                          "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf",
#else
                          "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
#endif
                         }, size, ranges, false);
    if (!font_text) font_text = io.Fonts->AddFontDefault();
    font_pixel = load_one({plat::join(base, "assets/fonts/PressStart2P-Regular.ttf"), plat::join(base, "fonts/PressStart2P-Regular.ttf")}, size, ranges, true);
    font_head = load_one({plat::join(base, "assets/fonts/PixelifySans.ttf"), plat::join(base, "fonts/PixelifySans.ttf")}, size, ranges, false);
    if (!font_pixel) font_pixel = font_text;       // (an old game folder without the new fonts)
    if (!font_head) font_head = font_pixel;
    io.FontDefault = font_text;
    base_size = size;
    ImGui::GetStyle().FontSizeBase = size;
}

// the pixel font is drawn on an 8-pixel grid: sizes snap to multiples of 8 so every dot stays square
void push_pixel(float mult) {
    const float want = base_size * mult * 0.72f * ImGui::GetStyle().FontScaleMain;
    const float snapped = std::max(8.f, std::round(want / 8.f) * 8.f);
    ImGui::PushFont(font_pixel, snapped / std::max(0.01f, ImGui::GetStyle().FontScaleMain));
}
void push_head(float mult) { ImGui::PushFont(font_head, base_size * mult * 1.08f); }

// ------------------------------------------------------------------ themes
bool theme_gb = false, theme_gbc = true, theme_retro = false;
const char* theme_ids[2] = {"gb", "gbc"};
const char* theme_names[2] = {"GB clássico (cinza e tela verde)", "GB Color (carcaça colorida)"};

static const Shell kShells[] = {
    {"uva", "Uva (roxo)", IM_COL32(104, 64, 178, 255)},
    {"morango", "Morango (vermelho)", IM_COL32(206, 52, 88, 255)},
    {"petroleo", "Azul-petróleo", IM_COL32(24, 142, 168, 255)},
    {"kiwi", "Kiwi (verde-limão)", IM_COL32(120, 168, 28, 255)},
    {"amarelo", "Dente-de-leão (amarelo)", IM_COL32(226, 178, 26, 255)},
    {"atomico", "Atômico (transparente)", IM_COL32(126, 104, 176, 255)},
};
const Shell* shells(int* count) { if (count) *count = (int)(sizeof kShells / sizeof kShells[0]); return kShells; }

static Pal P;
const Pal& pal() { return P; }
static unsigned acc[5];
unsigned accent(int i) { return acc[((i % 5) + 5) % 5]; }

static ImVec4 v4(ImU32 c, float a = -1) { ImVec4 v = ImGui::ColorConvertU32ToFloat4(c); if (a >= 0) v.w = a; return v; }
static ImVec4 rgb(int r, int g, int b, float a = 1.f) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a); }
static ImVec4 mix(ImVec4 a, ImVec4 b, float t) { return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t); }
static ImU32 u32(ImVec4 v) { return ImGui::ColorConvertFloat4ToU32(v); }
static float luma(ImVec4 v) { return 0.299f * v.x + 0.587f * v.y + 0.114f * v.z; }

void apply_theme(const std::string& theme_in, const std::string& shell_id) {
    const std::string theme = theme_in == "gb" ? "gb" : "gbc";
    theme_gb = theme == "gb";
    theme_gbc = !theme_gb;
    theme_retro = false;
    ImGuiStyle& s = ImGui::GetStyle();
    const float fsb = s.FontSizeBase;
    s = ImGuiStyle();
    s.FontSizeBase = fsb;
    ImVec4* c = s.Colors;
    // the screen of the grey handheld (also the LCD drawn by both themes)
    P.lcd[0] = IM_COL32(8, 24, 32, 255); P.lcd[1] = IM_COL32(52, 104, 86, 255); P.lcd[2] = IM_COL32(136, 192, 112, 255); P.lcd[3] = IM_COL32(224, 248, 208, 255);
    P.led = IM_COL32(232, 40, 52, 255);
    if (theme_gb) {
        // ---------------------------------------------------------------- GB: light grey shell
        P.light = true;
        const ImVec4 shell = rgb(200, 196, 190), shell_d = rgb(172, 167, 162), shell_l = rgb(222, 219, 214);
        const ImVec4 navy = rgb(34, 38, 92), green_d = rgb(8, 24, 32), magenta = rgb(156, 38, 89);
        P.shell = u32(shell); P.shell_dark = u32(shell_d); P.shell_light = u32(shell_l);
        P.print = u32(navy);
        P.key_a = u32(magenta); P.key_b = u32(rgb(140, 32, 80));
        P.card = u32(rgb(198, 228, 176)); P.card_hover = u32(rgb(214, 240, 196)); P.card_edge = u32(rgb(52, 104, 86));
        P.card_text = u32(green_d); P.card_dim = u32(rgb(40, 84, 70));
        P.ok = rgb(24, 112, 70); P.warn = rgb(150, 92, 0); P.err = rgb(178, 30, 40); P.info = rgb(40, 60, 150); P.dim = rgb(92, 90, 104); P.text = navy;
        acc[0] = u32(magenta); acc[1] = u32(navy); acc[2] = P.lcd[1]; acc[3] = P.lcd[2]; acc[4] = u32(rgb(110, 104, 140));
        s.WindowRounding = 6; s.ChildRounding = 6; s.FrameRounding = 4; s.PopupRounding = 4; s.GrabRounding = 3; s.TabRounding = 4; s.ScrollbarRounding = 4;
        s.WindowBorderSize = 1; s.ChildBorderSize = 1; s.FrameBorderSize = 1; s.PopupBorderSize = 1; s.TabBorderSize = 0;
        s.FramePadding = ImVec2(10, 6); s.ItemSpacing = ImVec2(10, 8); s.WindowPadding = ImVec2(14, 12);
        c[ImGuiCol_Text] = navy;
        c[ImGuiCol_TextDisabled] = rgb(110, 108, 124);
        c[ImGuiCol_WindowBg] = shell;
        c[ImGuiCol_ChildBg] = rgb(190, 186, 180, 0.6f);
        c[ImGuiCol_PopupBg] = shell_l;
        c[ImGuiCol_MenuBarBg] = shell_d;
        c[ImGuiCol_Border] = rgb(128, 124, 136, 0.8f);
        c[ImGuiCol_BorderShadow] = rgb(255, 255, 255, 0.35f);
        c[ImGuiCol_FrameBg] = rgb(214, 236, 200);          // pale screen
        c[ImGuiCol_FrameBgHovered] = rgb(196, 226, 178);
        c[ImGuiCol_FrameBgActive] = rgb(136, 192, 112);
        c[ImGuiCol_Button] = rgb(176, 172, 186);
        c[ImGuiCol_ButtonHovered] = rgb(192, 188, 204);
        c[ImGuiCol_ButtonActive] = rgb(150, 146, 162);
        c[ImGuiCol_Header] = rgb(136, 192, 112, 0.55f);
        c[ImGuiCol_HeaderHovered] = rgb(136, 192, 112, 0.85f);
        c[ImGuiCol_HeaderActive] = rgb(120, 180, 98);
        c[ImGuiCol_CheckMark] = green_d;
        c[ImGuiCol_SliderGrab] = magenta;
        c[ImGuiCol_SliderGrabActive] = rgb(186, 50, 110);
        c[ImGuiCol_Separator] = rgb(128, 124, 136, 0.7f);
        c[ImGuiCol_SeparatorHovered] = magenta;
        c[ImGuiCol_SeparatorActive] = magenta;
        c[ImGuiCol_ResizeGrip] = rgb(128, 124, 136, 0.4f);
        c[ImGuiCol_ResizeGripHovered] = magenta;
        c[ImGuiCol_ResizeGripActive] = magenta;
        c[ImGuiCol_Tab] = shell_d;
        c[ImGuiCol_TabHovered] = rgb(160, 208, 136);
        c[ImGuiCol_TabSelected] = rgb(136, 192, 112);
        c[ImGuiCol_TabSelectedOverline] = magenta;
        c[ImGuiCol_TabDimmed] = shell_d;
        c[ImGuiCol_TabDimmedSelected] = rgb(186, 214, 168);
        c[ImGuiCol_TabDimmedSelectedOverline] = rgb(128, 124, 136);
        c[ImGuiCol_TitleBg] = shell_d;
        c[ImGuiCol_TitleBgActive] = rgb(136, 192, 112);
        c[ImGuiCol_TitleBgCollapsed] = shell_d;
        c[ImGuiCol_ScrollbarBg] = rgb(180, 176, 170, 0.6f);
        c[ImGuiCol_ScrollbarGrab] = rgb(140, 136, 150);
        c[ImGuiCol_ScrollbarGrabHovered] = rgb(120, 116, 132);
        c[ImGuiCol_ScrollbarGrabActive] = magenta;
        c[ImGuiCol_PlotLines] = green_d;
        c[ImGuiCol_PlotHistogram] = rgb(52, 104, 86);
        c[ImGuiCol_PlotHistogramHovered] = magenta;
        c[ImGuiCol_TableHeaderBg] = rgb(176, 172, 186);
        c[ImGuiCol_TableBorderStrong] = rgb(128, 124, 136);
        c[ImGuiCol_TableBorderLight] = rgb(160, 156, 168);
        c[ImGuiCol_TableRowBg] = rgb(0, 0, 0, 0);
        c[ImGuiCol_TableRowBgAlt] = rgb(255, 255, 255, 0.18f);
        c[ImGuiCol_TextSelectedBg] = rgb(136, 192, 112, 0.7f);
        c[ImGuiCol_DragDropTarget] = magenta;
        c[ImGuiCol_NavCursor] = magenta;
        c[ImGuiCol_ModalWindowDimBg] = rgb(40, 40, 50, 0.45f);
        c[ImGuiCol_DockingPreview] = rgb(156, 38, 89, 0.5f);
        c[ImGuiCol_DockingEmptyBg] = shell_d;
    } else {
        // ---------------------------------------------------------------- GBC: dark body tinted by the shell
        P.light = false;
        const Shell* sh = &kShells[0];
        for (auto& k : kShells) if (shell_id == k.id) sh = &k;
        const bool atomic = !strcmp(sh->id, "atomico");
        ImVec4 base = v4(sh->color);
        // keys with white text: very bright shells are darkened a little
        ImVec4 key = luma(base) > 0.55f ? mix(base, rgb(0, 0, 0), 0.30f) : base;
        const ImVec4 night = rgb(14, 12, 26);
        const ImVec4 body = mix(night, base, 0.16f), body2 = mix(night, base, 0.24f), body3 = mix(night, base, 0.34f);
        P.shell = u32(base); P.shell_dark = u32(mix(base, rgb(0, 0, 0), 0.35f)); P.shell_light = u32(mix(base, rgb(255, 255, 255), 0.30f));
        P.print = IM_COL32(240, 236, 255, 255);
        P.key_a = IM_COL32(40, 36, 60, 255); P.key_b = IM_COL32(40, 36, 60, 255);
        P.card = u32(ImVec4(body3.x, body3.y, body3.z, atomic ? 0.82f : 0.95f)); P.card_hover = u32(mix(body3, key, 0.35f));
        P.card_edge = u32(key); P.card_text = IM_COL32(255, 255, 255, 255); P.card_dim = IM_COL32(200, 194, 220, 255);
        P.ok = rgb(110, 224, 140); P.warn = rgb(255, 204, 80); P.err = rgb(255, 110, 110); P.info = rgb(150, 190, 255); P.dim = rgb(170, 164, 190); P.text = rgb(244, 240, 255);
        // berry, grape, kiwi, dandelion, teal
        acc[0] = IM_COL32(214, 44, 86, 255); acc[1] = IM_COL32(124, 78, 206, 255); acc[2] = IM_COL32(140, 196, 30, 255); acc[3] = IM_COL32(244, 196, 26, 255); acc[4] = IM_COL32(28, 164, 190, 255);
        const float wa = atomic ? 0.88f : 0.97f;
        s.WindowRounding = 12; s.ChildRounding = 10; s.FrameRounding = 10; s.PopupRounding = 10; s.GrabRounding = 10; s.TabRounding = 8; s.ScrollbarRounding = 10;
        s.WindowBorderSize = 1; s.ChildBorderSize = 0; s.FrameBorderSize = 0; s.PopupBorderSize = 1; s.TabBorderSize = 0;
        s.FramePadding = ImVec2(12, 6); s.ItemSpacing = ImVec2(10, 8); s.WindowPadding = ImVec2(14, 12);
        c[ImGuiCol_Text] = P.text;
        c[ImGuiCol_TextDisabled] = rgb(160, 152, 186);
        c[ImGuiCol_WindowBg] = ImVec4(body.x, body.y, body.z, wa);
        c[ImGuiCol_ChildBg] = ImVec4(body2.x, body2.y, body2.z, 0.75f);
        c[ImGuiCol_PopupBg] = ImVec4(body2.x, body2.y, body2.z, 0.99f);
        c[ImGuiCol_MenuBarBg] = mix(night, base, 0.30f);
        c[ImGuiCol_Border] = ImVec4(key.x, key.y, key.z, 0.40f);
        c[ImGuiCol_BorderShadow] = rgb(0, 0, 0, 0);
        c[ImGuiCol_FrameBg] = mix(night, base, 0.28f);
        c[ImGuiCol_FrameBgHovered] = mix(night, base, 0.40f);
        c[ImGuiCol_FrameBgActive] = mix(night, base, 0.50f);
        c[ImGuiCol_Button] = key;
        c[ImGuiCol_ButtonHovered] = mix(key, rgb(255, 255, 255), 0.16f);
        c[ImGuiCol_ButtonActive] = mix(key, rgb(0, 0, 0), 0.25f);
        c[ImGuiCol_Header] = ImVec4(key.x, key.y, key.z, 0.50f);
        c[ImGuiCol_HeaderHovered] = ImVec4(key.x, key.y, key.z, 0.78f);
        c[ImGuiCol_HeaderActive] = key;
        c[ImGuiCol_CheckMark] = v4(acc[2]);
        c[ImGuiCol_SliderGrab] = v4(acc[3]);
        c[ImGuiCol_SliderGrabActive] = mix(v4(acc[3]), rgb(255, 255, 255), 0.25f);
        c[ImGuiCol_Separator] = ImVec4(key.x, key.y, key.z, 0.45f);
        c[ImGuiCol_SeparatorHovered] = v4(acc[3]);
        c[ImGuiCol_SeparatorActive] = v4(acc[3]);
        c[ImGuiCol_ResizeGrip] = ImVec4(key.x, key.y, key.z, 0.35f);
        c[ImGuiCol_ResizeGripHovered] = v4(acc[3]);
        c[ImGuiCol_ResizeGripActive] = v4(acc[3]);
        c[ImGuiCol_Tab] = mix(night, base, 0.26f);
        c[ImGuiCol_TabHovered] = mix(key, rgb(255, 255, 255), 0.10f);
        c[ImGuiCol_TabSelected] = key;
        c[ImGuiCol_TabSelectedOverline] = v4(acc[3]);
        c[ImGuiCol_TabDimmed] = mix(night, base, 0.20f);
        c[ImGuiCol_TabDimmedSelected] = mix(night, base, 0.42f);
        c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(key.x, key.y, key.z, 0.6f);
        c[ImGuiCol_TitleBg] = mix(night, base, 0.22f);
        c[ImGuiCol_TitleBgActive] = mix(night, base, 0.45f);
        c[ImGuiCol_TitleBgCollapsed] = mix(night, base, 0.22f);
        c[ImGuiCol_ScrollbarBg] = ImVec4(body.x, body.y, body.z, 0.5f);
        c[ImGuiCol_ScrollbarGrab] = ImVec4(key.x, key.y, key.z, 0.75f);
        c[ImGuiCol_ScrollbarGrabHovered] = key;
        c[ImGuiCol_ScrollbarGrabActive] = v4(acc[3]);
        c[ImGuiCol_PlotLines] = v4(acc[4]);
        c[ImGuiCol_PlotHistogram] = v4(acc[2]);
        c[ImGuiCol_PlotHistogramHovered] = v4(acc[3]);
        c[ImGuiCol_TableHeaderBg] = mix(night, base, 0.40f);
        c[ImGuiCol_TableBorderStrong] = ImVec4(key.x, key.y, key.z, 0.5f);
        c[ImGuiCol_TableBorderLight] = ImVec4(key.x, key.y, key.z, 0.25f);
        c[ImGuiCol_TableRowBg] = rgb(0, 0, 0, 0);
        c[ImGuiCol_TableRowBgAlt] = rgb(255, 255, 255, 0.04f);
        c[ImGuiCol_TextSelectedBg] = ImVec4(key.x, key.y, key.z, 0.6f);
        c[ImGuiCol_DragDropTarget] = v4(acc[3]);
        c[ImGuiCol_NavCursor] = v4(acc[3]);
        c[ImGuiCol_ModalWindowDimBg] = rgb(6, 4, 14, 0.65f);
        c[ImGuiCol_DockingPreview] = ImVec4(key.x, key.y, key.z, 0.55f);
        c[ImGuiCol_DockingEmptyBg] = mix(night, base, 0.12f);
    }
}

void apply_style(bool, const char* theme) { apply_theme(theme && !strcmp(theme, "gb") ? "gb" : "gbc", "uva"); }

// ------------------------------------------------------------------ drawing helpers
void title(const char* text, float mult) {
    push_pixel(mult);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImU32 sh = P.light ? IM_COL32(255, 255, 255, 140) : IM_COL32(0, 0, 0, 150);
    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + 2, p.y + 2), sh, text);
    ImGui::TextUnformatted(text);
    pop_font();
}

void stripe(ImDrawList* dl, float x0, float x1, float y, float h) {
    if (theme_gb) {
        // the two lines of the grey handheld's screen frame
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + h), accent(0));
        dl->AddRectFilled(ImVec2(x0, y + h + 2), ImVec2(x1, y + h * 2 + 2), accent(1));
    } else {
        const float w = (x1 - x0) / 5;
        for (int i = 0; i < 5; i++) dl->AddRectFilled(ImVec2(x0 + i * w, y), ImVec2(x0 + (i + 1) * w + (i < 4 ? 1 : 0), y + h), accent(i));
    }
}

void section(const char* text) {
    ImGui::Spacing();
    push_pixel(0.95f);
    ImGui::TextUnformatted(text);
    pop_font();
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    stripe(ImGui::GetWindowDrawList(), p.x, p.x + std::min(w, 260.f), p.y - 2, 2.f);
    ImGui::Dummy(ImVec2(1, theme_gb ? 6 : 3));
}

void led(ImDrawList* dl, ImVec2 c, float r, bool on) {
    if (on) dl->AddCircleFilled(c, r * 2.2f, (P.led & 0x00FFFFFF) | (40u << 24));
    dl->AddCircleFilled(c, r, on ? P.led : IM_COL32(90, 30, 34, 255));
    dl->AddCircleFilled(ImVec2(c.x - r * 0.35f, c.y - r * 0.35f), r * 0.35f, IM_COL32(255, 255, 255, on ? 150 : 40));
}

void lcd_glass(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    // faint horizontal lines (like the rows of dots of a small LCD) and a light glow at the top
    dl->PushClipRect(a, b, true);
    for (float y = std::floor(a.y) + 1; y < b.y; y += 3) dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), IM_COL32(0, 0, 0, 14));
    const float gh = (b.y - a.y) * 0.45f;
    dl->AddRectFilledMultiColor(a, ImVec2(b.x, a.y + gh), IM_COL32(255, 255, 255, 34), IM_COL32(255, 255, 255, 34), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0));
    dl->PopClipRect();
}

void lcd_frame(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding) {
    const ImU32 bezel = theme_gb ? IM_COL32(86, 88, 104, 255) : IM_COL32(32, 30, 44, 255);
    dl->AddRectFilled(a, b, bezel, rounding);
    const ImVec2 ia(a.x + 6, a.y + 6), ib(b.x - 6, b.y - 6);
    dl->AddRectFilled(ia, ib, P.lcd[3], rounding * 0.4f);
    lcd_glass(dl, ia, ib);
}

// ------------------------------------------------------------------ sounds
static SDL_AudioDeviceID sfx_dev = 0;
static bool sfx_on = true, sfx_failed = false;
void sfx_enable(bool on) { sfx_on = on; }
bool sfx_enabled() { return sfx_on; }
void sfx(Sfx kind) {
    if (!sfx_on || sfx_failed) return;
    const int rate = 44100;
    if (!sfx_dev) {
        // opened on another thread (on a PC without a sound device it can hang): this sound is skipped
        static std::atomic<int> state{0};          // 0 not started, 1 opening, 2 open, 3 failed
        static SDL_AudioDeviceID opened = 0;
        if (state == 0) {
            if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { sfx_failed = true; return; }
            state = 1;
#ifdef __EMSCRIPTEN__
            {   // (browser: no threads)
                SDL_AudioSpec want = {}, got = {};
                want.freq = 44100; want.format = AUDIO_F32SYS; want.channels = 1; want.samples = 512;
                SDL_AudioDeviceID d = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
                if (d && (got.format != AUDIO_F32SYS || got.channels != 1)) { SDL_CloseAudioDevice(d); d = 0; }
                opened = d; state = d ? 2 : 3;
            }
#else
            std::thread([] {
                SDL_AudioSpec want = {}, got = {};
                want.freq = 44100; want.format = AUDIO_F32SYS; want.channels = 1; want.samples = 512;
                SDL_AudioDeviceID d = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
                if (d && (got.format != AUDIO_F32SYS || got.channels != 1)) { SDL_CloseAudioDevice(d); d = 0; }
                opened = d;
                state = d ? 2 : 3;
            }).detach();
            for (int i = 0; i < 20 && state == 1; i++) SDL_Delay(5);
#endif
        }
        if (state == 3) { sfx_failed = true; return; }
        if (state != 2) return;
        sfx_dev = opened;
        SDL_PauseAudioDevice(sfx_dev, 0);
    }
    std::vector<float> buf;
    // a pulse wave note with a quick decay (the sound of the little handheld's square channels)
    auto note = [&](float hz, float ms, float vol, float duty = 0.25f, float decay = 6.f) {
        const int n = (int)(rate * ms / 1000.f);
        for (int i = 0; i < n; i++) {
            const float t = (float)i / rate, ph = std::fmod(t * hz, 1.f);
            const float env = std::exp(-decay * (float)i / n) * std::min(1.f, i / 60.f);
            buf.push_back((ph < duty ? 1.f : -1.f) * vol * env);
        }
    };
    switch (kind) {
    case SFX_MOVE: note(1760, 28, 0.10f, 0.5f, 3.f); break;
    case SFX_OK: note(1318.5f, 45, 0.11f); note(1975.5f, 70, 0.11f); break;
    case SFX_BACK: note(1318.5f, 45, 0.10f); note(880, 70, 0.10f); break;
    case SFX_ERROR: note(220, 120, 0.12f, 0.5f, 2.f); break;
    case SFX_BOOT: note(1046.5f, 85, 0.13f, 0.5f, 0.5f); note(2093, 600, 0.13f, 0.5f, 4.5f); break;
    }
    if (SDL_GetQueuedAudioSize(sfx_dev) > rate * sizeof(float)) SDL_ClearQueuedAudio(sfx_dev);   // (never pile up)
    SDL_QueueAudio(sfx_dev, buf.data(), (Uint32)(buf.size() * sizeof(float)));
}

// ------------------------------------------------------------------ "power on" animation
void Boot::draw() {
    if (!active_) return;
    if (t0 < 0) t0 = now();
    ImGuiIO& io = ImGui::GetIO();
    double t = now() - t0;
    // any key, button or click: straight to the fade-out
    if (!skip && t > 0.15 && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1) || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
                              ImGui::IsKeyPressed(ImGuiKey_Space) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown) || ImGui::IsKeyPressed(ImGuiKey_GamepadStart))) {
        skip = true; t0 = now() - 1.95; t = 1.95;
    }
    const double DROP = 0.25, LAND = 1.15, HOLD = 1.95, END = 2.35;
    if (t >= END) { active_ = false; return; }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetForegroundDrawList(vp);
    const float fade = t < HOLD ? 1.f : 1.f - (float)((t - HOLD) / (END - HOLD));
    auto al = [&](ImU32 c, float k = 1.f) { return (c & 0x00FFFFFF) | ((ImU32)(((c >> 24) & 0xFF) * fade * k) << 24); };
    const ImVec2 A = vp->Pos, B(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);
    // the shell, then the screen frame in the middle
    const ImU32 body = theme_gb ? P.shell : IM_COL32((P.shell & 0xFF) * 3 / 10, ((P.shell >> 8) & 0xFF) * 3 / 10, ((P.shell >> 16) & 0xFF) * 3 / 10, 255);
    dl->AddRectFilled(A, B, al(body));
    const float W = std::min(560.f, vp->Size.x * 0.7f), H = std::min(300.f, vp->Size.y * 0.5f);
    const ImVec2 c(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2);
    const ImVec2 fa(c.x - W / 2, c.y - H / 2), fb(c.x + W / 2, c.y + H / 2);
    dl->AddRectFilled(ImVec2(fa.x + 4, fa.y + 6), ImVec2(fb.x + 4, fb.y + 6), al(IM_COL32(0, 0, 0, 60)), 14);
    dl->AddRectFilled(fa, fb, al(theme_gb ? IM_COL32(86, 88, 104, 255) : IM_COL32(28, 26, 40, 255)), 14);
    ui::stripe(dl, fa.x + 20, fb.x - 20, fa.y + 12, 2.f);
    const ImVec2 la(fa.x + 44, fa.y + 34), lb(fb.x - 44, fb.y - 34);
    // the screen lights up during the first moments
    const float on = (float)std::min(1.0, t / DROP);
    const ImVec4 l3 = ImGui::ColorConvertU32ToFloat4(P.lcd[3]), l0 = ImGui::ColorConvertU32ToFloat4(P.lcd[1]);
    const ImU32 glass = ImGui::ColorConvertFloat4ToU32(ImVec4(l0.x + (l3.x - l0.x) * on, l0.y + (l3.y - l0.y) * on, l0.z + (l3.z - l0.z) * on, 1.f));
    dl->AddRectFilled(la, lb, al(glass), 3);
    // power light
    const ImVec2 lc(fa.x + 22, (la.y + lb.y) / 2);
    dl->AddCircleFilled(lc, 9, al(IM_COL32(232, 40, 52, 50)));
    dl->AddCircleFilled(lc, 4.5f, al(t > 0.05 ? P.led : IM_COL32(90, 30, 34, 255)));
    // the name drops from the top of the screen to the middle
    float fs = 8.f * std::max(2.f, std::floor((lb.x - la.x) / (8.f * (float)title.size() * 1.25f)));
    fs = std::min(fs, 40.f);
    const ImVec2 ts = font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, title.c_str());
    const float y_end = (la.y + lb.y) / 2 - ts.y / 2 - (subtitle.empty() ? 0 : fs * 0.5f);
    const float k = t < DROP ? 0.f : (float)std::min(1.0, (t - DROP) / (LAND - DROP));
    const float y = la.y - ts.y + (y_end - (la.y - ts.y)) * k;    // linear, like the old boot screens
    dl->PushClipRect(la, lb, true);
    dl->AddText(font_pixel, fs, ImVec2(c.x - ts.x / 2, std::round(y)), al(P.lcd[0]), title.c_str());
    if (t >= LAND && !subtitle.empty()) {
        const float sf = std::max(8.f, std::round(fs * 0.4f / 8.f) * 8.f);
        const ImVec2 ss = font_pixel->CalcTextSizeA(sf, FLT_MAX, 0, subtitle.c_str());
        const float a2 = (float)std::min(1.0, (t - LAND) / 0.25);
        dl->AddText(font_pixel, sf, ImVec2(c.x - ss.x / 2, y_end + ts.y + sf * 0.9f), al(P.lcd[1], a2), subtitle.c_str());
    }
    dl->PopClipRect();
    lcd_glass(dl, la, lb);
    if (t >= LAND && !chimed) { chimed = true; if (!skip) sfx(SFX_BOOT); }
    (void)io;
}

bool key_button(const char* id, const char* label, float r, bool b_key) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float lh = ImGui::GetTextLineHeight();
    const bool pressed = ImGui::InvisibleButton("k", ImVec2(r * 2 + 4, r * 2 + lh + 6));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 c(p.x + r + 2, p.y + r + 2);
    ImU32 base = theme_gb ? (b_key ? P.key_b : P.key_a) : (b_key ? accent(0) : accent(1));
    dl->AddCircleFilled(ImVec2(c.x + 1.5f, c.y + 2.5f), r, IM_COL32(0, 0, 0, 70));
    dl->AddCircleFilled(act ? ImVec2(c.x + 1, c.y + 1.5f) : c, r, hov ? u32(mix(v4(base), rgb(255, 255, 255), 0.15f)) : base);
    dl->AddCircle(c, r, IM_COL32(0, 0, 0, 60), 0, 1.5f);
    push_pixel(0.8f);
    ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(c.x - ts.x / 2, p.y + r * 2 + 6), u32(P.text), label);
    pop_font();
    ImGui::PopID();
    return pressed;
}

bool pill_button(const char* label, ImVec2 size) {
    push_pixel(0.75f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 100.f);
    ImGui::PushStyleColor(ImGuiCol_Button, theme_gb ? rgb(130, 128, 142) : v4(P.shell_dark));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme_gb ? rgb(150, 148, 162) : v4(P.shell));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme_gb ? rgb(110, 108, 122) : v4(P.shell_dark));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    const bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();
    pop_font();
    return r;
}

void title_bar(SDL_Window* w) {
#ifdef _WIN32
    SDL_SysWMinfo info; SDL_VERSION(&info.version);
    if (!w || !SDL_GetWindowWMInfo(w, &info)) return;
    static HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT(WINAPI * SetAttr)(HWND, DWORD, LPCVOID, DWORD);
    SetAttr set = (SetAttr)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (!set) return;
    HWND h = info.info.win.window;
    BOOL dark = P.light ? FALSE : TRUE;
    if (set(h, 20, &dark, sizeof dark) != S_OK) set(h, 19, &dark, sizeof dark);   // 19 on older Windows 10
    // Windows 11: caption in the shell colour (COLORREF is 0x00BBGGRR)
    auto ref = [](ImU32 c) { return (DWORD)(c & 0x00FFFFFF); };   // (ImU32 is already 0xAABBGGRR)
    ImU32 cap = P.light ? P.shell : ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_MenuBarBg]);
    DWORD caption = ref(cap), text = ref(P.light ? P.print : IM_COL32(244, 240, 255, 255));
    set(h, 35, &caption, sizeof caption);
    set(h, 36, &text, sizeof text);
#else
    (void)w;
#endif
}

// ------------------------------------------------------------------ icons
float icon_size(float size) {
    if (size <= 0) size = ImGui::GetTextLineHeight();
    return std::max(16.f, std::floor(size / 16.f + 0.25f) * 16.f);
}

void draw_icon(ImDrawList* dl, ImVec2 p, Icon ic, float size, ImU32 fill, ImU32 shade) {
    if (ic < 0 || ic >= IC_COUNT) return;
    const float k = icon_size(size) / 16.f;
    p.x = std::floor(p.x); p.y = std::floor(p.y);
    const float alpha = ImGui::GetStyle().Alpha;
    auto fade = [&](ImU32 c) { return (c & 0x00FFFFFF) | ((ImU32)(((c >> 24) & 0xFF) * alpha) << 24); };
    const ImU32 ink = fade(theme_gb ? IM_COL32(8, 24, 32, 255) : IM_COL32(16, 12, 30, 255));
    const ImU32 lit = fade(fill ? fill : theme_gb ? IM_COL32(248, 250, 240, 255) : IM_COL32(246, 242, 255, 255));
    const ImU32 shd = fade(shade ? shade : theme_gb ? P.lcd[2] : accent(3));
    for (int y = 0; y < 16; y++) {
        const char* row = icon_rows[ic][y];
        int x = 0;
        while (x < 16) {                                       // runs of one colour: one rectangle each
            const char c = row[x];
            int e = x + 1;
            while (e < 16 && row[e] == c) e++;
            if (c != '.') {
                const ImU32 col = c == '#' ? ink : c == '+' ? shd : lit;
                dl->AddRectFilled(ImVec2(p.x + x * k, p.y + y * k), ImVec2(p.x + e * k, p.y + (y + 1) * k), col);
            }
            x = e;
        }
    }
}

void icon(Icon ic, float size, ImU32 fill, ImU32 shade) {
    const float s = icon_size(size);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(s, s));
    draw_icon(ImGui::GetWindowDrawList(), p, ic, s, fill, shade);
}

bool icon_button(Icon ic, const char* label, ImVec2 size, bool primary) {
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& st = ImGui::GetStyle();
    const float is = icon_size(ImGui::GetTextLineHeight());
    const char* end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, end);
    const float gap = ts.x > 0 ? 7.f : 0.f;
    const float h = std::max(ImGui::GetFrameHeight(), is + 8);
    float w = size.x > 0 ? size.x : size.x < 0 ? ImGui::GetContentRegionAvail().x : st.FramePadding.x * 2 + is + gap + ts.x;
    ImGui::PushID(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton("b", ImVec2(w, size.y > 0 ? size.y : h));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const bool disabled = (g.CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + w, p.y + (size.y > 0 ? size.y : h));
    ImVec4 bg = st.Colors[act ? ImGuiCol_ButtonActive : hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button];
    if (primary) bg = theme_gb ? (act ? ImVec4(0.30f, 0.62f, 0.42f, 1) : hov ? ImVec4(0.58f, 0.80f, 0.50f, 1) : ImVec4(0.53f, 0.75f, 0.44f, 1))
                               : ImGui::ColorConvertU32ToFloat4(act ? P.shell_dark : hov ? P.shell_light : accent(2));
    bg.w *= st.Alpha * (disabled ? st.DisabledAlpha : 1.f);
    // a little press: the key goes down 1 pixel
    const float dy = act ? 1.f : 0.f;
    if (!act && !disabled) dl->AddRectFilled(ImVec2(p.x, p.y + 2), ImVec2(q.x, q.y + 2), IM_COL32(0, 0, 0, theme_gb ? 40 : 70), st.FrameRounding);
    dl->AddRectFilled(ImVec2(p.x, p.y + dy), ImVec2(q.x, q.y + dy), ImGui::ColorConvertFloat4ToU32(bg), st.FrameRounding);
    if (st.FrameBorderSize > 0) dl->AddRect(ImVec2(p.x, p.y + dy), ImVec2(q.x, q.y + dy), ImGui::GetColorU32(ImGuiCol_Border), st.FrameRounding);
    const float cw = is + gap + ts.x;
    const float x0 = size.x != 0 ? p.x + std::max(st.FramePadding.x, (w - cw) / 2) : p.x + st.FramePadding.x;
    const float cy = (p.y + q.y) / 2 + dy;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, st.Alpha * (disabled ? st.DisabledAlpha : 1.f));
    draw_icon(dl, ImVec2(x0, cy - is / 2), ic, is);
    ImU32 tc = ImGui::GetColorU32(ImGuiCol_Text);
    if (primary) tc = theme_gb ? IM_COL32(8, 24, 32, 255) : IM_COL32(255, 255, 255, 255);
    if (disabled) tc = (tc & 0x00FFFFFF) | ((ImU32)(((tc >> 24) & 0xFF) * st.DisabledAlpha) << 24);
    dl->AddText(ImVec2(x0 + is + gap, cy - ts.y / 2), tc, label, end);
    ImGui::PopStyleVar();
    ImGui::PopID();
    return pressed;
}

bool menu_item(Icon ic, const char* label, const char* shortcut, bool selected, bool enabled) {
    const float is = 16.f;
    const float sp = ImGui::CalcTextSize(" ").x;
    std::string padded(std::max(1, (int)std::ceil((is + 8) / std::max(1.f, sp))), ' ');
    padded += label;
    const bool r = ImGui::MenuItem(padded.c_str(), shortcut, selected, enabled);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (enabled ? 1.f : ImGui::GetStyle().DisabledAlpha));
    draw_icon(ImGui::GetWindowDrawList(), ImVec2(a.x, (a.y + b.y) / 2 - is / 2), ic, is);
    ImGui::PopStyleVar();
    return r;
}

void section(Icon ic, const char* text) {
    ImGui::Spacing();
    const float is = 16.f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    push_pixel(0.95f);
    const float lh = ImGui::GetTextLineHeight();
    ImGui::SetCursorScreenPos(ImVec2(p.x + is + 8, p.y + std::max(0.f, (is - lh) / 2)));
    ImGui::TextUnformatted(text);
    pop_font();
    draw_icon(ImGui::GetWindowDrawList(), ImVec2(p.x, p.y + std::min(0.f, (lh - is) / 2)), ic, is);
    ImVec2 q = ImGui::GetCursorScreenPos();
    q.x = p.x;
    const float w = ImGui::GetContentRegionAvail().x;
    stripe(ImGui::GetWindowDrawList(), q.x, q.x + std::min(w, 260.f), std::max(q.y, p.y + is + 2) - 2, 2.f);
    ImGui::SetCursorScreenPos(ImVec2(q.x, std::max(q.y, p.y + is + 4)));
    ImGui::Dummy(ImVec2(1, theme_gb ? 6 : 3));
}

void subsection(Icon ic, const char* text) {
    ImGui::Spacing();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float is = 16.f;
    push_head(1.05f);
    const float lh = ImGui::GetTextLineHeight();
    const float h = std::max(lh, is);
    draw_icon(ImGui::GetWindowDrawList(), ImVec2(p.x, p.y + (h - is) / 2), ic, is);
    ImGui::SetCursorScreenPos(ImVec2(p.x + is + 8, p.y + (h - lh) / 2));
    ImGui::TextUnformatted(text);
    const float tx = ImGui::GetItemRectMax().x;
    pop_font();
    const float x1 = p.x + ImGui::GetContentRegionAvail().x + (ImGui::GetCursorScreenPos().x - p.x);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(tx + 10, p.y + h / 2), ImVec2(std::max(tx + 10, x1), p.y + h / 2), ImGui::GetColorU32(ImGuiCol_Separator), 1.f);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + 6));
}

void stepper(const char* const* names, const bool* done, int n) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float row = std::max(ImGui::GetTextLineHeight(), 16.f) + 8;
    const ImU32 ok = theme_gb ? P.lcd[1] : accent(2);
    for (int i = 0; i < n; i++) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 c(p.x + 10, p.y + row / 2);
        if (i + 1 < n) dl->AddLine(ImVec2(c.x, c.y + 10), ImVec2(c.x, c.y + row - 10), done[i] && done[i + 1] ? ok : ImGui::GetColorU32(ImGuiCol_Separator), 2.f);
        if (done[i]) {
            dl->AddRectFilled(ImVec2(c.x - 10, c.y - 10), ImVec2(c.x + 10, c.y + 10), ok, theme_gb ? 2.f : 6.f);
            draw_icon(dl, ImVec2(c.x - 8, c.y - 8), IC_CHECK, 16, IM_COL32(255, 255, 255, 255));
        } else {
            dl->AddRect(ImVec2(c.x - 9, c.y - 9), ImVec2(c.x + 9, c.y + 9), ImGui::GetColorU32(ImGuiCol_TextDisabled), theme_gb ? 2.f : 6.f, 0, 1.5f);
            char num[4]; snprintf(num, sizeof num, "%d", i + 1);
            const ImVec2 ns = font_pixel->CalcTextSizeA(8, FLT_MAX, 0, num);
            dl->AddText(font_pixel, 8, ImVec2(std::round(c.x - ns.x / 2), std::round(c.y - ns.y / 2)), ImGui::GetColorU32(ImGuiCol_TextDisabled), num);
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x + 30, p.y + (row - ImGui::GetTextLineHeight()) / 2));
        if (done[i]) ImGui::TextUnformatted(names[i]); else ImGui::TextDisabled("%s", names[i]);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + row));
    }
    ImGui::Dummy(ImVec2(1, 2));
}

void status_line(int level, const char* text) {
    static const Icon ics[4] = {IC_CHECK, IC_WARN, IC_CLOSE, IC_INFO};
    const ImVec4 cols[4] = {P.ok, P.warn, P.err, P.info};
    const int l = std::max(0, std::min(3, level));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    draw_icon(ImGui::GetWindowDrawList(), ImVec2(p.x, p.y + 1), ics[l], 16, ImGui::ColorConvertFloat4ToU32(cols[l]));
    ImGui::SetCursorScreenPos(ImVec2(p.x + 24, p.y));
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

float ease_out(float t) { t = std::max(0.f, std::min(1.f, t)); return 1 - (1 - t) * (1 - t) * (1 - t); }
double now() { return SDL_GetTicks64() / 1000.0; }

std::string key_name(SDL_Scancode sc) { const char* n = SDL_GetScancodeName(sc); return n && *n ? n : "?"; }
SDL_Scancode key_from_name(const std::string& s) { return SDL_GetScancodeFromName(s.c_str()); }

void badge(const char* text, ImU32 color) {
    push_pixel(0.7f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + ts.x + 16, p.y + ts.y + 10), color, theme_gb ? 3.f : 6.f);
    dl->AddText(ImVec2(p.x + 8, p.y + 5), IM_COL32(255, 255, 255, 255), text);
    ImGui::Dummy(ImVec2(ts.x + 16, ts.y + 10));
    pop_font();
}

// ------------------------------------------------------------------ narrow screens (phones)
bool stack_labels = false;

const char* L(const char* label) {
    if (!stack_labels) return label;
    // the label goes on its own line, the widget takes the whole width under it
    const char* end = ImGui::FindRenderedTextEnd(label);
    if (end == label) return label;              // (no visible label)
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(label, end);
    ImGui::PopTextWrapPos();
    ImGui::SetNextItemWidth(-FLT_MIN);
    static char buf[8][256];
    static int k = 0;
    k = (k + 1) & 7;
    snprintf(buf[k], sizeof buf[k], "##%s", label);
    return buf[k];
}

bool check(const char* label, bool* v) {
    if (!stack_labels) return ImGui::Checkbox(label, v);
    // a long text next to the box wraps onto more lines instead of being cut; touching it also toggles
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImGui::PushID(label);
    bool ch = ImGui::Checkbox("##c", v);
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(label, end);
    ImGui::PopTextWrapPos();
    if (ImGui::IsItemClicked()) { *v = !*v; ch = true; }
    ImGui::PopID();
    return ch;
}
}
