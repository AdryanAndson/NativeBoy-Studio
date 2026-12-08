// NativeBoy - touch controls for phones and tablets (Android), and touch screens on PCs.
// Each finger is followed separately, so the d-pad and A/B can be held together and a finger
// can slide over the d-pad. On the drawn console the same fingers press its buttons.
#include "player.h"
#include "../core/apu.h"
#include "platform.h"
#include "ui_common.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>

using namespace gb;

static const uint16_t TB_REWIND = 0x100, TB_FAST = 0x200, TB_MENU = 0x400;

bool GamePlayer::console_gbc() const {
    const std::string v = cfg.get("visual_console", "desligado");
    return v == "gbc" || (v == "auto" && cfg.get("estilo_console_auto", "gbc") == "gbc");
}

bool GamePlayer::touch_controls_on() const {
    const std::string v = cfg.get("controles_toque", "auto");
    if (v == "nunca" || con.on) return false;          // (the drawn console has its own buttons)
    if (v == "sempre") return true;
    // automatic: on phones from the start, elsewhere after the screen was touched; a keyboard or
    // controller makes them fade away until the next touch
    bool mobile = false;
#ifdef NB_MOBILE
    mobile = true;
#endif
    return (mobile || touch_seen) && !touch_hidden_at;
}

SDL_Rect GamePlayer::touch_game_area(const SDL_Rect& area) const {
    if (!touch_controls_on() || !portrait) return area;
    // standing up without the console: the picture at the top, the controls below it
    SDL_Rect r = area;
    r.h = std::min(area.h, (int)(area.w * 144.0 / 160.0) + area.h / 20);
    return r;
}

// the player's own adjustments (the "Ajustar botões" screen), separately standing up and lying down:
// for the d-pad, A+B, Select and Start, a move (fraction of the smaller side of the screen) and a size
static const char* touch_pos_key(bool portrait) { return portrait ? "toque_pos_p" : "toque_pos_l"; }
static void touch_pos_read(const Settings& cfg, bool portrait, float v[12]) {
    for (int g = 0; g < 4; g++) { v[g * 3] = 0; v[g * 3 + 1] = 0; v[g * 3 + 2] = 1; }
    const std::string s = cfg.get(touch_pos_key(portrait), "");
    float t[12];
    const int n = sscanf(s.c_str(), "%f %f %f %f %f %f %f %f %f %f %f %f", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6], &t[7], &t[8], &t[9], &t[10], &t[11]);
    if (n == 12) for (int i = 0; i < 12; i++) v[i] = t[i];
    for (int g = 0; g < 4; g++) v[g * 3 + 2] = std::max(0.6f, std::min(1.8f, v[g * 3 + 2]));
}

