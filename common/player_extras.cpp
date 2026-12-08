// GamePlayer extras: rewind, save-state slots with thumbnails, "continue" prompt,
// soundtrack replacement, cheat finder and colour-blind correction.
#include "player.h"
#include "platform.h"
#include "ui_common.h"
#include "../core/apu.h"
#include "imgui.h"
#include "delta.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace gb;

// ------------------------------------------------------------------ rewind
// Every second game frame a state is stored. Most are stored as the XOR difference to the last
// full state ("key"), run-length encoded, so a minute of rewind costs only a few megabytes.
// Each moment also keeps the sound played since the previous one (heard backwards while rewinding)
// and, once per second, a picture for the timeline in the pause menu.
static int16_t to_s16(float v) { v = std::max(-1.f, std::min(1.f, v)); return (int16_t)(v * 32767); }
// stored as mono at half the rate: it is only heard backwards, and 5 minutes then take about 13 MB
static void keep_sound(const std::vector<float>& out, size_t from, std::vector<int16_t>& dst) {
    from &= ~(size_t)1;
    for (size_t i = from; i + 3 < out.size(); i += 4) dst.push_back(to_s16((out[i] + out[i + 1] + out[i + 2] + out[i + 3]) * 0.25f));
}

void GamePlayer::rewind_audio_mark() {
    auto& out = m.apu->out;
    if (cfg.getb("rebobinar", true) && !fidelity()) keep_sound(out, rw_out_mark, rw_pending);
    if (rw_pending.size() > 48000) rw_pending.clear();                // nothing stored for a while: don't grow
    rw_out_mark = 0;
}

void GamePlayer::rewind_capture() {
    size_t cap = (size_t)std::max(10, std::min(300, cfg.geti("segundos_rebobinar", 60))) * 30;   // 30 states per second
    if (rewind_ring.size() != cap) { rewind_ring.assign(cap, Snap()); rw_head = rw_count = 0; rw_key.reset(); }
    std::vector<u8> st = m.save_state();
    Snap sn;
    if (!rw_key || rw_key->size() != st.size() || rw_since_key >= 60) {
        rw_key = std::make_shared<std::vector<u8>>(std::move(st));
        rw_since_key = 0;
        sn.key = rw_key;
    } else {
        sn.key = rw_key;
        rle_xor(st, *rw_key, sn.delta);
    }
    rw_since_key++;
    // sound since the previous moment
    auto& out = m.apu->out;
    sn.audio.swap(rw_pending);
    keep_sound(out, rw_out_mark, sn.audio);
    rw_out_mark = out.size();
    rw_pending.clear();
    // a picture once per second
    if (rw_since_thumb <= 0) {
        sn.thumb.resize(160 * 144);
        for (int i = 0; i < 160 * 144; i++) {
            u32 c = m.fb[i];
            sn.thumb[i] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
        }
        rw_since_thumb = 30;
    }
    rw_since_thumb--;
    sn.when = play_seconds;
    rewind_ring[rw_head] = std::move(sn);
    rw_head = (rw_head + 1) % cap;
    if (rw_count < cap) rw_count++;
    rw_serial++;
}

double GamePlayer::rewind_seconds() const { return rw_count / 30.0; }

bool GamePlayer::rewind_step(int n) {
    if (rw_count == 0 || rewind_ring.empty()) return false;
    size_t cap = rewind_ring.size();
    Snap sn;
    std::vector<int16_t> sound;     // the sound of the moments skipped, played backwards
    for (int k = 0; k < n && rw_count > 0; k++) {
        rw_head = (rw_head + cap - 1) % cap;
        rw_count--;
        sn = std::move(rewind_ring[rw_head]);
        rewind_ring[rw_head] = Snap();
        sound.insert(sound.end(), sn.audio.rbegin(), sn.audio.rend());     // backwards
    }
    if (!sn.key) return false;
    std::vector<u8> st;
    if (sn.delta.empty()) st = *sn.key;
    else if (!un_rle_xor(sn.delta, *sn.key, st)) return false;
    bool ok = m.load_state(st, true);        // the remembered scenery (wide screen) stays: it is the same place
    // a saved state has no picture: one frame is drawn from that moment, so the screen shows the past while rewinding
    if (ok) { m.run_frame(native); m.apu->out.clear(); }
    // the next captures must not reference a key that was just rewound past
    rw_key.reset();
    rw_pending.clear(); rw_out_mark = 0;
    rw_since_thumb = 0;
    music_last = -1;
    if (ok) { play_seconds = sn.when; rw_back_seconds += n / 30.0; }
    rw_serial++;
    // squeezed into one screen step (16 ms) of stereo sound, a bit quieter
    if (audio && n <= 8 && !sound.empty() && cfg.getb("rebobinar_som", true) && SDL_GetQueuedAudioSize(audio) < (Uint32)(m.apu->sample_rate / 60 * 4 * sizeof(float) * 2)) {
        const size_t target = (size_t)m.apu->sample_rate * 16 / 1000;
        std::vector<float> f(target * 2);
        for (size_t i = 0; i < target; i++) {
            float v = sound[std::min(sound.size() - 1, i * sound.size() / target)] / 32768.f * 0.6f;
            f[i * 2] = f[i * 2 + 1] = v;
        }
        SDL_QueueAudio(audio, f.data(), (Uint32)(f.size() * sizeof(float)));
    }
    return ok;
}

bool GamePlayer::rewind_jump(size_t back) {
    if (back >= rw_count) return false;
    return rewind_step((int)back + 1);
}

void GamePlayer::draw_timeline_section() {
    if (!cfg.getb("rebobinar", true) || fidelity()) return;
    ui::subsection(ui::IC_REWIND, "Voltar no tempo");
    if (rw_count == 0) { ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("Jogue um pouco: os últimos momentos aparecem aqui para você voltar."); ImGui::PopStyleColor(); return; }
    const size_t cap = rewind_ring.size();
    auto idx_back = [&](size_t back) { return (rw_head + cap - 1 - back) % cap; };
    if (tl_serial != rw_serial) {         // timeline changed: forget the pictures
        for (auto& t : tl_tex) if (t.second) SDL_DestroyTexture(t.second);
        tl_tex.clear(); tl_serial = rw_serial; tl_sel = -1;
    }
    // moments with a picture, newest first
    std::vector<size_t> withpic;
    for (size_t b = 0; b < rw_count; b++) if (!rewind_ring[idx_back(b)].thumb.empty()) withpic.push_back(b);
    if (withpic.empty()) return;
    auto tex_for = [&](size_t back) -> SDL_Texture* {
        size_t i = idx_back(back);
        auto it = tl_tex.find(i);
        if (it != tl_tex.end()) return it->second;
        SDL_Texture* t = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STATIC, 160, 144) : nullptr;
        if (t) { SDL_UpdateTexture(t, nullptr, rewind_ring[i].thumb.data(), 160 * 2); SDL_SetTextureScaleMode(t, SDL_ScaleModeNearest); }
        tl_tex[i] = t;
        return t;
    };
    const double now_t = play_seconds;
    auto ago = [&](size_t back) {
        int s = (int)std::lround(std::max(0.0, now_t - rewind_ring[idx_back(back)].when));
        char b[32]; if (s >= 60) snprintf(b, sizeof b, "-%d:%02d", s / 60, s % 60); else if (s > 0) snprintf(b, sizeof b, "-%d s", s); else snprintf(b, sizeof b, "agora");
        return std::string(b);
    };
    const float uis = std::max(100, std::min(NB_UI_MAX, cfg.geti("escala_interface", 100))) / 100.f;
    ImGui::TextDisabled("%.0f s guardados. Escolha uma imagem e volte para aquele momento.", rewind_seconds());
    // strip: up to 8 pictures spread over the stored time (oldest on the left)
    const float avail = ImGui::GetContentRegionAvail().x;
    const int nshow = std::max(2, std::min(8, std::min((int)withpic.size(), (int)(avail / (84 * uis)))));
    const ImVec2 fp = ImGui::GetStyle().FramePadding;
    const float tw = std::min(120.f * uis, (avail - ImGui::GetStyle().ItemSpacing.x * (nshow - 1)) / nshow - 1);
    const float imw = tw - 2 * fp.x, imh = imw * 144 / 160;
    for (int k = 0; k < nshow; k++) {
        size_t pick = withpic[(size_t)((withpic.size() - 1) * (nshow - 1 - k) / std::max(1, nshow - 1))];
        if (k) ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::PushID(k);
        SDL_Texture* t = tex_for(pick);
        bool sel = tl_sel == (int)pick;
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.47f, 0.78f, 1.f, 1.f));
        if (t && ImGui::ImageButton("m", ui::tex_ref(t), ImVec2(imw, imh))) tl_sel = (int)pick;
        if (sel) ImGui::PopStyleColor();
        std::string a = ago(pick);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (tw - ImGui::CalcTextSize(a.c_str()).x) / 2);
        if (sel) ImGui::TextUnformatted(a.c_str()); else ImGui::TextDisabled("%s", a.c_str());
        ImGui::PopID();
        ImGui::EndGroup();
    }
    if (tl_sel >= 0) {
        std::string label = "Voltar para este momento (" + ago((size_t)tl_sel) + ")";
        if (ImGui::Button(label.c_str())) {
            const std::string how_far = ago((size_t)tl_sel);
            if (rewind_jump((size_t)tl_sel)) { notify("Voltou no tempo (" + how_far + ")"); menu_open = false; frame_ready = true; }
            tl_sel = -1;
        }
        ImGui::SameLine(); ImGui::TextDisabled("O que veio depois é descartado.");
    }
}

// ------------------------------------------------------------------ save-state slots
std::string GamePlayer::state_path(int slot) const {
    return plat::join(saves_dir(), game_id + (slot == 0 ? std::string(".estado_auto") : ".estado" + std::to_string(slot)));
}

std::string GamePlayer::slot_info(int slot) const {
    std::string t;
    if (!plat::file_exists(state_path(slot))) return "";
    if (!plat::read_text(state_path(slot) + ".txt", t) || t.size() < 16) return "salvo";
    // 2026-11-07_08-42-00 -> 07/11/2026 08:42
    return t.substr(8, 2) + "/" + t.substr(5, 2) + "/" + t.substr(0, 4) + " " + t.substr(11, 2) + ":" + t.substr(14, 2);
}

SDL_Texture* GamePlayer::thumb(int slot) {
    auto it = thumbs.find(slot);
    if (it != thumbs.end()) return it->second;
    if (!ren) return nullptr;          // not drawn yet: try again next frame
    SDL_Texture* t = nullptr;
    std::vector<uint32_t> px; int w, h;
    if (load_png(state_path(slot) + ".png", px, w, h)) {
        t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
        if (t) SDL_UpdateTexture(t, nullptr, px.data(), w * 4);
    }
    thumbs[slot] = t;
    return t;
}

void GamePlayer::drop_thumb(int slot) {
    auto it = thumbs.find(slot);
    if (it == thumbs.end()) return;
    if (it->second) SDL_DestroyTexture(it->second);
    thumbs.erase(it);
}

