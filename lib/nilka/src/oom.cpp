#include "oom.h"

#include <stdint.h>
#include <stdlib.h>

#include <atomic>

#include "config.h"
#ifndef NILKA_SIM
#include <esp_heap_caps.h>
#endif
#include "os.h"

namespace nilka {
namespace os {

namespace {

constexpr size_t RESERVE = NILKA_LITE ? 2 * 1024 : 8 * 1024;
std::atomic<void*> reserve{nullptr};

void rearm() {
    if (reserve)
        return;
    void* p = malloc(RESERVE);
    void* none = nullptr;
    if (p && !reserve.compare_exchange_strong(none, p))
        free(p);
}

// Запас іде не на саме виділення, а на виняток і прибирання: без місця на об'єкт винятку — terminate
void onNewFailed() {
    free(reserve.exchange(nullptr));
    throw std::bad_alloc();
}

} // namespace

void guardMemory() {
    rearm();
    std::set_new_handler(onNewFailed);
}

bool roomForScript(size_t n, size_t keep) {
#ifdef NILKA_SIM
    (void)n;
    (void)keep;
    return true;
#else
    // Точне число коштує обходу куп, тож питаємо раз на 16 КБ виділеного. Гонка тасків нешкідлива: похибка — ті самі 16 КБ
    static size_t freeWas = 0, taken = SIZE_MAX;
    static const uint32_t caps = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) ? MALLOC_CAP_SPIRAM : MALLOC_CAP_INTERNAL;
    const size_t floor = keep + (caps == MALLOC_CAP_SPIRAM ? 256 * 1024 : 8 * 1024);
    if (taken > (caps == MALLOC_CAP_SPIRAM ? 16 * 1024 : 2 * 1024) || freeWas < floor + taken + n) {
        freeWas = heap_caps_get_free_size(caps);
        taken = 0;
    }
    taken += n;
    return freeWas >= floor + taken;
#endif
}

void outOfMemory(const char* what) {
    log("[mem] %s: out of memory, gave up\n", what);
    rearm();
}

} // namespace os
} // namespace nilka