void GamePlayer::touch_layout(const SDL_Rect& area) {
    TouchPad& t = tpad;
    portrait = area.h > area.w;
    t.on = touch_controls_on() || touch_edit;
    if (!t.on) return;
    const float size = std::max(60, std::min(150, cfg.geti("toque_tamanho", 100))) / 100.f;
    const float W = (float)area.w, H = (float)area.h, X = (float)area.x, Y = (float)area.y;
    const float m = std::min(W, H);
    t.room = {0, 0, 0, 0};
    if (!portrait) {
        // lying down: the picture in the middle, the d-pad under the left thumb, A/B under the right one,
        // Select and Start at the bottom of each side; all kept out of the picture when there is room
        const float gw = std::min(W, H * 160.f / 144.f), side = std::max(m * 0.30f, (W - gw) / 2);
        t.dpad_r = std::min(m * 0.19f, side * 0.40f) * size;
        t.dpad = {X + side * 0.47f, Y + H * 0.56f};
        t.ab_r = std::min(m * 0.095f, side * 0.18f) * size;
        t.a = {X + W - side * 0.25f, Y + H * 0.48f};
        t.b = {t.a.x - t.ab_r * 2.3f, t.a.y + t.ab_r * 1.0f};
        const float pw = std::min(m * 0.15f, side * 0.34f) * size, ph = pw * 0.40f;
        t.select = {X + side - pw - m * 0.02f, Y + H - ph * 1.9f, pw, ph};
        t.start = {X + W - side + m * 0.02f, Y + H - ph * 1.9f, pw, ph};
    } else {
        // standing up: the picture on top, the controls in the room below it
        const SDL_Rect g = touch_game_area(area);
        const float top = (float)(g.y + g.h), room = Y + H - top;
        t.room = {X, top, W, room};
        t.dpad_r = std::min(W * 0.22f, room * 0.30f) * size;
        t.dpad = {X + W * 0.28f, top + room * 0.40f};
        t.ab_r = std::min(W * 0.105f, room * 0.15f) * size;
        t.a = {X + W * 0.82f, top + room * 0.33f};
        t.b = {t.a.x - t.ab_r * 2.3f, t.a.y + t.ab_r * 1.0f};
        const float pw = W * 0.17f * size, ph = W * 0.06f * size;
        t.select = {X + W / 2 - pw - W * 0.04f, top + room * 0.80f, pw, ph};
        t.start = {X + W / 2 + W * 0.04f, top + room * 0.80f, pw, ph};
    }
    // the player's adjustments
    float v[12];
    touch_pos_read(cfg, portrait, v);
    if (touch_edit) for (int i = 0; i < 12; i++) v[i] = edit_v[i];
    auto clampx = [&](float x, float r) { return std::max(X + r, std::min(X + W - r, x)); };
    auto clampy = [&](float y, float r) { return std::max(Y + r, std::min(Y + H - r, y)); };
    t.dpad_r *= v[2];
    t.dpad = {clampx(t.dpad.x + v[0] * m, t.dpad_r), clampy(t.dpad.y + v[1] * m, t.dpad_r)};
    {
        SDL_FPoint mid{(t.a.x + t.b.x) / 2, (t.a.y + t.b.y) / 2};
        SDL_FPoint nm{mid.x + v[3] * m, mid.y + v[4] * m};
        const float span = (std::fabs(t.a.x - t.b.x) / 2 + t.ab_r) * v[5];
        nm = {clampx(nm.x, span), clampy(nm.y, t.ab_r * v[5] * 1.6f)};
        t.a = {nm.x + (t.a.x - mid.x) * v[5], nm.y + (t.a.y - mid.y) * v[5]};
        t.b = {nm.x + (t.b.x - mid.x) * v[5], nm.y + (t.b.y - mid.y) * v[5]};
        t.ab_r *= v[5];
    }
    auto pill = [&](SDL_FRect& r, const float* pv) {      // Select and Start move separately
        const float k = pv[2], w = r.w * k, h = r.h * k;
        const float cx = clampx(r.x + r.w / 2 + pv[0] * m, w / 2), cy = clampy(r.y + r.h / 2 + pv[1] * m, h);
        r = {cx - w / 2, cy - h / 2, w, h};
    };
    pill(t.select, v + 6);
    pill(t.start, v + 9);
    const float bs = m * 0.10f;
    t.menu = {X + W - bs - m * 0.03f, Y + m * 0.03f, bs, bs};
    t.rewind = {X + m * 0.03f, Y + m * 0.03f, bs, bs};
    t.fast = {t.rewind.x + t.rewind.w + m * 0.025f, t.rewind.y, bs, bs};
}

// which group of buttons is under a point (adjusting screen): 0 d-pad, 1 A+B, 2 Select, 3 Start, -1 none
int GamePlayer::touch_group_at(float x, float y) const {
    const TouchPad& t = tpad;
    auto dist = [&](float px, float py) { return std::sqrt((x - px) * (x - px) + (y - py) * (y - py)); };
    if (dist(t.dpad.x, t.dpad.y) < t.dpad_r * 1.25f) return 0;
    const float mx = (t.a.x + t.b.x) / 2, my = (t.a.y + t.b.y) / 2;
    if (dist(t.a.x, t.a.y) < t.ab_r * 1.4f || dist(t.b.x, t.b.y) < t.ab_r * 1.4f || dist(mx, my) < t.ab_r * 1.2f) return 1;
    auto in_pill = [&](const SDL_FRect& r) { const float g = r.h; return x > r.x - g && x < r.x + r.w + g && y > r.y - g && y < r.y + r.h + g * 1.6f; };
    if (in_pill(t.select)) return 2;
    if (in_pill(t.start)) return 3;
    return -1;
}

void GamePlayer::touch_edit_begin() {
    touch_pos_read(cfg, portrait, edit_v);
    touch_edit = true; edit_grp = -1; edit_finger = -1;
    menu_open = false; fingers.clear(); touch_bits = 0;
}

