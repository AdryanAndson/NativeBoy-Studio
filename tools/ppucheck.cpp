// The fast picture path (no widescreen, no HD pack) must draw exactly what the complete one draws:
// two machines run the same ROM with the same automatic input, one forced onto the complete path
// (track_pixels), and every pixel of every frame is compared.
//   ppucheck FRAMES rom...   -> "PPU OK" or the first difference
#include "../core/gb.h"
#include "../core/apu.h"
#include "../core/autoplay.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
using namespace gb;
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const int frames = atoi(argv[1]);
    bool all_ok = true;
    long total = 0;
    for (int r = 2; r < argc; r++) {
        std::ifstream f(argv[r], std::ios::binary);
        std::vector<u8> rom((std::istreambuf_iterator<char>(f)), {});
        for (int sgb = 0; sgb < 2; sgb++) {
            auto a = std::make_unique<Machine>(), b = std::make_unique<Machine>();
            std::string e;
            a->sgb_mode = b->sgb_mode = sgb;
            if (!a->load_rom(rom, e) || !b->load_rom(rom, e)) { printf("%s: %s\n", argv[r], e.c_str()); return 1; }
            if (sgb && !a->sgb) continue;                       // (only games with Super Game Boy features)
            a->track_pixels = true;                             // the complete path
            int bad_frame = -1;
            for (int fr = 0; fr < frames && bad_frame < 0; fr++) {
                const u8 btn = autoplay_buttons((u64)fr);
                a->buttons = b->buttons = btn;
                a->run_frame(nullptr); b->run_frame(nullptr);
                a->apu->out.clear(); b->apu->out.clear();
                if (memcmp(a->fb, b->fb, sizeof a->fb)) bad_frame = fr;
                total++;
            }
            if (bad_frame >= 0) {
                int px = 0; while (a->fb[px] == b->fb[px]) px++;
                printf("DIFERENTE: %s%s quadro %d pixel (%d,%d)\n", argv[r], sgb ? " (SGB)" : "", bad_frame, px % 160, px / 160);
                all_ok = false;
            }
        }
    }
    printf("%s (%ld quadros comparados)\n", all_ok ? "PPU OK" : "PPU FALHOU", total);
    return all_ok ? 0 : 1;
}
