// Speed of a converted game's native code (developer tool, used to measure the code generator):
//   bench FRAMES  ->  frames per second of the native code and of the interpreter, same automatic input
#include "../core/gb.h"
#include "../core/autoplay.h"
#include "../core/apu.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
gb::NativeResolver* nb_game_resolver();
const unsigned char* nb_game_rom(unsigned* size);
bool nb_game_sgb();
int main(int argc, char** argv) {
    using namespace gb;
    const int frames = argc > 1 ? atoi(argv[1]) : 3000;
    unsigned sz = 0;
    const unsigned char* data = nb_game_rom(&sz);
    std::vector<u8> rom(data, data + sz);
    double fps[2];
    u64 halted[2] = {0, 0};
    const int kinds = argc > 2 && argv[2][0] == 'n' ? 1 : 2;     // "bench N nativo": only the native code (profiling)
    fps[1] = 1;
    for (int k = 0; k < kinds; k++) {
        auto m = std::make_unique<Machine>(); std::string err;
        m->sgb_mode = nb_game_sgb();
        m->load_rom(rom, err);
        auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < frames; f++) {
            m->buttons = autoplay_buttons((u64)f);
            m->run_frame(k == 0 ? nb_game_resolver() : nullptr);
            m->apu->out.clear();
            halted[k] += m->frame_waited;
        }
        fps[k] = frames / std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }
    printf("nativo: %.0f quadros/s   interpretador: %.0f quadros/s   (%.1fx)\n", fps[0], fps[1], fps[0] / fps[1]);
    return 0;
}
