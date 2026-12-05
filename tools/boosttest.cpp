// "Sem lentidão" and "Raio-X" test, with a tiny game built here (machine code below, public domain):
// each loop waits for VBlank (HALT) and then does about 1.5 frames of work, so on the original
// processor it only manages one loop every 2 frames (slowdown). With the faster processor it must
// manage one per frame. Also: the profiler must find the processor in the work loop most of the time.
// usage: boosttest
#include "../core/gb.h"
#include "../core/apu.h"
#include <cstdio>
#include <cstring>
#include <memory>
using namespace gb;

static std::vector<u8> make_rom() {
    std::vector<u8> r(0x8000, 0);
    r[0x40] = 0xD9;                                  // VBlank: reti (only wakes the HALT)
    r[0x100] = 0x00; r[0x101] = 0xC3; r[0x102] = 0x50; r[0x103] = 0x01;     // nop; jp $0150
    const char* title = "LENTIDAO";
    memcpy(&r[0x134], title, strlen(title));
    r[0x147] = 0x00; r[0x148] = 0x00; r[0x149] = 0x00;
    const u8 code[] = {
        0xF3,                   // 0150 di
        0x31, 0xFE, 0xFF,       //      ld sp, $FFFE
        0x3E, 0x01, 0xE0, 0xFF, //      ld a, 1 ; ldh [IE], a      (VBlank only)
        0xAF, 0xEA, 0x00, 0xC0, //      xor a ; ld [$C000], a      (loops done)
        0xFB,                   //      ei
        0x76,                   // 015D loop: halt
        0x00,                   //      nop
        0x01, 0xA6, 0x0E,       //      ld bc, 3750                ( * 28 cycles = 105000: 1.5 frames)
        0x0B, 0x78, 0xB1, 0x20, 0xFB,  // 0162 work: dec bc ; ld a, b ; or c ; jr nz, work
        0x21, 0x00, 0xC0, 0x34, //      ld hl, $C000 ; inc [hl]
        0x18, 0xF0,             //      jr loop
    };
    memcpy(&r[0x150], code, sizeof code);
    u8 x = 0; for (int i = 0x134; i <= 0x14C; i++) x = (u8)(x - r[i] - 1);
    r[0x14D] = x;
    return r;
}

static int loops(int boost, bool vblank_only, std::vector<u32>* prof = nullptr, u64* lag = nullptr) {
    auto m = std::make_unique<Machine>(); std::string e;
    if (!m->load_rom(make_rom(), e)) { fprintf(stderr, "%s\n", e.c_str()); return -1; }
    m->cpu_boost = boost; m->boost_vblank_only = vblank_only;
    for (int i = 0; i < 30; i++) { m->run_frame(nullptr); m->apu->out.clear(); }
    const u8 c0 = m->wram[0][0];
    const u64 l0 = m->lag_frames;
    m->prof = prof;
    for (int i = 0; i < 120; i++) { m->run_frame(nullptr); m->apu->out.clear(); }
    if (lag) *lag = m->lag_frames - l0;
    return (u8)(m->wram[0][0] - c0);
}

int main() {
    u64 lag1 = 0, lag2 = 0;
    std::vector<u32> prof;
    const int orig = loops(1, false, &prof, &lag1), vb = loops(4, true), full = loops(2, false, nullptr, &lag2);
    // the profiler: share of samples in the work loop ($0162-$0166), waiting and elsewhere
    int in_work = 0, waiting = 0;
    for (u32 s : prof) { if (s == Machine::PROF_WAIT) waiting++; else if ((s & 0xFFFF) >= 0x0162 && (s & 0xFFFF) <= 0x0166) in_work++; }
    printf("voltas_em_120_quadros: original=%d vblank_4x=%d processador_2x=%d\n", orig, vb, full);
    printf("quadros_lentos: original=%llu processador_2x=%llu\n", (unsigned long long)lag1, (unsigned long long)lag2);
    printf("raio_x: amostras=%zu no_laco=%d esperando=%d\n", prof.size(), in_work, waiting);
    const bool ok = orig >= 55 && orig <= 65 && full >= 115 && vb >= orig && lag2 < lag1 && prof.size() > 5000 && in_work > (int)prof.size() * 7 / 10;
    printf("%s\n", ok ? "LENTIDAO OK" : "LENTIDAO FALHOU");
    return ok ? 0 : 1;
}