void GamePlayer::touch_edit_end(bool keep) {
    if (keep) {
        char b[160];
        snprintf(b, sizeof b, "%.3f %.3f %.2f %.3f %.3f %.2f %.3f %.3f %.2f %.3f %.3f %.2f", edit_v[0], edit_v[1], edit_v[2], edit_v[3], edit_v[4], edit_v[5],
                 edit_v[6], edit_v[7], edit_v[8], edit_v[9], edit_v[10], edit_v[11]);
        cfg.set(touch_pos_key(portrait), b); cfg.save();
    }
    touch_edit = false; edit_grp = -1; edit_finger = -1;
    menu_open = true; want_tab = 3;              // back to the Controls section
}

// buttons under a point. first = the finger just touched (the menu button only reacts then;
// a finger sliding from the d-pad may go a bit outside it and still press it)
uint16_t GamePlayer::touch_hit(float x, float y, bool first) const {
    if (con.on) {
        ConsoleHit h = console_hit(x, y);
        if (h.kind == ConsoleHit::BUTTON) return h.buttons;
        if (h.kind == ConsoleHit::MENU && first) return TB_MENU;
        return 0;
    }
    const TouchPad& t = tpad;
    if (!t.on) return 0;
    auto in = [&](const SDL_FRect& r, float grow) { return x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow; };
    const float g = std::min(t.ab_r, t.dpad_r) * 0.25f;
    if (first && in(t.menu, g)) return TB_MENU;
    if (in(t.rewind, g)) return TB_REWIND;
    if (in(t.fast, g)) return TB_FAST;
    if (in(t.start, g)) return BTN_START;
    if (in(t.select, g)) return BTN_SELECT;
    // d-pad: the direction of the finger from its centre (8 directions, diagonals included)
    const float dx = x - t.dpad.x, dy = y - t.dpad.y, d = std::sqrt(dx * dx + dy * dy);
    if (d < t.dpad_r * (first ? 1.15f : 1.6f)) {
        if (d < t.dpad_r * 0.18f) return 0;
        uint16_t b = 0;
        if (dx > d * 0.38f) b |= BTN_RIGHT;
        if (dx < -d * 0.38f) b |= BTN_LEFT;
        if (dy > d * 0.38f) b |= BTN_DOWN;
        if (dy < -d * 0.38f) b |= BTN_UP;
        return b;
    }
    // A and B; between them both at once
    auto dist = [&](SDL_FPoint p) { return std::sqrt((x - p.x) * (x - p.x) + (y - p.y) * (y - p.y)); };
    const float da = dist(t.a), db = dist(t.b), r = t.ab_r * (first ? 1.3f : 1.6f);
    const SDL_FPoint mid{(t.a.x + t.b.x) / 2, (t.a.y + t.b.y) / 2};
    if (dist(mid) < t.ab_r * 0.55f) return BTN_A | BTN_B;
    if (da < r && da <= db) return BTN_A;
    if (db < r) return BTN_B;
    return 0;
}

void GamePlayer::touch_event(const SDL_Event& e) {
    if (e.type == SDL_CONTROLLERBUTTONDOWN && fingers.empty()) {
        // a controller is being used: the touch controls get out of the way until the next touch
        touch_hidden_at = SDL_GetTicks();
        return;
    }
    if (e.type != SDL_FINGERDOWN && e.type != SDL_FINGERMOTION && e.type != SDL_FINGERUP) return;
    if (!touch_seen || touch_hidden_at) { touch_seen = true; touch_hidden_at = 0; frame_ready = true; }
    int ow = 1, oh = 1;
    if (ren) SDL_GetRendererOutputSize(ren, &ow, &oh);
    const float x = e.tfinger.x * ow, y = e.tfinger.y * oh;
    const int64_t id = (int64_t)e.tfinger.fingerId;
    if (touch_edit) {
        // adjusting screen: a finger drags the group it landed on (the bar of buttons on top is ImGui's)
        const bool on_bar = x >= edit_bar.x && x < edit_bar.x + edit_bar.w && y >= edit_bar.y && y < edit_bar.y + edit_bar.h;
        if (e.type == SDL_FINGERDOWN && !on_bar) {
            const int g = touch_group_at(x, y);
            if (g >= 0) { edit_grp = g; edit_finger = id; }
        } else if (e.type == SDL_FINGERMOTION && id == edit_finger && edit_grp >= 0) {
            const float m = (float)std::max(1, std::min(ow, oh));
            edit_v[edit_grp * 3] += e.tfinger.dx * ow / m;
            edit_v[edit_grp * 3 + 1] += e.tfinger.dy * oh / m;
            for (int i = 0; i < 2; i++) edit_v[edit_grp * 3 + i] = std::max(-1.5f, std::min(1.5f, edit_v[edit_grp * 3 + i]));
        } else if (e.type == SDL_FINGERUP && id == edit_finger) edit_finger = -1;
        return;
    }
    const bool playing = !menu_open && !start_screen && !ask_continue && !splash_on;
    const uint8_t before = touch_bits;
    if (e.type == SDL_FINGERUP || !playing) fingers.erase(id);
    else {
        const bool first = e.type == SDL_FINGERDOWN;
        if (first || fingers.count(id)) {              // (a finger that started on a menu is not followed)
            const uint16_t b = touch_hit(x, y, first);
            if (b & TB_MENU) { menu_open = true; fingers.clear(); }
            else fingers[id] = b;
        }
    }
    if (!playing) fingers.clear();
    touch_bits = 0; rewind_touch_hold = fast_touch_hold = false;
    for (auto& f : fingers) {
        touch_bits |= (uint8_t)(f.second & 0xFF);
        if (f.second & TB_REWIND) rewind_touch_hold = true;
        if (f.second & TB_FAST) fast_touch_hold = true;
    }
    // a short buzz when a button is newly pressed (phones), and the ring that spreads out from it
    const uint8_t pressed = (uint8_t)(touch_bits & ~before);
    const uint32_t now = SDL_GetTicks();
    if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION) touch_last_ms = now;
    for (int i = 0; i < 8; i++) if (pressed & (1 << i)) touch_press_ms[i] = now ? now : 1;
    if (pressed && haptic && cfg.getb("vibrar_toque", true)) {
        const int lv = std::max(1, std::min(3, cfg.geti("vibrar_forca", 2)));
        static const float strength[4] = {0, 0.22f, 0.35f, 0.6f};
        static const Uint32 ms[4] = {0, 12, 18, 28};
        SDL_HapticRumblePlay(haptic, strength[lv], ms[lv]);
    }
}