void GamePlayer::draw_states_section() {
    ui::subsection(ui::IC_SAVE, "Estados salvos");
    // (wide enough for "Salvar" and "Carregar" side by side at any menu size)
    const float pad = ImGui::GetStyle().FramePadding.x * 2;
    float tw = std::max(168.f, (ImGui::CalcTextSize("Carregar").x + pad) * 2 + 8);
    float avail = ImGui::GetContentRegionAvail().x;
    int per_row = std::max(1, (int)(avail / (tw + 24)));
    const bool phone = ui::stack_labels;      // phones: two per line, the buttons one under the other
    if (phone) { per_row = 2; tw = (avail - ImGui::GetStyle().ItemSpacing.x) / 2 - 1; }
    const float th = tw * 144.f / 160.f;
    for (int s = 1; s <= 8; s++) {
        ImGui::PushID(s);
        if ((s - 1) % per_row) ImGui::SameLine();
        ImGui::BeginGroup();
        SDL_Texture* t = thumb(s);
        if (t) ImGui::Image((ImTextureID)(intptr_t)t, ImVec2(tw, th));
        else {
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + tw, p.y + th), IM_COL32(120, 120, 120, 160), 4);
            ImGui::Dummy(ImVec2(tw, th));
        }
        std::string info = slot_info(s);
        ImGui::Text("%d: %s", s, info.empty() ? "vazio" : info.c_str());
        if (!start_screen) {          // (on the start screen there is no game to save yet)
            if (ImGui::Button("Salvar", ImVec2(phone ? tw : tw / 2 - 2, 0))) save_state(s);
            if (!phone) ImGui::SameLine(0, 4);
        }
        ImGui::BeginDisabled(info.empty());
        if (ImGui::Button("Carregar", ImVec2(phone ? tw : tw / 2 - 2, 0))) { if (load_state(s)) { menu_open = false; start_screen = false; } }
        ImGui::EndDisabled();
        ImGui::EndGroup();
        ImGui::PopID();
    }
    if (plat::file_exists(state_path(0))) {
        ImGui::TextDisabled("Salvamento automático de %s", slot_info(0).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Carregar##auto")) { if (load_state(0)) menu_open = false; }
    }
}

void GamePlayer::draw_continue_prompt(const SDL_Rect& area) {
    ImGui::SetNextWindowPos(ImVec2(area.x + area.w * 0.5f, area.y + area.h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::Begin("Continuar?", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    float uis = std::max(100, std::min(NB_UI_MAX, cfg.geti("escala_interface", 100))) / 100.f;
    ImGui::SetWindowFontScale(uis * 1.15f);
    ImGui::Text("%s", game_name.c_str());
    ImGui::TextDisabled("Você parou em %s", slot_info(0).c_str());
    if (SDL_Texture* t = thumb(0)) ImGui::Image((ImTextureID)(intptr_t)t, ImVec2(240 * uis, 216 * uis));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    bool go = ImGui::Button("Continuar de onde parei", ImVec2(240 * uis, 0));
    if (go) { ask_continue = false; load_state(0); }
    if (ImGui::Button("Começar do início", ImVec2(240 * uis, 0))) { ask_continue = false; notify("Começando do início (o save do cartucho continua valendo)"); }
    ImGui::TextDisabled("Controle: A confirma");
    ImGui::End();
}

// ------------------------------------------------------------------ soundtrack replacement
void GamePlayer::music_update() {
    if (music.empty()) return;
    int v = rd(m, (u16)music.addr);
    if (v == music_last) return;
    music_last = v;
    auto it = music.files.find(v);
    bool was = music_active;
    if (it != music.files.end()) {
        music_out.rate = m.apu->sample_rate;
        music_out.play(plat::join(music.dir, it->second), music.volume);
        music_active = music_out.playing();
    } else { music_out.stop(); music_active = false; }
    if (was != music_active) apply_mutes();
}

// ------------------------------------------------------------------ cheat finder
u8 GamePlayer::peek(u16 a) const { return rd(const_cast<Machine&>(m), a); }

static bool searchable(const Machine& m, u16 a) {
    if (a >= 0xC000 && a < 0xE000) return true;
    if (a >= 0xFF80 && a < 0xFFFF) return true;
    if (a >= 0xA000 && a < 0xC000) return m.cart.ram_enabled && !m.cart.ram.empty() && m.cart.info.mbc != 7 && m.cart.info.mbc < 0xFE;
    return false;
}

void GamePlayer::search_begin() {
    cands.clear();
    for (u32 a = 0xA000; a < 0x10000; a++)
        if (searchable(m, (u16)a)) cands.push_back({(u16)a, peek((u16)a)});
    search_started = true;
}

void GamePlayer::search_filter(int mode) {
    std::vector<Cand> out;
    for (auto& c : cands) {
        u8 v = peek(c.addr);
        bool keep = false;
        switch (mode) {
        case 0: keep = v == (u8)search_value; break;
        case 1: keep = v != c.prev; break;
        case 2: keep = v == c.prev; break;
        case 3: keep = v > c.prev; break;
        case 4: keep = v < c.prev; break;
        }
        if (keep) out.push_back({c.addr, v});
    }
    cands.swap(out);
}

void GamePlayer::add_user_cheat(u16 addr, u8 val) {
    char b[64];
    snprintf(b, sizeof b, "01%02X%02X%02X", val, addr & 0xFF, addr >> 8);
    std::string t;
    plat::read_text(plat::join(config_dir(), "cheats.txt"), t);
    if (t.empty()) t = "# Trapaças do jogador (formato GameShark 01VVAAAA). Apague uma linha para desligar.\n";
    if (!t.empty() && t.back() != '\n') t += '\n';
    t += std::string(b) + "\n";
    plat::write_text(plat::join(config_dir(), "cheats.txt"), t);
    for (auto& c : cheats) if (c.addr == addr) { c.val = val; return; }
    cheats.push_back({addr, val});
}

void GamePlayer::draw_cheat_tab() {
    if (fidelity()) { ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "Modo fidelidade ativo: trapaças desligadas."); return; }
    ImGui::TextWrapped("Busca na memória: encontre onde o jogo guarda um número (vidas, dinheiro, energia) e trave o valor. "
                       "Exemplo: com 3 vidas, procure 3; perca uma vida, procure 2; repita até sobrar pouco endereço.");
    if (!search_started) {
        if (ImGui::Button("Começar uma busca", ImVec2(220, 0))) search_begin();
    } else {
        ImGui::Text("%zu endereço(s) possível(is)", cands.size());
        ImGui::SetNextItemWidth(120);
        ImGui::InputInt(ui::L("##valor"), &search_value);
        search_value = std::max(0, std::min(255, search_value));
        ImGui::SameLine();
        if (ImGui::Button("Valor atual é este")) search_filter(0);
        if (ImGui::Button("Mudou")) search_filter(1);
        ImGui::SameLine(); if (ImGui::Button("Não mudou")) search_filter(2);
        ImGui::SameLine(); if (ImGui::Button("Aumentou")) search_filter(3);
        ImGui::SameLine(); if (ImGui::Button("Diminuiu")) search_filter(4);
        ImGui::SameLine(); if (ImGui::Button("Recomeçar")) search_begin();
        ImGui::TextDisabled("Dica: feche o menu, jogue até o número mudar, volte e filtre.");
        if (cands.size() <= 200 && ImGui::BeginTable("cands", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 180))) {
            ImGui::TableSetupColumn("Endereço"); ImGui::TableSetupColumn("Agora"); ImGui::TableSetupColumn("Novo valor"); ImGui::TableSetupColumn("");
            ImGui::TableHeadersRow();
            static int newval[0x10000];
            for (auto& c : cands) {
                ImGui::PushID(c.addr);
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%04X", c.addr);
                u8 v = peek(c.addr);
                ImGui::TableNextColumn(); ImGui::Text("%3d ($%02X)", v, v);
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(90);
                if (newval[c.addr] == 0 && v) newval[c.addr] = v;
                ImGui::InputInt(ui::L("##n"), &newval[c.addr], 0);
                newval[c.addr] = std::max(0, std::min(255, newval[c.addr]));
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Mudar")) wr(m, c.addr, (u8)newval[c.addr]);
                ImGui::SameLine();
                if (ImGui::SmallButton("Travar")) { add_user_cheat(c.addr, (u8)newval[c.addr]); notify("Trapaça criada e salva"); }
                ImGui::PopID();
            }
            ImGui::EndTable();
        } else if (cands.size() > 200) ImGui::TextDisabled("Filtre mais para ver a lista (até 200 endereços).");
    }
    ui::subsection(ui::IC_KEY, "Trapaças ativas");
    if (cheats.empty()) ImGui::TextDisabled("Nenhuma.");
    for (size_t i = 0; i < cheats.size(); i++) {
        ImGui::PushID((int)i);
        ImGui::Text("Endereço %04X travado em %d", cheats[i].addr, cheats[i].val);
        ImGui::PopID();
    }
    if (ImGui::Button("Desligar as trapaças do jogador")) {
        plat::remove_file(plat::join(config_dir(), "cheats.txt"));
        std::vector<u8> r = rom_original; load_mods_and_rom(r);   // reloads only the cheats lists (the ROM copy is discarded)
        notify("Trapaças do jogador desligadas");
    }
    ImGui::SameLine();
    if (ImGui::Button("Abrir arquivo de trapaças")) { plat::make_dirs(config_dir()); if (!plat::file_exists(plat::join(config_dir(), "cheats.txt"))) plat::write_text(plat::join(config_dir(), "cheats.txt"), "# 01VVAAAA\n"); plat::open_in_explorer(plat::join(config_dir(), "cheats.txt")); }
}

// ------------------------------------------------------------------ colour-blind correction
// Daltonisation (Fidaner et al.): simulate the deficiency in LMS space, take the error, and move it
// to channels the viewer distinguishes. Being linear, it collapses into one 3x3 matrix.
void daltonize(uint32_t* px, size_t n, const std::string& type) {
    static std::string cached; static int M[9];
    if (type != cached) {
        const double rgb2lms[9] = {17.8824, 43.5161, 4.11935, 3.45565, 27.1554, 3.86714, 0.0299566, 0.184309, 1.46709};
        const double lms2rgb[9] = {0.0809444479, -0.130504409, 0.116721066, -0.0102485335, 0.0540193266, -0.113614708,
                                   -0.000365296938, -0.00412161469, 0.693511405};
        double sim[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        if (type == "protanopia") { double t[9] = {0, 2.02344, -2.52581, 0, 1, 0, 0, 0, 1}; memcpy(sim, t, sizeof t); }
        else if (type == "deuteranopia") { double t[9] = {1, 0, 0, 0.494207, 0, 1.24827, 0, 0, 1}; memcpy(sim, t, sizeof t); }
        else if (type == "tritanopia") { double t[9] = {1, 0, 0, 0, 1, 0, -0.395913, 0.801109, 0}; memcpy(sim, t, sizeof t); }
        auto mul = [](const double* a, const double* b, double* o) {
            for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) { o[r * 3 + c] = 0; for (int k = 0; k < 3; k++) o[r * 3 + c] += a[r * 3 + k] * b[k * 3 + c]; }
        };
        double t1[9], S[9];
        mul(sim, rgb2lms, t1); mul(lms2rgb, t1, S);              // RGB -> simulated RGB
        const double shift[9] = {0, 0, 0, 0.7, 1, 0, 0.7, 0, 1};  // where the lost information goes
        double E[9], F[9];
        for (int i = 0; i < 9; i++) E[i] = (i % 4 == 0 ? 1 : 0) - S[i];   // I - S
        mul(shift, E, F);
        for (int i = 0; i < 9; i++) M[i] = (int)std::lround(((i % 4 == 0 ? 1 : 0) + F[i]) * 1024);
        cached = type;
    }
    for (size_t i = 0; i < n; i++) {
        uint32_t c = px[i];
        int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
        int R = (M[0] * r + M[1] * g + M[2] * b) >> 10, G = (M[3] * r + M[4] * g + M[5] * b) >> 10, B = (M[6] * r + M[7] * g + M[8] * b) >> 10;
        R = R < 0 ? 0 : R > 255 ? 255 : R; G = G < 0 ? 0 : G > 255 ? 255 : G; B = B < 0 ? 0 : B > 255 ? 255 : B;
        px[i] = (c & 0xFF000000u) | ((uint32_t)R << 16) | ((uint32_t)G << 8) | (uint32_t)B;
    }
}

// ------------------------------------------------------------------ achievements
// assets/conquistas.txt (or the Studio project's mods/conquistas.txt), one per line:
//   id|Nome|Descrição|ENDEREÇO(hex)|operador|valor        operador: = != > >= < <=
static int op_from(const std::string& s) {
    static const char* ops[] = {"=", "!=", ">", ">=", "<", "<="};
    for (int i = 0; i < 6; i++) if (s == ops[i]) return i;
    return 0;
}
static bool op_test(int op, int a, int b) {
    switch (op) { case 0: return a == b; case 1: return a != b; case 2: return a > b; case 3: return a >= b; case 4: return a < b; default: return a <= b; }
}

void GamePlayer::load_achievements() {
    achs.clear();
    std::string t;
    if (!plat::read_text(plat::join(base_dir, "assets/conquistas.txt"), t) && !studio_mods_dir.empty())
        plat::read_text(plat::join(studio_mods_dir, "conquistas.txt"), t);
    for (auto& line : split_lines(t)) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f; size_t p = 0;
        for (;;) { size_t q = line.find('|', p); f.push_back(line.substr(p, q == std::string::npos ? std::string::npos : q - p)); if (q == std::string::npos) break; p = q + 1; }
        if (f.size() < 6) continue;
        Ach a; a.id = f[0]; a.name = f[1]; a.desc = f[2];
        a.addr = (u16)strtol(f[3].c_str(), nullptr, 16); a.op = op_from(trim(f[4])); a.val = atoi(f[5].c_str());
        achs.push_back(a);
    }
    std::string done;
    if (plat::read_text(plat::join(saves_dir(), game_id + ".conquistas"), done))
        for (auto& line : split_lines(done)) {
            size_t b = line.find('|');
            std::string id = line.substr(0, b);
            for (auto& a : achs) if (a.id == id) { a.done = true; a.when = b == std::string::npos ? "" : line.substr(b + 1); }
        }
}

