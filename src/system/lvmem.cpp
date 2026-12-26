// Алокатор LVGL (LV_USE_STDLIB_MALLOC = LV_STDLIB_CUSTOM): об'єкти, стилі, тексти — у PSRAM.
// Зі стандартним malloc дрібні виділення (< 4 КБ, CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL) йшли у внутрішню RAM —
// кожне відкрите меню з'їдало кілька КБ, і на TLS/WiFi не лишалось. Буфери екрана — окремо, у DMA-RAM (ui.cpp).
#include <lvgl.h>
#include <nilka.h>

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM

#include "lvmem.h"

#include <atomic>

namespace {

// Код LVGL на відмову не розрахований (assert). Тож дрібне виділення, якому забракло, бере запас, а ui після кадру закриває
// застосунки — вони й з'їли пам'ять — і відкладає запас знову
constexpr size_t RESERVE = NILKA_LITE ? 4 * 1024 : 32 * 1024;
constexpr size_t SMALL = NILKA_LITE ? 3 * 1024 : 16 * 1024; // більше — картинки, шари: там nullptr перевіряють
std::atomic<void*> reserve{nullptr};
std::atomic<bool> low{false};

void* retry(void* p, size_t size) {
    if (size == 0 || size > SMALL)
        return nullptr;
    void* r = reserve.exchange(nullptr);
    if (!r)
        return nullptr;
    nilka::os::reallocLarge(r, 0);
    low = true;
    return nilka::os::reallocLarge(p, size);
}

} // namespace

namespace ui {

bool lvMemoryLow() {
    return low;
}

void lvMemoryReserve() {
    if (!reserve)
        reserve = nilka::os::reallocLarge(nullptr, RESERVE);
    if (reserve)
        low = false;
}

} // namespace ui

extern "C" {

void lv_mem_init(void) {
}

void lv_mem_deinit(void) {
}

lv_mem_pool_t lv_mem_add_pool(void*, size_t) {
    return nullptr;
}

void lv_mem_remove_pool(lv_mem_pool_t) {
}

void* lv_malloc_core(size_t size) {
    void* p = nilka::os::reallocLarge(nullptr, size);
    return p ? p : retry(nullptr, size);
}

void* lv_realloc_core(void* p, size_t new_size) {
    void* r = nilka::os::reallocLarge(p, new_size);
    return r ? r : retry(p, new_size);
}

void lv_free_core(void* p) {
    if (p)
        nilka::os::reallocLarge(p, 0);
}

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p) {
    LV_UNUSED(mon_p);
}

lv_result_t lv_mem_test_core(void) {
    return LV_RESULT_OK;
}

} // extern "C"

#endif