// colour helpers for the controls
static ImU32 mix(ImU32 c, ImU32 d, float t) {
    auto ch = [&](int sh) { const float a = (float)((c >> sh) & 255), b = (float)((d >> sh) & 255); return (ImU32)(a + (b - a) * t + 0.5f) << sh; };
    return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) | ch(IM_COL32_A_SHIFT);
}
static ImU32 with_alpha(ImU32 c, float a) { return (c & ~IM_COL32_A_MASK) | ((ImU32)std::max(0.f, std::min(255.f, a * 255.f)) << IM_COL32_A_SHIFT); }

// a rounded cross (the d-pad body), arms of half-width w and reach r around c, moved by (ox, oy)
static void cross(ImDrawList* dl, ImVec2 c, float r, float w, ImU32 col, float ox = 0, float oy = 0) {
    const float rr = w * 0.28f;
    dl->AddRectFilled(ImVec2(c.x - w + ox, c.y - r + oy), ImVec2(c.x + w + ox, c.y + r + oy), col, rr);
    dl->AddRectFilled(ImVec2(c.x - r + ox, c.y - w + oy), ImVec2(c.x + r + ox, c.y + w + oy), col, rr);
}

// a slanted pill (Start / Select, like on the handheld)
static void slanted_pill(ImDrawList* dl, ImVec2 c, float len, float th, ImU32 col, float oy = 0) {
    const float ang = -0.42f, ca = std::cos(ang), sa = std::sin(ang);
    const ImVec2 p0(c.x - ca * len / 2, c.y - sa * len / 2 + oy), p1(c.x + ca * len / 2, c.y + sa * len / 2 + oy);
    const ImVec2 n(-sa * th / 2, ca * th / 2);
    dl->AddQuadFilled(ImVec2(p0.x + n.x, p0.y + n.y), ImVec2(p1.x + n.x, p1.y + n.y), ImVec2(p1.x - n.x, p1.y - n.y), ImVec2(p0.x - n.x, p0.y - n.y), col);
    dl->AddCircleFilled(p0, th / 2, col, 20);
    dl->AddCircleFilled(p1, th / 2, col, 20);
}