void GamePlayer::save_achievements() {
    if (achs.empty()) return;
    std::string s;
    for (auto& a : achs) if (a.done) s += a.id + "|" + a.when + "\n";
    plat::write_text(plat::join(saves_dir(), game_id + ".conquistas"), s);
}

void GamePlayer::check_achievements() {
    if (achs.empty() || fidelity() || !cheats.empty()) return;     // trapaças desligam as conquistas
    for (auto& a : achs) {
        if (a.done) continue;
        bool cond = op_test(a.op, rd(m, a.addr), a.val);
        if (!cond) { a.armed = true; continue; }                    // must be false at least once first
        if (!a.armed || m.frames < 120) continue;                   // RAM still being initialised by the game
        a.done = true;
        a.when = plat::now_stamp();
        toasts.push_back({"Conquista desbloqueada!", a.name, SDL_GetTicks() + 5000});
        save_achievements();
    }
}

void GamePlayer::draw_achievements_tab() {
    if (achs.empty()) { ImGui::TextDisabled("Este jogo não tem conquistas (o criador pode adicionar no NativeBoy Studio)."); return; }
    int n = 0; for (auto& a : achs) n += a.done;
    ImGui::Text("%d de %zu conquistas", n, achs.size());
    ImGui::ProgressBar(achs.empty() ? 0 : (float)n / achs.size(), ImVec2(-1, 0));
    if (!cheats.empty()) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "Com trapaças ativas, as conquistas não são registradas.");
    for (auto& a : achs) {
        ImGui::PushID(a.id.c_str());
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddCircleFilled(ImVec2(p.x + 16, p.y + 18), 14, a.done ? IM_COL32(230, 180, 40, 255) : IM_COL32(70, 70, 80, 255));
        dl->AddCircleFilled(ImVec2(p.x + 16, p.y + 18), 9, a.done ? IM_COL32(255, 220, 110, 255) : IM_COL32(95, 95, 105, 255));
        ImGui::Dummy(ImVec2(36, 36)); ImGui::SameLine();
        ImGui::BeginGroup();
        if (a.done) ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", a.name.c_str());
        else ImGui::TextDisabled("%s", a.name.c_str());
        std::string sub = a.desc;
        if (a.done && a.when.size() >= 16) sub += "   (" + a.when.substr(8, 2) + "/" + a.when.substr(5, 2) + "/" + a.when.substr(0, 4) + ")";
        ImGui::TextDisabled("%s", sub.c_str());
        ImGui::EndGroup();
        ImGui::PopID();
    }
}

// ------------------------------------------------------------------ play time
void GamePlayer::save_play_time() {
    if (in_studio) return;
    char b[32]; snprintf(b, sizeof b, "%.0f", play_seconds);
    plat::write_text(plat::join(saves_dir(), game_id + ".tempo"), b);
    play_saved = SDL_GetTicks();
}

std::string GamePlayer::play_time_text() const {
    int s = (int)play_seconds, h = s / 3600, mi = (s / 60) % 60;
    if (h > 0) return std::to_string(h) + " h " + std::to_string(mi) + " min";
    return std::to_string(std::max(mi, s > 0 ? 1 : 0)) + " min";
}

