// Mapping the scenery of a game (used by the Studio when exporting): the game is played by itself, fast,
// with the widescreen memory on and the four explorers walking around the player; every place seen is
// kept. The result (Machine::wide_export format) ships with the exported game as its map ("atlas"): the
// sides of the widescreen picture are complete from the first time the player gets somewhere.
#pragma once
#include "gb.h"
#include "apu.h"
#include "autoplay.h"
#include <functional>
#include <memory>

namespace gb {

struct MapStats {
    int places = 0;          // places kept
    size_t pieces = 0;       // 32x32 pieces of scenery
    int frames = 0;          // frames played
};

// frames: how long to play; progress(frame) returns false to stop early
inline bool map_scenery(const std::vector<u8>& rom, int frames, std::vector<u8>& out, std::string& err,
                        std::function<bool(int)> progress = nullptr, MapStats* st = nullptr, bool sgb = false) {
    auto mp = std::make_unique<Machine>();
    Machine& m = *mp;
    m.sgb_mode = sgb;
    if (!m.load_rom(rom, err)) return false;
    m.widescreen = true; m.wide_memory = true; m.wide_places = true; m.wide_extend = true;
    m.wide_max_scenes = 160; m.wide_max_chunks = 8192;          // a whole game, not a session (up to ~64 MB)
    WideExplorer ex;
    u32 rng = 0x9E3779B9u ^ (u32)rom.size();
    auto rnd = [&]() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; };
    int seg_left = 0, style = 0;
    u8 held = 0;
    int f = 0;
    for (; f < frames; f++) {
        // how to play: mostly long walks (they show the most scenery), sometimes the usual automatic
        // play, sometimes tapping through menus and dialogue
        if (seg_left-- <= 0) {
            const u32 r = rnd() % 10;
            style = r < 6 ? 0 : r < 8 ? 1 : 2;
            static const u8 dirs[4] = {BTN_RIGHT, BTN_LEFT, BTN_UP, BTN_DOWN};
            held = dirs[rnd() & 3];
            if (rnd() % 3 == 0) held |= dirs[rnd() & 3];             // diagonals too
            seg_left = style == 0 ? 40 + (int)(rnd() % 200) : 60 + (int)(rnd() % 120);
        }
        u8 b = 0;
        if (style == 0) b = held | ((f % 53) < 3 ? BTN_A : 0);       // walk (A now and then: doors, dialogue, jumps)
        else if (style == 1) b = autoplay_buttons((u64)f, 11);
        else b = (f & 16) ? 0 : ((f >> 5) & 1 ? BTN_A : BTN_START);  // menus: press and release
        if (f < 90) b = 0;
        m.buttons = b;
        m.run_frame(nullptr);
        m.apu->out.clear();
        if (f & 1) for (auto& d : ex.dirs) d.step(m, 2, nullptr);
        if (progress && f % 60 == 0 && !progress(f)) break;
    }
    out = m.wide_export();
    if (st) {
        st->frames = f;
        st->places = (int)m.wide_scenes.size() + (m.world.size() >= 4 ? 1 : 0);
        st->pieces = m.world.size();
        for (auto& s : m.wide_scenes) st->pieces += s.world.size();
    }
    return true;
}

} // namespace gb
