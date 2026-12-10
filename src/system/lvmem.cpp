// Алокатор LVGL (LV_USE_STDLIB_MALLOC = LV_STDLIB_CUSTOM): об'єкти, стилі, тексти — у PSRAM.
// Зі стандартним malloc дрібні виділення (< 4 КБ, CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL) йшли у внутрішню RAM —
// кожне відкрите меню з'їдало кілька КБ, і на TLS/WiFi не лишалось. Буфери екрана — окремо, у DMA-RAM (ui.cpp).
#include <lvgl.h>
#include <nilka.h>

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM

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
    return nilka::os::reallocLarge(nullptr, size);
}

void* lv_realloc_core(void* p, size_t new_size) {
    return nilka::os::reallocLarge(p, new_size);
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