// ------------------------------------------------------------------ title screen
// ------------------------------------------------------------------ start screen on phones
// A screen of its own, like an app: the game's picture in a lit LCD (the "continue" picture when there is
// one), the name in pixel letters, and big buttons within reach of the thumb. Lying down, the picture goes
// on the left and the buttons on the right.
void GamePlayer::draw_start_screen_phone(const SDL_Rect& area, float uis) {
    const ui::Pal& P = ui::pal();
    ImGui::PushFont(nullptr, ui::base_size * uis);
    const float fh = ImGui::GetFontSize(), W = (float)area.w, H = (float)area.h;
    const ImVec2 o((float)area.x, (float)area.y);
    ImGui::SetNextWindowPos(o);
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    ImGui::Begin("##inicio_celular", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const double t = ui::now();
    // ---- background: the body of the handheld in the theme's colours, with a soft light and a dot pattern
    {
        const ImU32 top = P.shell, bot = P.shell_dark;
        dl->AddRectFilledMultiColor(o, ImVec2(o.x + W, o.y + H), top, top, bot, bot);
        const float g = fh * 1.6f;
        for (float y = o.y + g / 2; y < o.y + H; y += g)
            for (float x = o.x + g / 2 + (((int)((y - o.y) / g)) & 1) * g / 2; x < o.x + W; x += g)
                dl->AddCircleFilled(ImVec2(x, y), fh * 0.08f, IM_COL32(0, 0, 0, 22), 6);
    }
    // the picture: the moment where "Continuar" goes back to, or the game's icon, or the live screen
    const bool has_auto = plat::file_exists(state_path(0));
    SDL_Texture* pic = has_auto ? thumb(0) : nullptr;
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (!title_icon_tried && ren) {
        title_icon_tried = true;
        std::vector<uint32_t> px; int w = 0, h = 0;
        if (load_png(plat::join(base_dir, "assets/icone.png"), px, w, h)) {
            title_icon = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
            if (title_icon) { SDL_UpdateTexture(title_icon, nullptr, px.data(), w * 4); SDL_SetTextureBlendMode(title_icon, SDL_BLENDMODE_BLEND); SDL_SetTextureScaleMode(title_icon, w < 128 ? SDL_ScaleModeNearest : SDL_ScaleModeLinear); }
        }
    }
    const bool lying = W > H * 1.15f;
    if (start_load) {
        ImGui::SetCursorScreenPos(ImVec2(o.x + W * 0.04f, o.y + H * 0.04f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(fh * 0.8f, fh * 0.7f));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(fh * 0.6f, fh * 0.45f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, fh * 0.8f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, (P.card & 0x00FFFFFF) | 0xF4000000);
        ImGui::BeginChild("carregar", ImVec2(W * 0.92f, H * 0.92f), ImGuiChildFlags_AlwaysUseWindowPadding);
        ui::stack_labels = true;
        if (ui::icon_button(ui::IC_BACK, "Voltar", ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.4f))) start_load = false;
        draw_states_section();
        ui::stack_labels = false;
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
        ImGui::End();
        ImGui::PopFont();
        if (!start_screen) start_load = false;
        return;
    }
    // ---- regions
    ImVec2 s0, s1;            // the LCD
    float col_x, col_w, col_y; // the column of title + buttons
    if (lying) {
        const float sh = std::min(H * 0.78f, (W * 0.46f) * 144.f / 160.f);
        const float sw = sh * 160.f / 144.f;
        s0 = ImVec2(o.x + W * 0.05f, o.y + (H - sh) / 2); s1 = ImVec2(s0.x + sw, s0.y + sh);
        col_x = s1.x + W * 0.05f; col_w = o.x + W - W * 0.05f - col_x; col_y = o.y + H * 0.08f;
    } else {
        const float sw = std::min(W * 0.84f, H * 0.40f * 160.f / 144.f);
        const float sh = sw * 144.f / 160.f;
        s0 = ImVec2(o.x + (W - sw) / 2, o.y + H * 0.09f); s1 = ImVec2(s0.x + sw, s0.y + sh);
        col_x = o.x + W * 0.07f; col_w = W * 0.86f; col_y = s1.y + fh * 1.6f;
    }
    // "NativeBoy" printed above the screen, like on the shell
    {
        const float fs = std::max(8.f, std::round(fh * 0.75f / 8.f) * 8.f);
        const char* brand = "NativeBoy";
        const ImVec2 bs = ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, brand);
        const ImVec2 bp(s0.x + (s1.x - s0.x - bs.x) / 2, s0.y - bs.y - fh * 0.9f);
        if (bp.y > o.y + 2) {
            dl->AddText(ui::font_pixel, fs, bp, P.print, brand);
            for (int i = 0; i < 5; i++) dl->AddCircleFilled(ImVec2(bp.x + bs.x + fs * (0.9f + i * 0.75f), bp.y + bs.y / 2), fs * 0.22f, ui::accent(i), 8);
        }
    }
    // ---- the LCD with the picture (a slow shine passes over it)
    {
        const float pad = fh * 0.8f;
        const ImVec2 f0(s0.x - pad, s0.y - pad), f1(s1.x + pad, s1.y + pad * 1.9f);
        dl->AddRectFilled(ImVec2(f0.x + fh * 0.15f, f0.y + fh * 0.35f), ImVec2(f1.x + fh * 0.15f, f1.y + fh * 0.35f), IM_COL32(0, 0, 0, 70), fh * 0.9f);
        ui::lcd_frame(dl, f0, f1, fh * 0.9f);
        ui::led(dl, ImVec2(f0.x + pad * 0.6f, f1.y - pad * 0.85f), fh * 0.2f, true);
        if (pic) dl->AddImage(ui::tex_ref(pic), s0, s1, uv0, uv1);
        else {
            // no picture yet: a title screen of its own on the LCD (the game's icon, the name, a blinking line)
            const ImU32 lc[4] = {IM_COL32(15, 56, 15, 255), IM_COL32(48, 98, 48, 255), IM_COL32(139, 172, 15, 255), IM_COL32(205, 225, 160, 255)};
            const bool green = ui::theme_gb || console_gbc() == false;
            dl->AddRectFilled(s0, s1, green ? lc[3] : IM_COL32(232, 236, 244, 255));
            const float sw = s1.x - s0.x, sh = s1.y - s0.y;
            float ty = s0.y + sh * 0.16f;
            if (title_icon) {
                const float is = sh * 0.36f;
                dl->AddImage(ui::tex_ref(title_icon), ImVec2(s0.x + (sw - is) / 2, ty), ImVec2(s0.x + (sw + is) / 2, ty + is));
                ty += is + sh * 0.06f;
            } else ty = s0.y + sh * 0.30f;
            float fs = std::max(8.f, std::floor(sh * 0.12f / 8.f) * 8.f);
            while (fs > 8 && ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, game_name.c_str()).x > sw * 0.86f) fs -= 8;
            const ImVec2 nz = ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, game_name.c_str());
            dl->AddText(ui::font_pixel, fs, ImVec2(s0.x + (sw - nz.x) / 2, ty), green ? lc[0] : IM_COL32(40, 30, 90, 255), game_name.c_str());
            if ((SDL_GetTicks() / 600) % 2 == 0) {
                const char* pr = "APERTE START";
                const float ps = std::max(8.f, std::floor(sh * 0.06f / 8.f) * 8.f);
                const ImVec2 pz = ui::font_pixel->CalcTextSizeA(ps, FLT_MAX, 0, pr);
                dl->AddText(ui::font_pixel, ps, ImVec2(s0.x + (sw - pz.x) / 2, s0.y + sh * 0.80f), green ? lc[1] : IM_COL32(90, 80, 140, 255), pr);
            }
        }
        ui::lcd_glass(dl, s0, s1);
        const float k = (float)std::fmod(t * 0.25, 1.6) - 0.3f;      // the shine
        if (k > 0 && k < 1) {
            const float x = s0.x + (s1.x - s0.x) * k, w = (s1.x - s0.x) * 0.18f;
            dl->PushClipRect(s0, s1, true);
            dl->AddQuadFilled(ImVec2(x, s0.y), ImVec2(x + w, s0.y), ImVec2(x + w - (s1.y - s0.y) * 0.4f, s1.y), ImVec2(x - (s1.y - s0.y) * 0.4f, s1.y), IM_COL32(255, 255, 255, 24));
            dl->PopClipRect();
        }
        if (has_auto) {
            const char* tag = "CONTINUAR DAQUI";
            const float ts = std::max(8.f, std::round(fh * 0.6f / 8.f) * 8.f);
            const ImVec2 tz = ui::font_pixel->CalcTextSizeA(ts, FLT_MAX, 0, tag);
            const ImVec2 tp(s0.x + fh * 0.4f, s1.y - tz.y - fh * 0.5f);
            dl->AddRectFilled(ImVec2(tp.x - fh * 0.3f, tp.y - fh * 0.25f), ImVec2(tp.x + tz.x + fh * 0.3f, tp.y + tz.y + fh * 0.25f), IM_COL32(0, 0, 0, 150), fh * 0.25f);
            dl->AddText(ui::font_pixel, ts, tp, IM_COL32(255, 255, 255, 230), tag);
        }
    }
    // ---- title and info
    float y = col_y;
    {
        float fs = std::max(16.f, std::floor(std::min(fh * 2.4f, H / 9.f) / 8.f) * 8.f);
        while (fs > 8 && ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, game_name.c_str()).x > col_w) fs -= 8;
        const ImVec2 ts = ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, game_name.c_str());
        const ImVec2 tp(col_x + (col_w - ts.x) / 2, y);
        dl->AddText(ui::font_pixel, fs, ImVec2(tp.x + fs / 8, tp.y + fs / 8), IM_COL32(0, 0, 0, 120), game_name.c_str());
        dl->AddText(ui::font_pixel, fs, tp, P.light ? P.lcd[0] : IM_COL32(255, 255, 255, 255), game_name.c_str());
        y += ts.y + fh * 0.7f;
        std::string sub = play_seconds >= 60 ? "Tempo de jogo: " + play_time_text() : std::string("Pronto para jogar");
        if (!achs.empty()) { int n = 0; for (auto& a : achs) n += a.done; sub += "  ·  " + std::to_string(n) + "/" + std::to_string(achs.size()) + " conquistas"; }
        const float ss = fh * 0.85f;
        const ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(ss, FLT_MAX, col_w, sub.c_str());
        const ImVec2 sp(col_x + (col_w - sz.x) / 2, y);
        dl->AddRectFilled(ImVec2(sp.x - fh * 0.6f, sp.y - fh * 0.25f), ImVec2(sp.x + sz.x + fh * 0.6f, sp.y + sz.y + fh * 0.25f), IM_COL32(0, 0, 0, 60), fh);
        dl->AddText(ImGui::GetFont(), ss, sp, IM_COL32(255, 255, 255, 225), sub.c_str(), nullptr, col_w);
        y += sz.y + fh * 1.2f;
    }
    // ---- the buttons
    enum { I_CONT, I_NEW, I_LOAD, I_OPT, I_VER };
    struct Item { int id; const char* label; std::string note; ui::Icon ic; };
    std::vector<Item> items;
    if (has_auto) items.push_back({I_CONT, "Continuar", slot_info(0), ui::IC_PLAY});
    items.push_back({I_NEW, has_auto ? "Novo jogo" : "Começar", has_auto ? "" : "Jogo novo", has_auto ? ui::IC_RESET : ui::IC_PLAY});
    if (version_choice()) items.push_back({I_VER, fidelity() ? "Versão: Original" : "Versão: Alta", "toque para trocar", ui::IC_MONITOR});
    items.push_back({I_LOAD, "Carregar", "", ui::IC_SAVE});
    items.push_back({I_OPT, "Opções", "", ui::IC_GEAR});
    const int n = (int)items.size();
    start_sel = ((start_sel + start_move) % n + n) % n;
    start_move = 0;
    int chosen = -1;
    if (start_go) { chosen = items[start_sel].id; start_go = false; }
    const bool show_focus = !pads.empty() || !touch_seen;      // (keyboard / controller: the chosen one has a ring)
    const float gap = fh * 0.6f;
    const float big = std::max(fh * 3.0f, std::min(fh * 3.8f, (o.y + H - y - fh * 1.5f) / 3.2f)), small = big * 0.82f;
    // the smaller buttons: all in one row if their names fit, else two per line, else one per line
    const int rest = n - 1;
    int per = rest;
    {
        auto fits = [&](int k) {
            const float w = (col_w - gap * (k - 1)) / k;
            for (int i = 1; i < n; i++) {
                const float fs = std::max(8.f, std::round(fh * 0.95f / 8.f) * 8.f);
                const float need = ui::icon_size(fh * 1.2f) + fh * 1.6f + ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, items[i].label).x;
                if (need > w) return false;
            }
            return true;
        };
        while (per > 1 && !fits(per)) per--;
    }
    const int lines = (rest + per - 1) / per;
    // the buttons sit low, within reach of the thumbs (as far as the room allows)
    y = std::max(y, o.y + H - (lying ? H * 0.08f : H * 0.07f) - (big + gap + (small + gap) * lines - gap));
    const float small_fs = std::max(8.f, std::round(fh * 0.95f / 8.f) * 8.f);
    auto button = [&](int i, ImVec2 p, ImVec2 sz, bool primary) {
        const Item& it = items[i];
        ImGui::SetCursorScreenPos(p);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("b", sz)) chosen = it.id;
        const bool down = ImGui::IsItemActive();
        ImGui::PopID();
        const float r = ui::theme_gb ? fh * 0.35f : sz.y * 0.28f, dy = down ? fh * 0.15f : 0.f;
        auto darker = [](ImU32 c, float k) { return IM_COL32((int)((c >> IM_COL32_R_SHIFT & 255) * k), (int)((c >> IM_COL32_G_SHIFT & 255) * k), (int)((c >> IM_COL32_B_SHIFT & 255) * k), 255); };
        const ImU32 face = primary ? darker(ui::accent(3), 0.72f) : (P.card & 0x00FFFFFF) | 0xF0000000;
        const ImU32 side = primary ? IM_COL32(0, 0, 0, 110) : IM_COL32(0, 0, 0, 70);
        dl->AddRectFilled(ImVec2(p.x, p.y + fh * 0.22f), ImVec2(p.x + sz.x, p.y + sz.y + fh * 0.22f), side, r);
        dl->AddRectFilled(ImVec2(p.x, p.y + dy), ImVec2(p.x + sz.x, p.y + sz.y + dy), face, r);
        dl->AddRectFilled(ImVec2(p.x + r * 0.5f, p.y + dy + fh * 0.12f), ImVec2(p.x + sz.x - r * 0.5f, p.y + dy + sz.y * 0.42f), IM_COL32(255, 255, 255, primary ? 30 : 16), r * 0.8f);
        if (show_focus && i == start_sel) dl->AddRect(ImVec2(p.x - fh * 0.25f, p.y - fh * 0.25f + dy), ImVec2(p.x + sz.x + fh * 0.25f, p.y + sz.y + fh * 0.25f + dy), IM_COL32(255, 255, 255, (SDL_GetTicks() / 400) % 2 ? 230 : 120), r + fh * 0.2f, 0, fh * 0.15f);
        const ImU32 tc = primary ? IM_COL32(255, 255, 255, 255) : P.card_text;
        const float is = ui::icon_size(primary ? std::min(sz.y * 0.5f, fh * 1.8f) : fh * 1.2f);
        const float fs = primary ? std::max(8.f, std::round(std::min(fh * 1.2f, sz.y * 0.32f) / 8.f) * 8.f) : small_fs;
        const ImVec2 lz = ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, it.label);
        const bool note = !it.note.empty() && sz.x > fh * 12;
        const float nh = note ? fh * 0.8f : 0.f;
        const float cw = is + fh * 0.6f + lz.x;
        const float x0 = p.x + std::max(fh * 0.8f, (sz.x - cw) / 2), cy = p.y + dy + sz.y / 2;
        ui::draw_icon(dl, ImVec2(x0, cy - is / 2), it.ic, is, primary ? IM_COL32(255, 255, 255, 255) : 0, primary ? IM_COL32(255, 255, 255, 170) : ui::accent(i));
        dl->AddText(ui::font_pixel, fs, ImVec2(x0 + is + fh * 0.6f, cy - (lz.y + nh) / 2), tc, it.label);
        if (note) dl->AddText(ImGui::GetFont(), nh, ImVec2(x0 + is + fh * 0.6f, cy - (lz.y + nh) / 2 + lz.y + fh * 0.1f), primary ? IM_COL32(255, 255, 255, 200) : P.card_dim, it.note.c_str());
    };
    // the first one big on its own line, the others side by side under it
    button(0, ImVec2(col_x, y), ImVec2(col_w, big), true);
    y += big + gap;
    for (int i = 1, k = 0; i < n; ) {
        const int cnt = std::min(per, n - i);        // (the last line may have fewer: they share its width)
        const float w = (col_w - gap * (cnt - 1)) / cnt;
        for (int c = 0; c < cnt; c++, i++, k++) button(i, ImVec2(col_x + (w + gap) * c, y), ImVec2(w, small), false);
        y += small + gap;
    }
    if (chosen >= 0) ui::sfx(ui::SFX_OK);
    switch (chosen) {
    case I_CONT: load_state(0); start_screen = false; break;
    case I_NEW: reset(); start_screen = false; notify(has_auto ? "Novo jogo (o save do cartucho continua valendo)" : "Bom jogo!"); break;
    case I_LOAD: start_load = true; break;
    case I_OPT: menu_open = true; want_tab = 1; break;
    case I_VER: toggle_version(); break;
    default: break;
    }
    ImGui::End();
    ImGui::PopFont();
}

