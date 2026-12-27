#include "memguard.h"

#include <nilka.h>

namespace memguard {

namespace {

struct Need {
    uint32_t ram, block, psram; // КБ: вільна внутрішня RAM, її найбільший блок, вільна PSRAM
};
// Стек таска (24 КБ) і стан Lua (30-60 КБ) — у PSRAM; полотно (2 кадри) перевіряє display саме
#if NILKA_LITE // без PSRAM стек (12-16 КБ) і стан Lua (16 КБ, з ui — 28) теж у внутрішній
// Команді стек уже виділено. Сервіс живе весь час; завеликому Lua відмовить сама (roomForScript)
constexpr Need NEEDS[] = {{70, 13, 0}, {75, 13, 0}, {45, 8, 0}, {40, 10, 0}};
#else
constexpr Need NEEDS[] = {{20, 8, 300}, {16, 6, 200}, {10, 4, 150}, {8, 4, 100}};
#endif

bool fits(Need n, nilka::sys::Heap& ram, nilka::sys::Heap& psram) {
    if (n.block == NEEDS[int(Kind::App)].block && n.ram == NEEDS[int(Kind::App)].ram && nilka::os::spareStack()) {
        n.ram -= 12; // стек уже є
        n.block = 7;
    }
    ram = nilka::sys::heapInternal();
    psram = nilka::sys::heapPsram();
    return ram.free >= n.ram * 1024 && ram.largest >= n.block * 1024 && (!psram.total || psram.free >= n.psram * 1024);
}

} // namespace

bool ready(Kind kind) {
    nilka::sys::Heap ram, psram;
    return fits(NEEDS[int(kind)], ram, psram);
}

bool enough(Kind kind, const std::string& what) {
    const Need& n = NEEDS[int(kind)];
    nilka::sys::Heap ram, psram;
    if (fits(n, ram, psram))
        return true;
    nilka::http::closeIdle();
    if (fits(n, ram, psram))
        return true;
    nilka::os::log("[mem] %s not started: RAM %u KB free (block %u, need %u / %u), PSRAM %u KB (need %u)\n", what.c_str(),
                   unsigned(ram.free / 1024), unsigned(ram.largest / 1024), unsigned(n.ram), unsigned(n.block),
                   unsigned(psram.free / 1024), unsigned(n.psram));
    return false;
}

} // namespace memguard