void GamePlayer::draw_touch(ImDrawList* dl) {
    const TouchPad& t = tpad;
    if (!t.on) return;
    if (!touch_edit && (menu_open || start_screen || ask_continue || splash_on || power_state)) return;
    float op = touch_edit ? 1.f : std::max(15, std::min(100, cfg.geti("toque_opacidade", 60))) / 100.f;
    const uint32_t now_ms = SDL_GetTicks();
    // lying down the buttons sit over the game: left alone for a few seconds they fade a little (back at once
    // with the next touch). Standing up they are on the body of the handheld, under the picture: they stay.
    if (!touch_edit && t.room.h <= 0 && cfg.getb("toque_apagar", true) && touch_last_ms) {
        const float idle = (float)(now_ms - touch_last_ms) / 1000.f;
        if (idle > 4.f) op *= 1.f - 0.55f * std::min(1.f, (idle - 4.f) / 0.8f);
    }
    const uint8_t held = touch_edit ? 0 : (uint8_t)(m.buttons | touch_bits);
    const ui::Pal& P = ui::pal();
    const std::string style = cfg.get("toque_estilo", "aparelho");
    const bool classic = style == "aparelho";       // solid keys with relief
    const bool glass = style == "cristal";          // see-through glass with a coloured rim (else: outlines only)
    // the ring that spreads out from a key just pressed (0.28 s)
    auto ripple = [&](ImVec2 c, float r, int bit, ImU32 col) {
        if (touch_edit || !touch_press_ms[bit]) return;
        const float k = (float)(now_ms - touch_press_ms[bit]) / 280.f;
        if (k >= 1.f) return;
        const float e = 1.f - (1.f - k) * (1.f - k);
        dl->AddCircle(c, r * (1.f + 0.55f * e), with_alpha(col, (1.f - k) * 0.9f), 48, std::max(2.f, r * 0.10f * (1.f - k)));
    };
    auto A = [&](ImU32 c, float a = 1.f) { return with_alpha(c, ((c >> IM_COL32_A_SHIFT) & 255) / 255.f * a * op); };
    const ImU32 glow = ui::accent(3), ink = IM_COL32(255, 255, 255, 255);
    const ImU32 body = ui::theme_gb ? IM_COL32(48, 48, 58, 255) : IM_COL32(40, 36, 58, 255);
    const ImU32 well = IM_COL32(0, 0, 0, 70);
    ImFont* px = ui::font_pixel;

    // standing up: the room under the picture is the body of the handheld (theme colour, a speaker grille)
    if (t.room.h > 0 && classic) {
        const ImVec2 r0(t.room.x, t.room.y), r1(t.room.x + t.room.w, t.room.y + t.room.h);
        dl->AddRectFilledMultiColor(r0, r1, P.shell, P.shell, P.shell_dark, P.shell_dark);
        dl->AddLine(r0, ImVec2(r1.x, r0.y), IM_COL32(0, 0, 0, 60), 2.f);
        const float g = std::min(t.room.w, t.room.h) * 0.026f;
        for (int row = 0; row < 4; row++)
            for (int col = 0; col < 4 - (row & 1); col++)
                dl->AddCircleFilled(ImVec2(r1.x - g * 1.6f - (col * 2 + (row & 1)) * g, r1.y - g * 1.4f - row * g * 1.6f), g * 0.38f, IM_COL32(0, 0, 0, 55), 10);
    }

    // ---- d-pad
    {
        const float r = t.dpad_r * 0.86f, w = r * 0.33f, sh = r * 0.07f;
        const ImVec2 c(t.dpad.x, t.dpad.y);
        dl->AddCircleFilled(c, t.dpad_r * 1.02f, A(well), 64);                         // the hollow in the body
        if (classic) {
            cross(dl, c, r, w, A(IM_COL32(0, 0, 0, 150)), 0, sh);                       // shadow
            cross(dl, c, r, w, A(body));
            cross(dl, c, r - w * 0.18f, w * 0.72f, A(mix(body, IM_COL32(255, 255, 255, 255), 0.10f)), 0, -w * 0.10f);   // light from above
            dl->AddCircleFilled(c, w * 0.42f, A(mix(body, IM_COL32(0, 0, 0, 255), 0.35f)), 24);   // the dimple in the middle
        } else if (glass) {
            dl->AddCircleFilled(c, t.dpad_r * 1.0f, A(IM_COL32(255, 255, 255, 18)), 64);
            cross(dl, c, r, w, A(IM_COL32(255, 255, 255, 46)));
            cross(dl, c, r - w * 0.2f, w * 0.6f, A(IM_COL32(255, 255, 255, 22)), 0, -w * 0.12f);   // light from above
            const float rr = w * 0.28f;
            dl->AddRect(ImVec2(c.x - w, c.y - r), ImVec2(c.x + w, c.y + r), A(glow, 0.75f), rr, 0, 2.f);
            dl->AddRect(ImVec2(c.x - r, c.y - w), ImVec2(c.x + r, c.y + w), A(glow, 0.75f), rr, 0, 2.f);
        } else {
            cross(dl, c, r, w, A(IM_COL32(20, 20, 30, 120)));
            const float rr = w * 0.28f;
            dl->AddRect(ImVec2(c.x - w, c.y - r), ImVec2(c.x + w, c.y + r), A(ink, 0.85f), rr, 0, 2.f);
            dl->AddRect(ImVec2(c.x - r, c.y - w), ImVec2(c.x + r, c.y + w), A(ink, 0.85f), rr, 0, 2.f);
        }
        // arrows; the pressed arm lights up
        auto arm = [&](uint8_t bit, float ax, float ay) {
            const float mx = c.x + ax * r * 0.62f, my = c.y + ay * r * 0.62f, k = w * 0.42f;
            if (held & bit) {
                const ImVec2 a0(ax ? std::min(c.x + ax * w * 0.9f, c.x + ax * r) : c.x - w, ay ? std::min(c.y + ay * w * 0.9f, c.y + ay * r) : c.y - w);
                const ImVec2 a1(ax ? std::max(c.x + ax * w * 0.9f, c.x + ax * r) : c.x + w, ay ? std::max(c.y + ay * w * 0.9f, c.y + ay * r) : c.y + w);
                dl->AddRectFilled(a0, a1, A(glow, 0.85f), w * 0.28f);
            }
            const ImU32 ac = A(held & bit ? ink : IM_COL32(255, 255, 255, 170));
            if (ax) dl->AddTriangleFilled(ImVec2(mx + ax * k, my), ImVec2(mx - ax * k * 0.7f, my - k), ImVec2(mx - ax * k * 0.7f, my + k), ac);
            else dl->AddTriangleFilled(ImVec2(mx, my + ay * k), ImVec2(mx - k, my - ay * k * 0.7f), ImVec2(mx + k, my - ay * k * 0.7f), ac);
        };
        arm(BTN_RIGHT, 1, 0); arm(BTN_LEFT, -1, 0); arm(BTN_UP, 0, -1); arm(BTN_DOWN, 0, 1);
        for (int b = 0; b < 4; b++) {             // (bits 0-3: right, left, up, down)
            static const float dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, -1, 1};
            ripple(ImVec2(c.x + dx[b] * r * 0.62f, c.y + dy[b] * r * 0.62f), w * 0.9f, b, glow);
        }
    }
    // ---- A and B: round keys in the theme's colours that sink when pressed
    auto key = [&](SDL_FPoint p, bool on, const char* label, ImU32 kc) {
        const float r = t.ab_r, sh = r * 0.12f, dy = on ? sh * 0.8f : 0.f;
        const ImVec2 c(p.x, p.y);
        dl->AddCircleFilled(c, r * 1.14f, A(well), 48);
        if (classic) {
            dl->AddCircleFilled(ImVec2(c.x, c.y + sh), r, A(mix(kc, IM_COL32(0, 0, 0, 255), 0.5f)), 48);   // the side of the key
            dl->AddCircleFilled(ImVec2(c.x, c.y + dy), r, A(on ? mix(kc, glow, 0.35f) : kc), 48);
            dl->AddCircleFilled(ImVec2(c.x - r * 0.28f, c.y - r * 0.30f + dy), r * 0.42f, A(IM_COL32(255, 255, 255, 40)), 32);   // shine
        } else if (glass) {
            dl->AddCircleFilled(c, r, A(on ? with_alpha(kc, 0.55f) : IM_COL32(255, 255, 255, 34)), 48);
            dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.18f), r * 0.78f, A(IM_COL32(255, 255, 255, on ? 30 : 16)), 40);   // inner light
            dl->AddCircle(c, r, A(kc, 0.95f), 48, std::max(2.f, r * 0.07f));                                        // coloured rim
            dl->PathArcTo(c, r * 0.82f, 3.6f, 5.2f, 20);                                                            // a gleam at the top left
            dl->PathStroke(A(IM_COL32(255, 255, 255, 120)), 0, std::max(1.5f, r * 0.05f));
        } else {
            dl->AddCircleFilled(c, r, A(on ? with_alpha(glow, 0.85f) : IM_COL32(20, 20, 30, 120)), 48);
            dl->AddCircle(c, r, A(ink, 0.85f), 48, 2.f);
        }
        if (on) dl->AddCircle(ImVec2(c.x, c.y + dy), r * 1.08f, A(glow, 0.9f), 48, std::max(2.f, r * 0.08f));
        const float fs = std::max(8.f, std::round(r * 0.8f / 8.f) * 8.f);
        const ImVec2 ts = px->CalcTextSizeA(fs, FLT_MAX, 0, label);
        dl->AddText(px, fs, ImVec2(c.x - ts.x / 2 + fs / 8, c.y - ts.y / 2 + dy + fs / 8), A(IM_COL32(0, 0, 0, 110)), label);
        dl->AddText(px, fs, ImVec2(c.x - ts.x / 2, c.y - ts.y / 2 + dy), A(ink, 0.95f), label);
    };
    key(t.b, held & BTN_B, "B", P.key_b);
    key(t.a, held & BTN_A, "A", P.key_a);
    ripple(ImVec2(t.b.x, t.b.y), t.ab_r, 5, glow);
    ripple(ImVec2(t.a.x, t.a.y), t.ab_r, 4, glow);
    // ---- Start and Select: slanted pills with the name printed under them
    auto pill = [&](const SDL_FRect& rr, bool on, const char* label) {
        const ImVec2 c(rr.x + rr.w / 2, rr.y + rr.h * 0.45f);
        const float len = rr.w * 0.78f, th = rr.h * 0.62f;
        if (classic) {
            slanted_pill(dl, c, len, th, A(IM_COL32(0, 0, 0, 140)), th * 0.18f);
            slanted_pill(dl, c, len, th, A(on ? glow : body), on ? th * 0.12f : 0.f);
        } else if (glass) {
            slanted_pill(dl, c, len, th, A(on ? with_alpha(glow, 0.8f) : IM_COL32(255, 255, 255, 60)));
            slanted_pill(dl, c, len * 0.86f, th * 0.45f, A(IM_COL32(255, 255, 255, on ? 60 : 30)), -th * 0.12f);
        } else slanted_pill(dl, c, len, th, A(on ? glow : IM_COL32(255, 255, 255, 120)));
        const float fs = std::max(8.f, std::round(rr.h * 0.42f / 8.f) * 8.f) * 0.75f;
        const ImVec2 ts = px->CalcTextSizeA(fs, FLT_MAX, 0, label);
        dl->AddText(px, fs, ImVec2(c.x - ts.x / 2, rr.y + rr.h * 0.95f), t.room.h > 0 && classic ? P.print : A(IM_COL32(255, 255, 255, 200)), label);
    };
    pill(t.select, held & BTN_SELECT, "SELECT");
    pill(t.start, held & BTN_START, "START");
    if (touch_edit) return;
    // ---- the round chips at the top: menu, rewind, fast
    auto chip = [&](const SDL_FRect& rr, bool on, ui::Icon ic) {
        const ImVec2 c(rr.x + rr.w / 2, rr.y + rr.h / 2);
        dl->AddCircleFilled(c, rr.w / 2, A(on ? with_alpha(glow, 0.9f) : IM_COL32(15, 15, 25, 150)), 32);
        dl->AddCircle(c, rr.w / 2, A(IM_COL32(255, 255, 255, 90)), 32, 1.5f);
        const float is = ui::icon_size(rr.w * 0.55f);
        ui::draw_icon(dl, ImVec2(c.x - is / 2, c.y - is / 2), ic, is, A(ink, 0.95f), A(IM_COL32(200, 200, 220, 255), 0.95f));
    };
    chip(t.menu, false, ui::IC_MENU);
    if (cfg.getb("rebobinar", true) && !fidelity()) chip(t.rewind, rewind_touch_hold, ui::IC_REWIND);
    chip(t.fast, fast_touch_hold, ui::IC_FAST);
}