void GamePlayer::draw_start_screen(const SDL_Rect& area) {
    float uis = std::max(100, std::min(NB_UI_MAX, cfg.geti("escala_interface", 100))) / 100.f;
#ifdef NB_MOBILE
    draw_start_screen_phone(area, uis);
    return;
#endif
    float bw = 380 * uis;
    ImGui::SetNextWindowPos(ImVec2((float)area.x, (float)area.y));
    ImGui::SetNextWindowSize(ImVec2((float)area.w, (float)area.h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("##inicio", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    float cx = area.w * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // the game's icon above the name
    if (!title_icon_tried && ren) {
        title_icon_tried = true;
        std::vector<uint32_t> px; int w = 0, h = 0;
        if (load_png(plat::join(base_dir, "assets/icone.png"), px, w, h)) {
            title_icon = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
            if (title_icon) { SDL_UpdateTexture(title_icon, nullptr, px.data(), w * 4); SDL_SetTextureBlendMode(title_icon, SDL_BLENDMODE_BLEND); SDL_SetTextureScaleMode(title_icon, w < 128 ? SDL_ScaleModeNearest : SDL_ScaleModeLinear); }
        }
    }
    float title_y = area.h * 0.14f;
    if (title_icon && area.h >= 380) {
        const float is = std::min(84.f * uis, area.h * 0.13f);
        const ImVec2 i0(area.x + cx - is / 2, area.y + area.h * 0.06f);
        dl->AddRectFilled(ImVec2(i0.x - 6, i0.y - 6), ImVec2(i0.x + is + 6, i0.y + is + 6), IM_COL32(20, 14, 40, 200), 14);
        dl->AddImageRounded((ImTextureID)(intptr_t)title_icon, i0, ImVec2(i0.x + is, i0.y + is), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 10);
        title_y = area.h * 0.06f + is + 14;
    }
    // title in pixel letters (on the 8-pixel grid, as large as fits)
    {
        float fs = std::max(16.f, std::floor(std::min(48.f * uis, area.h / 10.f) / 8.f) * 8.f);
        while (fs > 8 && ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, game_name.c_str()).x > area.w * 0.9f) fs -= 8;
        const ImVec2 ts = ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, game_name.c_str());
        const ImVec2 tp(area.x + cx - ts.x / 2, area.y + title_y);
        const ui::Pal& P = ui::pal();
        // light letters with a dark shadow: readable over any picture of the game
        dl->AddText(ui::font_pixel, fs, ImVec2(tp.x + fs / 8, tp.y + fs / 8), ui::theme_gb ? P.lcd[0] : IM_COL32(0, 0, 0, 190), game_name.c_str());
        dl->AddText(ui::font_pixel, fs, tp, ui::theme_gb ? P.lcd[3] : IM_COL32(255, 255, 255, 255), game_name.c_str());
        ImGui::SetCursorPos(ImVec2(0, title_y + ts.y + 10));
    }
    std::string sub = play_seconds >= 60 ? "Tempo de jogo: " + play_time_text() : std::string("Pronto para jogar");
    if (!achs.empty()) { int n = 0; for (auto& a : achs) n += a.done; sub += "   |   Conquistas: " + std::to_string(n) + "/" + std::to_string(achs.size()); }
    ImVec2 ss = ImGui::CalcTextSize(sub.c_str());
    ImGui::SetCursorPos(ImVec2(cx - ss.x / 2, ImGui::GetCursorPosY() + 4));
    {
        const ImVec2 sp = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(ImVec2(sp.x - 10, sp.y - 3), ImVec2(sp.x + ss.x + 10, sp.y + ss.y + 3), IM_COL32(0, 0, 0, 120), 6);
    }
    ImGui::TextColored(ImVec4(0.92f, 0.92f, 0.96f, 1), "%s", sub.c_str());

    ImGui::SetWindowFontScale(1.25f * uis);
    float y = std::max(ImGui::GetCursorPosY() + 30, area.h * 0.42f);
    bool has_auto = plat::file_exists(state_path(0));
    if (start_load) {
        ImGui::SetWindowFontScale(uis);
#ifdef NB_MOBILE
        y = area.h * 0.06f;
        ImGui::SetCursorPos(ImVec2(area.w * 0.04f, y));
        ImGui::BeginChild("load", ImVec2(area.w * 0.92f, area.h - y - area.h * 0.04f), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        ui::stack_labels = true;
        if (ui::icon_button(ui::IC_BACK, "Voltar", ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.4f))) start_load = false;
        draw_states_section();
        ui::stack_labels = false;
#else
        ImGui::SetCursorPos(ImVec2(std::max(10.f, cx - 400 * uis), y));
        ImGui::BeginChild("load", ImVec2(std::min(800 * uis, area.w - 20.f), area.h - y - 20), ImGuiChildFlags_Borders);
        draw_states_section();
        if (ImGui::Button("Voltar", ImVec2(200, 0))) start_load = false;
#endif
        ImGui::EndChild();
        ImGui::End();
        if (!start_screen) start_load = false;      // a state was loaded: the game starts
        return;
    }
    // the selection moves with keyboard / controller (see handle_event) or the mouse
    enum { I_CONT, I_NEW, I_LOAD, I_OPT, I_QUIT, I_VER };
    std::vector<std::pair<int, std::string>> items;
    if (has_auto) items.push_back({I_CONT, "Continuar  (" + slot_info(0) + ")"});
    items.push_back({I_NEW, "Novo jogo"});
    if (version_choice()) items.push_back({I_VER, fidelity() ? "Versão:  < Original >" : "Versão:  < Qualidade alta >"});
    items.push_back({I_LOAD, "Carregar estado salvo"});
    items.push_back({I_OPT, "Opções"});
#ifndef __EMSCRIPTEN__
    items.push_back({I_QUIT, "Sair"});        // (in the browser the page is simply closed)
#endif
    int n = (int)items.size();
    start_sel = ((start_sel + start_move) % n + n) % n;
    start_move = 0;
    int chosen = -1;
    if (start_go) { chosen = items[start_sel].first; start_go = false; }
    {   // a small "screen" with the options in pixel letters and the arrow at the chosen one
        const ui::Pal& P = ui::pal();
        float fs = std::max(8.f, std::round(16.f * uis / 8.f) * 8.f);
        float widest = 0;
        for (auto& it : items) widest = std::max(widest, ui::font_pixel->CalcTextSizeA(fs, FLT_MAX, 0, it.second.c_str()).x);
        while (fs > 8 && widest + fs * 4 > area.w * 0.9f) { widest *= (fs - 8) / fs; fs -= 8; }
        const float rh = fs + 18, pw = std::max(bw, widest + fs * 4), ph = n * rh + 28;
        const ImVec2 a0(area.x + cx - pw / 2, area.y + y - 14), a1(a0.x + pw, a0.y + ph);
        if (ui::theme_gb) {
            ui::lcd_frame(dl, ImVec2(a0.x - 10, a0.y - 10), ImVec2(a1.x + 10, a1.y + 10), 10);
            ui::led(dl, ImVec2(a0.x + 2, a0.y + 6), 3.f, true);
        } else {
            dl->AddRectFilled(ImVec2(a0.x + 3, a0.y + 5), ImVec2(a1.x + 3, a1.y + 5), IM_COL32(0, 0, 0, 90), 14);
            dl->AddRectFilled(a0, a1, (P.card & 0x00FFFFFF) | 0xEE000000, 14);
            ui::stripe(dl, a0.x + 16, a1.x - 16, a0.y + 6, 3);
        }
        float ry = a0.y + 16;
        for (int i = 0; i < n; i++) {
            const bool sel = i == start_sel;
            ImGui::SetCursorScreenPos(ImVec2(a0.x + 6, ry));
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("op", ImVec2(pw - 12, rh))) chosen = items[i].first;
            ImVec2 md = ImGui::GetIO().MouseDelta;
            if (ImGui::IsItemHovered() && (md.x != 0 || md.y != 0)) start_sel = i;
            ImGui::PopID();
            if (sel) dl->AddRectFilled(ImVec2(a0.x + 8, ry + 2), ImVec2(a1.x - 8, ry + rh - 2), ui::theme_gb ? P.lcd[2] : (P.shell & 0x00FFFFFF) | 0xCC000000, ui::theme_gb ? 2.f : 8.f);
            const ImU32 tc = ui::theme_gb ? P.lcd[0] : IM_COL32(255, 255, 255, sel ? 255 : 210);
            const float ty = ry + (rh - fs) / 2;
            // the blinking arrow of the old cartridge menus
            if (sel && (SDL_GetTicks() / 400) % 2 == 0) dl->AddText(ui::font_pixel, fs, ImVec2(a0.x + fs * 0.9f, ty), ui::theme_gb ? P.lcd[0] : ui::accent(3), "\xE2\x96\xB6");
            dl->AddText(ui::font_pixel, fs, ImVec2(a0.x + fs * 2.6f, ty), tc, items[i].second.c_str());
            ry += rh;
        }
    }
    if (chosen >= 0) ui::sfx(chosen == I_QUIT ? ui::SFX_BACK : ui::SFX_OK);
    switch (chosen) {
    case I_CONT: load_state(0); start_screen = false; break;
    case I_NEW: reset(); start_screen = false; notify(has_auto ? "Novo jogo (o save do cartucho continua valendo)" : "Bom jogo!"); break;
    case I_LOAD: start_load = true; break;
    case I_OPT: menu_open = true; want_tab = 1; break;
    case I_QUIT: want_quit = true; break;
    case I_VER: toggle_version(); break;
    default: break;
    }
    ImGui::SetWindowFontScale(uis);
#ifdef NB_MOBILE
    const char* hint = "Toque numa opção    Voltar do celular: opções";
#else
    const char* hint = "Setas ou direcional: escolher    Enter, A ou Start: confirmar    Esc: opções";
#endif
    ImVec2 hs = ImGui::CalcTextSize(hint);
    ImGui::SetCursorPos(ImVec2(cx - hs.x / 2, area.h - hs.y - 18));
    {
        const ImVec2 hp = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(ImVec2(hp.x - 12, hp.y - 4), ImVec2(hp.x + hs.x + 12, hp.y + hs.y + 4), IM_COL32(0, 0, 0, 120), 6);
    }
    ImGui::TextColored(ImVec4(0.90f, 0.90f, 0.94f, 1), "%s", hint);
    ImGui::End();
}

// ------------------------------------------------------------------ bloom
// bright parts, shrunk to 1/4 and stretched back with smooth filtering, added on top of the picture
void GamePlayer::render_bloom(SDL_Renderer* r, const SDL_Rect& dst) {
    int bw = vs.base_w / 4, bh = vs.base_h / 4;
    if (bw < 1 || bh < 1) return;
    if (!bloom_tex || bloom_w != bw || bloom_h != bh) {
        if (bloom_tex) SDL_DestroyTexture(bloom_tex);
        bloom_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, bw, bh);
        if (!bloom_tex) return;
        SDL_SetTextureScaleMode(bloom_tex, SDL_ScaleModeLinear);
        SDL_SetTextureBlendMode(bloom_tex, SDL_BLENDMODE_ADD);
        bloom_w = bw; bloom_h = bh;
    }
    static std::vector<uint32_t> px;
    px.assign((size_t)bw * bh, 0);
    const uint32_t* s = vs.base_px;
    int W = vs.base_w;
    for (int y = 0; y < bh; y++)
        for (int x = 0; x < bw; x++) {
            unsigned R = 0, G = 0, B = 0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) {
                    uint32_t c = s[(size_t)(y * 4 + j) * W + x * 4 + i];
                    int r_ = (c >> 16) & 255, g_ = (c >> 8) & 255, b_ = c & 255;
                    int l = (r_ * 77 + g_ * 150 + b_ * 29) >> 8;
                    if (l > 150) { int k = (l - 150) * 2; R += r_ * k >> 8; G += g_ * k >> 8; B += b_ * k >> 8; }
                }
            px[(size_t)y * bw + x] = 0xFF000000u | (std::min(255u, R / 16) << 16) | (std::min(255u, G / 16) << 8) | std::min(255u, B / 16);
        }
    SDL_UpdateTexture(bloom_tex, nullptr, px.data(), bw * 4);
    int a = std::max(0, std::min(100, cfg.geti("brilho", 0)));
    SDL_SetTextureAlphaMod(bloom_tex, (Uint8)(a * 255 / 100));
    // a little bigger than the picture so the glow spreads past the edges of bright areas
    SDL_Rect g{dst.x - dst.w / (bw * 2), dst.y - dst.h / (bh * 2), dst.w + dst.w / bw, dst.h + dst.h / bh};
    SDL_RenderCopy(r, bloom_tex, nullptr, &g);
}

// ------------------------------------------------------------------ recording (GIF / video) and gallery
std::string GamePlayer::captures_dir() const { return plat::join(user_dir.empty() ? base_dir : user_dir, "capturas"); }

static void frame_source(const Machine& m, const uint32_t*& px, int& w, int& h) {
    if (m.widescreen) { px = m.fbw; w = Machine::WIDE_W; } else { px = m.fb; w = 160; }
    h = 144;
}

void GamePlayer::toggle_gif() {
    if (gif.on()) { gif.stop(); notify("GIF salvo: " + plat::file_name(gif.path)); return; }
    const uint32_t* px; int w, h; frame_source(m, px, w, h);
    plat::make_dirs(captures_dir());
    if (gif.start(plat::join(captures_dir(), game_id + "_" + plat::now_stamp() + ".gif"), w * 2, h * 2)) notify("Gravando GIF (até 1 minuto). F6 para parar.");
    else notify("Não foi possível criar o GIF");
}

void GamePlayer::toggle_video() {
    if (video.on()) { video.stop(); notify("Vídeo salvo: " + plat::file_name(video.path)); return; }
    const uint32_t* px; int w, h; frame_source(m, px, w, h);
    plat::make_dirs(captures_dir());
    if (video.start(plat::join(captures_dir(), game_id + "_" + plat::now_stamp() + ".avi"), w * 3, h * 3, m.apu->sample_rate)) notify("Gravando vídeo com som. F7 para parar.");
    else notify("Não foi possível criar o vídeo");
}

void GamePlayer::record_frame() {
    const uint32_t* px; int w, h; frame_source(m, px, w, h);
    if (gif.on()) { gif.add_frame(px, w, h, 2); if (!gif.on()) notify("GIF salvo (limite de 1 minuto)"); }
    if (video.on()) { video.add_frame(px, w, h, 3); if (!video.on()) notify("Vídeo salvo"); }
}

void GamePlayer::draw_gallery_tab() {
    std::string dir = captures_dir();
    ImGui::TextWrapped("Capturas de tela (F12), GIFs (F6), vídeos com som (F7) e áudio gravado ficam na pasta capturas do jogo. "
                       "Os vídeos são .avi (abrem no Filmes e TV/Media Player do Windows, no VLC e em editores de vídeo).");
    if (ImGui::Button("Abrir pasta de capturas")) { plat::make_dirs(dir); plat::open_in_explorer(dir); }
    ImGui::SameLine();
    if (ImGui::Button(gif.on() ? "Parar GIF (F6)" : "Gravar GIF (F6)")) { toggle_gif(); menu_open = false; }
    ImGui::SameLine();
    if (ImGui::Button(video.on() ? "Parar vídeo (F7)" : "Gravar vídeo (F7)")) { toggle_video(); menu_open = false; }
    std::vector<std::string> files;
    for (auto& f : plat::list_dir(dir, false)) {
        std::string l = f; for (auto& c : l) c = (char)tolower((unsigned char)c);
        if (l.size() > 4 && (l.rfind(".png") == l.size() - 4 || l.rfind(".gif") == l.size() - 4 || l.rfind(".avi") == l.size() - 4 || l.rfind(".wav") == l.size() - 4)) files.push_back(f);
    }
    std::sort(files.begin(), files.end(), [&](const std::string& a, const std::string& b) { return plat::file_mtime(plat::join(dir, a)) > plat::file_mtime(plat::join(dir, b)); });
    if (files.empty()) { ImGui::TextDisabled("Nenhuma captura ainda."); return; }
    ImGui::BeginChild("gal", ImVec2(0, 0));
    const float tw = 176, th = 158;
    int per_row = std::max(1, (int)(ImGui::GetContentRegionAvail().x / (tw + 16)));
    int shown = 0, del = -1;
    for (size_t i = 0; i < files.size() && shown < 60; i++, shown++) {
        const std::string full = plat::join(dir, files[i]);
        ImGui::PushID((int)i);
        if (i % per_row) ImGui::SameLine();
        ImGui::BeginGroup();
        std::string ext = files[i].substr(files[i].size() - 3);
        SDL_Texture* t = nullptr;
        if (ren && (ext == "png" || ext == "gif" || ext == "PNG" || ext == "GIF")) {
            auto it = gallery_thumbs.find(full);
            if (it != gallery_thumbs.end()) t = it->second;
            else {
                std::vector<uint32_t> px; int w, h;
                if (load_png(full, px, w, h)) {    // stb also reads the first frame of a GIF
                    t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
                    if (t) SDL_UpdateTexture(t, nullptr, px.data(), w * 4);
                }
                gallery_thumbs[full] = t;
            }
        }
        if (t) ImGui::Image((ImTextureID)(intptr_t)t, ImVec2(tw, th));
        else {
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + tw, p.y + th), IM_COL32(40, 42, 50, 255), 6);
            const char* lbl = ext == "avi" ? "VÍDEO" : ext == "wav" ? "ÁUDIO" : "ARQUIVO";
            ImVec2 ts = ImGui::CalcTextSize(lbl);
            if (ext == "avi") dl->AddTriangleFilled(ImVec2(p.x + tw / 2 - 14, p.y + th / 2 - 30), ImVec2(p.x + tw / 2 - 14, p.y + th / 2 + 2), ImVec2(p.x + tw / 2 + 16, p.y + th / 2 - 14), IM_COL32(230, 230, 230, 255));
            dl->AddText(ImVec2(p.x + (tw - ts.x) / 2, p.y + th / 2 + 14), IM_COL32(200, 200, 200, 255), lbl);
            ImGui::Dummy(ImVec2(tw, th));
        }
        std::string label = files[i];
        if (label.size() > 24) label = "..." + label.substr(label.size() - 21);
        ImGui::TextDisabled("%s", label.c_str());
        if (ImGui::SmallButton("Abrir")) plat::open_url(full);
        ImGui::SameLine();
        if (ImGui::SmallButton("Apagar")) del = (int)i;
        ImGui::EndGroup();
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (del >= 0) {
        std::string full = plat::join(dir, files[del]);
        auto it = gallery_thumbs.find(full);
        if (it != gallery_thumbs.end()) { if (it->second) SDL_DestroyTexture(it->second); gallery_thumbs.erase(it); }
        plat::remove_file(full);
    }
}

// ------------------------------------------------------------------ top bar (appears when the mouse goes to the top)
void GamePlayer::draw_topbar(const SDL_Rect& area) {
#ifdef NB_MOBILE
    return;          // (phones: no mouse to hover the top; the round buttons do this)
#endif
    if (in_studio || !cfg.getb("barra_superior", true) || mouse_idle) return;
    ImVec2 mp = ImGui::GetIO().MousePos;
    static float shown = 0;
    bool want = mp.y >= area.y && mp.y < area.y + 70 && mp.x >= area.x && mp.x < area.x + area.w;
    shown = std::max(0.f, std::min(1.f, shown + (want ? 0.2f : -0.1f)));
    if (shown <= 0) return;
    ImGui::SetNextWindowPos(ImVec2((float)area.x, (float)area.y));
    ImGui::SetNextWindowSize(ImVec2((float)area.w, 0));
    ImGui::SetNextWindowBgAlpha(0.78f * shown);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, shown);
    ImGui::Begin("##barra", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    if (ImGui::Button("Menu")) menu_open = true;
    ImGui::SameLine(); if (ImGui::Button(paused ? "Continuar" : "Pausar")) paused = !paused;
    ImGui::SameLine(); if (ImGui::Button("Salvar estado")) save_state(1);
    ImGui::SameLine(); if (ImGui::Button("Carregar")) load_state(1);
    ImGui::SameLine(); if (ImGui::Button("Captura")) screenshot();
    ImGui::SameLine(); if (ImGui::Button(video.on() ? "Parar vídeo" : "Gravar vídeo")) toggle_video();
    ImGui::SameLine(); if (ImGui::Button(cfg.getb("fullscreen", false) ? "Sair da tela cheia" : "Tela cheia")) want_fullscreen_toggle = true;
    std::string right = game_name + (emulation ? "  ·  emulação" : "  ·  nativo") + (play_seconds >= 60 ? "  ·  " + play_time_text() : "");
    float rw = ImGui::CalcTextSize(right.c_str()).x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 20, (float)area.w - rw - 20));
    ImGui::TextDisabled("%s", right.c_str());
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ------------------------------------------------------------------ remembered scenery on disk
extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality);
extern "C" char* stbi_zlib_decode_malloc(const char* buffer, int len, int* outlen);

void GamePlayer::scenery_save() {
    if (in_studio || fidelity() || !m.widescreen || !cfg.getb("cenario_salvo", true) || game_id.empty()) return;
    std::vector<u8> d = m.wide_export();
    if (d.size() < 64 || d.size() > 200u * 1024 * 1024) return;
    int clen = 0;
    unsigned char* c = stbi_zlib_compress(d.data(), (int)d.size(), &clen, 5);
    if (!c) return;
    std::vector<u8> out(8 + (size_t)clen);
    uint32_t raw = (uint32_t)d.size();
    memcpy(out.data(), "NBCZ", 4); memcpy(out.data() + 4, &raw, 4); memcpy(out.data() + 8, c, (size_t)clen);
    free(c);
    plat::make_dirs(saves_dir());
    plat::write_file(plat::join(saves_dir(), game_id + ".cenario"), out.data(), out.size());
}

static bool read_scenery_file(const std::string& path, std::vector<u8>& d) {
    std::vector<u8> in;
    if (!plat::read_file(path, in) || in.size() < 16 || memcmp(in.data(), "NBCZ", 4)) return false;
    int n = 0;
    char* raw = stbi_zlib_decode_malloc((const char*)in.data() + 8, (int)in.size() - 8, &n);
    if (!raw) return false;
    d.assign((u8*)raw, (u8*)raw + n);
    free(raw);
    return true;
}

void GamePlayer::scenery_load() {
    if (in_studio || fidelity() || game_id.empty()) return;
    std::vector<u8> d;
    // the game's map (made by the Studio when exporting): places the player has not been to yet
    if (cfg.getb("mapa_do_jogo", true) && read_scenery_file(plat::join(base_dir, "config/mapa_cenario.cenario"), d)) {
        m.wide_import(d, true);
        atlas_places = 0;
        for (auto& sc : m.wide_scenes) atlas_places += sc.atlas;
    }
    // what this player saw in earlier sessions
    if (cfg.getb("cenario_salvo", true) && read_scenery_file(plat::join(saves_dir(), game_id + ".cenario"), d)) m.wide_import(d);
}