// the adjusting screen: the controls over the paused game, a bar on top with the size buttons
void GamePlayer::draw_touch_editor(const SDL_Rect& area) {
    if (!touch_edit) return;
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilled(ImVec2((float)area.x, (float)area.y), ImVec2((float)(area.x + area.w), (float)(area.y + area.h)), IM_COL32(0, 0, 0, 90));
    // outlines around the groups; the one being moved is lit
    const TouchPad& t = tpad;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    auto outline = [&](ImVec2 a, ImVec2 b, int g) {
        const ImU32 c = g == edit_grp ? ui::accent(3) : IM_COL32(255, 255, 255, 140);
        fg->AddRect(a, b, c, 12.f, 0, g == edit_grp ? 3.f : 1.5f);
    };
    outline(ImVec2(t.dpad.x - t.dpad_r * 1.1f, t.dpad.y - t.dpad_r * 1.1f), ImVec2(t.dpad.x + t.dpad_r * 1.1f, t.dpad.y + t.dpad_r * 1.1f), 0);
    outline(ImVec2(std::min(t.a.x, t.b.x) - t.ab_r * 1.25f, std::min(t.a.y, t.b.y) - t.ab_r * 1.25f), ImVec2(std::max(t.a.x, t.b.x) + t.ab_r * 1.25f, std::max(t.a.y, t.b.y) + t.ab_r * 1.25f), 1);
    outline(ImVec2(t.select.x - 8, t.select.y - t.select.h * 0.4f), ImVec2(t.select.x + t.select.w + 8, t.select.y + t.select.h * 1.9f), 2);
    outline(ImVec2(t.start.x - 8, t.start.y - t.start.h * 0.4f), ImVec2(t.start.x + t.start.w + 8, t.start.y + t.start.h * 1.9f), 3);

    float uis = std::max(100, std::min(NB_UI_MAX, cfg.geti("escala_interface", 100))) / 100.f;
    ImGui::PushFont(nullptr, ui::base_size * uis);
    const float bw = std::min((float)area.w - 16, 560.f * uis);
    ImGui::SetNextWindowPos(ImVec2(area.x + (area.w - bw) / 2, (float)area.y + 8));
    ImGui::SetNextWindowSize(ImVec2(bw, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * uis, 10 * uis));
    ImGui::Begin("##ajustar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PopStyleVar(2);
    static const char* names[4] = {"Direcional", "A e B", "Select", "Start"};
    ui::icon(ui::IC_MOVE);
    ImGui::SameLine();
    ImGui::TextWrapped("%s", edit_grp < 0 ? "Arraste os botões com o dedo. Toque num grupo para mudar o tamanho." : names[edit_grp]);
    const float gap = ImGui::GetStyle().ItemSpacing.x, w4 = (ImGui::GetContentRegionAvail().x - gap * 3) / 4;
    const float bh = ImGui::GetFrameHeight() * 1.25f;
    ImGui::BeginDisabled(edit_grp < 0);
    if (ImGui::Button("Menor", ImVec2(w4, bh)) && edit_grp >= 0) edit_v[edit_grp * 3 + 2] = std::max(0.6f, edit_v[edit_grp * 3 + 2] - 0.1f);
    ImGui::SameLine();
    if (ImGui::Button("Maior", ImVec2(w4, bh)) && edit_grp >= 0) edit_v[edit_grp * 3 + 2] = std::min(1.8f, edit_v[edit_grp * 3 + 2] + 0.1f);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Padrão", ImVec2(w4, bh))) { for (int g = 0; g < 4; g++) { edit_v[g * 3] = edit_v[g * 3 + 1] = 0; edit_v[g * 3 + 2] = 1; } }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    const bool done = ImGui::Button("Pronto", ImVec2(w4, bh));
    ImGui::PopStyleColor();
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    edit_bar = {wp.x, wp.y, ws.x, ws.y};
    ImGui::End();
    ImGui::PopFont();
    {   // the orientation being adjusted
        const char* o = portrait ? "Ajustando: celular em pé (deite o celular para ajustar deitado)" : "Ajustando: celular deitado (fique em pé para ajustar em pé)";
        const ImVec2 ts = ImGui::CalcTextSize(o, nullptr, false, area.w - 24.f);
        const ImVec2 p(area.x + (area.w - ts.x) / 2, edit_bar.y + edit_bar.h + 8);
        fg->AddRectFilled(ImVec2(p.x - 8, p.y - 4), ImVec2(p.x + ts.x + 8, p.y + ts.y + 4), IM_COL32(0, 0, 0, 170), 6);
        fg->AddText(ImGui::GetFont(), ImGui::GetFontSize(), p, IM_COL32(255, 255, 255, 230), o, nullptr, area.w - 24.f);
    }
    if (done) touch_edit_end(true);
}

// the phone sends the app to the background (home button, a call): save everything as if closing,
// because Android may end the app without warning while it is in the background
void GamePlayer::suspend_save() {
    ahead_off();
    if (!running) return;
    if (m.cart.info.has_battery) {
        auto d = m.save_data();
        plat::write_file(plat::join(saves_dir(), game_id + ".sav"), d.data(), d.size());
    }
    if (!ask_continue && !start_screen && !fidelity() && cfg.getb("continuar", true) && !in_studio) {
        auto st = m.save_state();
        plat::write_file(state_path(0), st.data(), st.size());
        save_png(state_path(0) + ".png", m.fb, 160, 144);
        plat::write_text(state_path(0) + ".txt", plat::now_stamp());
    }
    save_play_time();
    scenery_save();
    save_achievements();
    cfg.save();
}