// ------------------------------------------------------------------ link cable (menu)
void GamePlayer::draw_link_section(float uis) {
    const int st = netlink.status();
    const ImVec4 ok_col(0.55f, 0.9f, 0.6f, 1), warn_col(1.f, 0.8f, 0.4f, 1), bad_col(1.f, 0.5f, 0.5f, 1);
    auto copy_button = [&](const char* id, const std::string& text) {
        ImGui::SameLine();
        if (ImGui::SmallButton(id)) { SDL_SetClipboardText(text.c_str()); notify("Copiado: " + text); }
    };
    if (st == 0) {
        if (!link_scanning) link_scanning = netlink.lan_scan_start();
        if (ImGui::Button("Hospedar (o outro se conecta a mim)")) {
            std::string e;
            if (netlink.host(NB_LINK_PORT, e)) notify("Aguardando o outro jogador");
            else notify(e);
        }
        ImGui::TextDisabled("Entrar no jogo de um amigo: cole o código de convite dele (ou o endereço IP).");
        ImGui::SetNextItemWidth(std::min(260.f * uis, ImGui::GetContentRegionAvail().x * 0.6f));
        bool enter = ImGui::InputTextWithHint("##convite", "NB-XXXXX-XXXXX-X  ou  192.168.0.10", link_addr, sizeof link_addr, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Conectar") || enter) && link_addr[0]) {
            std::string ip, e; int port = NB_LINK_PORT;
            if (!NetLink::parse_invite(link_addr, ip, port)) notify("Código inválido: confira as letras (o código tem o formato NB-XXXXX-XXXXX-X).");
            else if (netlink.connect_to(ip, port, e)) { notify("Cabo link conectado"); netlink.lan_scan_stop(); link_scanning = false; }
            else notify(e);
        }
        auto lan = netlink.lan_games();
        if (link_scanning) {
            if (lan.empty()) ImGui::TextDisabled("Ninguém hospedando este jogo na sua rede (Wi-Fi) agora.");
            for (size_t i = 0; i < lan.size(); i++) {
                ImGui::PushID((int)i);
                ImGui::TextColored(ok_col, "Na sua rede: %s em %s", lan[i].name.c_str(), lan[i].ip.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Entrar")) {
                    std::string e;
                    if (netlink.connect_to(lan[i].ip, lan[i].port, e)) { notify("Cabo link conectado"); netlink.lan_scan_stop(); link_scanning = false; }
                    else notify(e);
                }
                ImGui::PopID();
            }
        }
        return;
    }
    if (link_scanning) { netlink.lan_scan_stop(); link_scanning = false; }
    if (st == 1) {
        ImGui::TextWrapped("%s", netlink.status_text().c_str());
        auto ips = NetLink::local_ips();
        if (!ips.empty()) {
            std::string c = NetLink::invite_code(ips[0], NB_LINK_PORT);
            ImGui::TextWrapped("Na mesma rede (Wi-Fi), o outro jogador vê você na lista dele. Ou mande este código:");
            ImGui::Text("Rede local: %s", c.c_str());
            copy_button("Copiar##l", c);
        }
        const int us = netlink.upnp_state();
        if (us == 0 || us == 3) {
            if (ImGui::Button("Abrir a porta no roteador (para jogar pela internet)")) netlink.upnp_open_async(NB_LINK_PORT);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pede ao roteador (UPnP) para deixar o outro jogador chegar até você pela internet.\nA porta é fechada de novo quando o jogo termina.");
        }
        if (us == 1) ImGui::TextDisabled("Falando com o roteador...");
        if (us != 0) {
            std::string msg = netlink.upnp_message();
            ImGui::PushStyleColor(ImGuiCol_Text, us == 2 && !NetLink::is_private_ip(netlink.external_ip()) ? ok_col : us == 1 ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : warn_col);
            ImGui::TextWrapped("%s", msg.c_str());
            ImGui::PopStyleColor();
        }
        std::string ext = netlink.external_ip();
        if (us == 2 && !ext.empty() && !NetLink::is_private_ip(ext)) {
            std::string c = NetLink::invite_code(ext, NB_LINK_PORT);
            ImGui::Text("Internet: %s", c.c_str());
            copy_button("Copiar##i", c);
            ImGui::TextDisabled("Mande este código ao amigo; ele cola em \"Entrar no jogo de um amigo\".");
        }
        if (ImGui::Button("Cancelar")) netlink.close();
        return;
    }
    ImGui::TextColored(ok_col, "%s", netlink.status_text().c_str());
    if (netlink.partner_game_differs()) ImGui::TextColored(bad_col, "O outro jogador está com outro jogo (ou outra versão dele): a troca pode não funcionar.");
    const int p = netlink.ping_ms();
    if (p > 80) ImGui::TextColored(warn_col, "Atraso alto (%d ms): trocas e batalhas ficam lentas e alguns jogos podem desistir da conexão.", p);
    else if (p >= 0) ImGui::TextDisabled("Conexão boa para o cabo link.");
    if (ImGui::Button("Desconectar o cabo")) { netlink.close(); m.link = nullptr; }
}

// ================================================================== exclusive to native code
// ---- "Sem lentidão" ---------------------------------------------------------------------------
// Automatic: a game that normally waits for the screen (HALT) every frame and then misses a frame
// was slowing down; it gets the faster processor for a while (1.5 s after the last slow frame).
// Games that never wait (they poll the screen in a loop) are left alone unless the player asks.
void GamePlayer::boost_before_frame() {
    const std::string mode = fidelity() ? "desligado" : cfg.get("sem_lentidao", "auto");
    int k = 1;
    if (mode == "2x") k = 2;
    else if (mode == "4x") k = 4;
    else if (mode == "auto") k = boost_hold > 0 ? 2 : 1;
    m.cpu_boost = k;
    m.boost_vblank_only = false;
}

void GamePlayer::boost_after_frame() {
    if (m.frame_waited) frames_since_wait = 0;
    else if (frames_since_wait < (1 << 20)) frames_since_wait++;
    // slow frame: no wait in it, though the game waited a moment ago
    const bool slow = !m.frame_waited && frames_since_wait > 0 && frames_since_wait < 300;
    if (slow) boost_hold = 90;
    else if (boost_hold > 0) boost_hold--;
    if (m.cpu_boost > 1) boost_frames++;
}

// ---- "Raio-X" ---------------------------------------------------------------------------------
void GamePlayer::xray_load_names(const std::string& csv_path) {
    xray.names_tried = true;
    xray.fns.clear();
    std::string t;
    if (!plat::read_text(csv_path, t)) return;
    size_t p = 0;
    bool header = true;
    while (p < t.size()) {
        size_t e = t.find('\n', p);
        if (e == std::string::npos) e = t.size();
        std::string line = t.substr(p, e - p);
        p = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (header) { header = false; continue; }
        // nome;banco;endereco;...
        size_t a = line.find(';'), b = a == std::string::npos ? a : line.find(';', a + 1), c = b == std::string::npos ? b : line.find(';', b + 1);
        if (c == std::string::npos) continue;
        const u32 bank = (u32)strtoul(line.substr(a + 1, b - a - 1).c_str(), nullptr, 16);
        const u32 addr = (u32)strtoul(line.substr(b + 1, c - b - 1).c_str(), nullptr, 16);
        xray.fns.push_back({(bank << 16) | addr, line.substr(0, a)});
    }
    std::sort(xray.fns.begin(), xray.fns.end());
}

u32 GamePlayer::xray_fn_of(u32 s) const {
    if (s == Machine::PROF_WAIT) return s;
    const u32 bank = s >> 16, pc = s & 0xFFFF;
    if (bank == 0xFF) return 0xFF0000u | (pc & 0xFF00);            // code in RAM: by 256-byte block
    // the function that starts at or before the address, in the same bank (and the same half of the map)
    auto it = std::upper_bound(xray.fns.begin(), xray.fns.end(), std::make_pair(s, std::string("\xff")));
    if (it != xray.fns.begin()) {
        --it;
        const u32 fb = it->first >> 16, fa = it->first & 0xFFFF;
        if (fb == bank && (fa < 0x4000) == (pc < 0x4000) && pc - fa < 0x1000) return it->first;
    }
    return (bank << 16) | (pc & 0xFFC0);                          // unknown: by 64-byte block
}

std::string GamePlayer::xray_name(u32 key) const {
    if (key == Machine::PROF_WAIT) return "Esperando a tela (parado)";
    char b[48];
    if ((key >> 16) == 0xFF) { snprintf(b, sizeof b, "Código na RAM %04X", key & 0xFFFF); return b; }
    auto it = std::lower_bound(xray.fns.begin(), xray.fns.end(), std::make_pair(key, std::string()));
    if (it != xray.fns.end() && it->first == key) return it->second;
    snprintf(b, sizeof b, "Trecho %02X:%04X", key >> 16, key & 0xFFFF);
    return b;
}

void GamePlayer::xray_collect() {
    const bool want = xray.wanted || (!fidelity() && cfg.getb("raio_x", false));
    m.prof = want ? &xray.samples : nullptr;
    if (!want) { xray.samples.clear(); return; }
    if (!xray.names_tried) xray_load_names(plat::join(base_dir, "config/funcoes.csv"));
    // older samples fade (about 2 seconds of memory)
    const float k = 0.93f;
    for (auto it = xray.heat.begin(); it != xray.heat.end();) { it->second *= k; if (it->second < 0.01f) it = xray.heat.erase(it); else ++it; }
    xray.wait *= k; xray.native_t *= k; xray.emu_t *= k; xray.total *= k;
    for (u32 s : xray.samples) {
        xray.total += 1;
        if (s == Machine::PROF_WAIT) { xray.wait += 1; continue; }
        const u32 bank = s >> 16, pc = s & 0xFFFF;
        bool nat = false;
        if (native) nat = bank == 0xFF ? native->find(-1, (u16)pc) != nullptr : native->find((int)bank, (u16)pc) != nullptr;
        (nat ? xray.native_t : xray.emu_t) += 1;
        xray.heat[xray_fn_of(s)] += 1;
    }
    xray.samples.clear();
}

// the overlay: where the processor is, right now, by function of the game
void GamePlayer::draw_xray_overlay(const SDL_Rect& area) {
    if (fidelity() || !cfg.getb("raio_x", false) || menu_open || start_screen) return;
    if (xray.total < 1) return;
    const float uis = std::max(100, std::min(NB_UI_MAX, cfg.geti("escala_interface", 100))) / 100.f;
    ImGui::PushFont(nullptr, ui::base_size * uis * 0.9f);
    const float fh = ImGui::GetFontSize(), w = fh * 19;
    ImGui::SetNextWindowPos(ImVec2((float)(area.x + area.w) - w - fh * 0.6f, (float)area.y + fh * 0.6f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(16, 18, 26, 215));        // (dark in any theme: readable over the game)
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(235, 238, 245, 255));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, IM_COL32(150, 155, 170, 255));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 40));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, fh * 0.5f);
    ImGui::Begin("##raio_x", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    {
        const float fs = std::max(8.f, std::round(fh * 0.9f / 8.f) * 8.f);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddText(ui::font_pixel, fs, p, ui::accent(3), "RAIO-X");
        ImGui::Dummy(ImVec2(1, fs + fh * 0.2f));
    }
    // the time split: native / emulated / waiting
    const float busy = std::max(1e-3f, xray.native_t + xray.emu_t), all = std::max(1e-3f, xray.total);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float bw = ImGui::GetContentRegionAvail().x, bh = fh * 0.55f;
        const float a = xray.native_t / all, b = xray.emu_t / all;
        dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), IM_COL32(60, 60, 70, 255), bh / 2);
        dl->AddRectFilled(p, ImVec2(p.x + bw * a, p.y + bh), IM_COL32(60, 190, 110, 255), bh / 2);
        if (b > 0.002f) dl->AddRectFilled(ImVec2(p.x + bw * a, p.y), ImVec2(p.x + bw * (a + b), p.y + bh), IM_COL32(230, 160, 40, 255));
        ImGui::Dummy(ImVec2(bw, bh + fh * 0.15f));
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.55f, 1), "Nativo %.0f%%", 100 * xray.native_t / all);
        ImGui::SameLine(); ImGui::TextColored(ImVec4(0.95f, 0.7f, 0.3f, 1), "Emulado %.0f%%", 100 * xray.emu_t / all);
        ImGui::SameLine(); ImGui::TextDisabled("Parado %.0f%%", 100 * xray.wait / all);
    }
    // the functions that use the processor most
    std::vector<std::pair<float, u32>> top;
    for (auto& h : xray.heat) top.push_back({h.second, h.first});
    std::sort(top.rbegin(), top.rend());
    for (size_t i = 0; i < top.size() && i < 7; i++) {
        const float share = top[i].first / busy;
        if (share < 0.01f) break;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float bw = ImGui::GetContentRegionAvail().x;
        dl->AddRectFilled(p, ImVec2(p.x + bw * std::min(1.f, share), p.y + ImGui::GetTextLineHeight()), (ui::accent((int)i) & 0x00FFFFFF) | 0x70000000, fh * 0.2f);
        std::string nm = xray_name(top[i].second);
        if (nm.size() > 26) nm = nm.substr(0, 25) + "…";
        ImGui::Text(" %3.0f%%  %s", 100 * share, nm.c_str());
    }
    if (boost_frames) ImGui::TextDisabled("Lentidão evitada: %llu quadros", (unsigned long long)boost_frames);
    if (m.cpu_boost > 1) ImGui::TextColored(ImVec4(0.5f, 0.8f, 1, 1), "Processador %dx agora", m.cpu_boost);
    ImGui::End();
    ImGui::PopStyleColor(4);
    ImGui::PopFont();
}

void GamePlayer::toggle_version() {
    const bool fid = !fidelity();
    cfg.set("fidelity", fid ? "1" : "0"); cfg.save();
    reset(); want_resize = true;
    notify(fid ? "Versão original: igual ao aparelho" : "Versão em qualidade alta");
}

// ---------------------------------------------------------------- pause screen (PC)
// Big cards over the dimmed game: arrows / d-pad choose, Enter / A confirms, Esc / B goes back to the game.
void GamePlayer::draw_pause(const SDL_Rect& area) {
    const ui::Pal& P = ui::pal();
    const float uis = std::max(100, std::min(NB_UI_MAX, cfg.geti("escala_interface", 100))) / 100.f;
    ImGui::PushFont(nullptr, ui::base_size * uis);
    const float fh = ImGui::GetFontSize(), W = (float)area.w, H = (float)area.h;
    const ImVec2 o((float)area.x, (float)area.y);
    ImGui::SetNextWindowPos(o);
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    ImGui::Begin("##pausa", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float appear = ui::ease_out((float)std::min(1.0, (ui::now() - menu_t0) / 0.18));
    // the game stays visible, dimmed, with the theme's colour
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), (P.shell_dark & 0x00FFFFFF) | ((ImU32)(170 * appear) << 24));

    // ---- the cards
    enum { A_CONT, A_SAVE, A_LOAD, A_REWIND, A_OPT, A_HOME };
    struct Card { int id; ui::Icon ic; const char* label; std::string note; bool on; };
    const bool has_quick = plat::file_exists(state_path(1));
    const bool can_rewind = !fidelity() && cfg.getb("rebobinar", true);
    std::vector<Card> cards = {
        {A_CONT, ui::IC_PLAY, "Continuar", "Volta ao jogo", true},
        {A_SAVE, ui::IC_SAVE, "Salvar", "Guarda este momento (F5)", !fidelity()},
        {A_LOAD, ui::IC_FOLDER, "Carregar", has_quick ? slot_info(1) : std::string("Nada salvo ainda"), has_quick && !fidelity()},
        {A_REWIND, ui::IC_REWIND, "Rebobinar", can_rewind ? "Volta alguns segundos no tempo" : "Desligado", can_rewind},
        {A_OPT, ui::IC_GEAR, "Opções", "Imagem, som, controles...", true},
        in_studio ? Card{A_HOME, ui::IC_RESET, "Reiniciar", "Começa de novo", true}
                  : Card{A_HOME, ui::IC_HOME, "Tela inicial", "Salva e volta ao menu", true},
    };
    const int n = (int)cards.size();
    const int cols = W >= fh * 40 ? 3 : 2, rows = (n + cols - 1) / cols;
    // keyboard / controller moves (skipping cards that are off)
    if (pause_dx || pause_dy) {
        int s = pause_sel;
        for (int tries = 0; tries < n; tries++) {
            int c = s % cols + pause_dx, r = s / cols + pause_dy;
            c = (c + cols) % cols; r = (r + rows) % rows;
            s = std::min(n - 1, r * cols + c);
            if (cards[s].on) break;
        }
        if (s != pause_sel) ui::sfx(ui::SFX_MOVE);
        pause_sel = s; pause_dx = pause_dy = 0;
    }
    if (!cards[pause_sel].on) pause_sel = 0;
    int chosen = -1;
    if (pause_go) { chosen = pause_sel; pause_go = false; }

    const float gap = fh * 0.8f;
    const float cw = std::min(fh * 15.f, (W * 0.9f - gap * (cols - 1)) / cols);
    const float ch = std::min(fh * 5.2f, (H * 0.6f - gap * (rows - 1)) / rows);
    const float gw = cw * cols + gap * (cols - 1), gh = ch * rows + gap * (rows - 1);
    const float title_fs = std::max(16.f, std::floor(std::min(fh * 2.2f, H / 12.f) / 8.f) * 8.f);
    float y = o.y + std::max(fh, (H - gh - title_fs * 2.6f - fh * 2.5f) / 2) + (1 - appear) * fh * 2;
    // ---- title: "PAUSADO" and the game
    {
        const char* t = "PAUSADO";
        const ImVec2 ts = ui::font_pixel->CalcTextSizeA(title_fs, FLT_MAX, 0, t);
        const ImVec2 tp(o.x + (W - ts.x) / 2, y);
        dl->AddText(ui::font_pixel, title_fs, ImVec2(tp.x + title_fs / 8, tp.y + title_fs / 8), IM_COL32(0, 0, 0, 160), t);
        dl->AddText(ui::font_pixel, title_fs, tp, IM_COL32(255, 255, 255, 255), t);
        ui::stripe(dl, o.x + (W - ts.x) / 2, o.x + (W + ts.x) / 2, tp.y + ts.y + fh * 0.3f, 4);
        y += ts.y + fh * 0.9f;
        std::string sub = game_name;
        if (play_seconds >= 60) sub += "   ·   " + play_time_text() + " de jogo";
        if (version_choice() || fidelity()) sub += fidelity() ? "   ·   versão original" : "   ·   qualidade alta";
        const ImVec2 ss = ImGui::CalcTextSize(sub.c_str());
        dl->AddText(ImVec2(o.x + (W - ss.x) / 2, y), IM_COL32(255, 255, 255, 210), sub.c_str());
        y += ss.y + fh * 1.2f;
    }
    const float x0 = o.x + (W - gw) / 2;
    const bool show_focus = !pads.empty() || ImGui::GetIO().MouseDelta.x == 0;   // (keyboard / controller: the chosen one glows)
    for (int i = 0; i < n; i++) {
        const Card& c = cards[i];
        const ImVec2 p(x0 + (i % cols) * (cw + gap), y + (i / cols) * (ch + gap));
        ImGui::SetCursorScreenPos(p);
        ImGui::PushID(i);
        const bool click = ImGui::InvisibleButton("c", ImVec2(cw, ch)) && c.on;
        const bool hov = ImGui::IsItemHovered() && c.on;
        if (hov && (ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0) && pause_sel != i) { pause_sel = i; ui::sfx(ui::SFX_MOVE); }
        const bool down = ImGui::IsItemActive() && c.on;
        ImGui::PopID();
        if (click) chosen = i;
        const bool sel = i == pause_sel;
        const ImU32 ac = ui::accent(i % 5);
        const float r = ui::theme_gb ? fh * 0.3f : fh * 0.7f, lift = sel ? fh * 0.15f : 0.f, dy = down ? fh * 0.12f : -lift;
        const ImU32 face = c.on ? (sel ? P.card_hover : P.card) : (P.card & 0x00FFFFFF) | 0x90000000;
        dl->AddRectFilled(ImVec2(p.x + 2, p.y + fh * 0.3f), ImVec2(p.x + cw + 2, p.y + ch + fh * 0.3f), IM_COL32(0, 0, 0, 90), r);
        dl->AddRectFilled(ImVec2(p.x, p.y + dy), ImVec2(p.x + cw, p.y + ch + dy), face, r);
        dl->AddRectFilled(ImVec2(p.x, p.y + dy), ImVec2(p.x + fh * 0.45f, p.y + ch + dy), c.on ? ac : IM_COL32(120, 120, 130, 160), r, ImDrawFlags_RoundCornersLeft);
        if (sel && c.on) {
            const int blink = show_focus ? (SDL_GetTicks() / 450) % 2 : 1;
            dl->AddRect(ImVec2(p.x - 3, p.y + dy - 3), ImVec2(p.x + cw + 3, p.y + ch + dy + 3), blink ? ac : (ac & 0x00FFFFFF) | 0x99000000, r + 3, 0, 3.f);
        }
        const float is = ui::icon_size(std::min(ch * 0.42f, fh * 2.f));
        const float ix = p.x + fh * 1.1f, cy = p.y + dy + ch / 2;
        ui::draw_icon(dl, ImVec2(ix, cy - is / 2), c.ic, is, c.on ? 0 : IM_COL32(150, 150, 160, 200), c.on ? ac : IM_COL32(110, 110, 120, 200));
        const float tx = ix + is + fh * 0.8f, maxw = p.x + cw - tx - fh * 0.6f;
        float lfs = std::max(8.f, std::round(fh * 1.05f / 8.f) * 8.f);
        while (lfs > fh * 0.7f && ui::font_pixel->CalcTextSizeA(lfs, FLT_MAX, 0, c.label).x > maxw) lfs -= 1;
        dl->PushClipRect(ImVec2(tx, p.y + dy), ImVec2(p.x + cw - fh * 0.4f, p.y + ch + dy), true);
        dl->AddText(ui::font_pixel, lfs, ImVec2(tx, cy - lfs * 0.95f), c.on ? P.card_text : P.card_dim, c.label);
        dl->AddText(ImGui::GetFont(), fh * 0.82f, ImVec2(tx, cy + fh * 0.25f), P.card_dim, c.note.c_str(), nullptr, maxw);
        dl->PopClipRect();
    }
    // ---- the keys, at the bottom
    {
        const char* hint = pads.empty() ? "Setas: escolher     Enter: confirmar     Esc: voltar ao jogo"
                                        : "Direcional: escolher     A: confirmar     B: voltar ao jogo";
        const ImVec2 hs = ImGui::CalcTextSize(hint);
        const float hy = std::min(o.y + H - hs.y - fh * 0.8f, y + gh + fh * 1.6f);
        dl->AddRectFilled(ImVec2(o.x + (W - hs.x) / 2 - fh * 0.8f, hy - fh * 0.3f), ImVec2(o.x + (W + hs.x) / 2 + fh * 0.8f, hy + hs.y + fh * 0.3f), IM_COL32(0, 0, 0, 110), fh);
        dl->AddText(ImVec2(o.x + (W - hs.x) / 2, hy), IM_COL32(255, 255, 255, 200), hint);
#ifndef __EMSCRIPTEN__
        if (!in_studio) {     // closing the game, small, out of the way of the cards
            const char* q = "Sair do jogo";
            const ImVec2 qs = ImGui::CalcTextSize(q);
            ImGui::SetCursorScreenPos(ImVec2(o.x + W - qs.x - fh * 1.6f, o.y + fh * 0.6f));
            if (ImGui::Button(q)) { save_state(0); want_quit = true; }
        }
#endif
    }
    ImGui::End();
    ImGui::PopFont();
    if (chosen < 0) return;
    ui::sfx(ui::SFX_OK);
    switch (cards[chosen].id) {
    case A_CONT: menu_open = false; break;
    case A_SAVE: if (save_state(1)) notify("Jogo salvo. Para voltar a este momento: Carregar (ou F8)."); menu_open = false; break;
    case A_LOAD: if (load_state(1)) notify("Momento salvo carregado."); menu_open = false; break;
    case A_REWIND: menu_quick = false; want_tab = 0; break;      // (the "Jogo" section has the pictures of the last seconds)
    case A_OPT: menu_quick = false; want_tab = menu_tab > 0 ? menu_tab : 1; break;
    case A_HOME:
        if (in_studio) { reset(); menu_open = false; }
        else { save_state(0); start_screen = true; menu_open = false; }
        break;
    }
}
