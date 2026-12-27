#pragma once
// Брак пам'яті — відмова однієї дії, а не перезапуск. new кидає std::bad_alloc; без обробника ESP-IDF кличе abort().
#include <new>
#include <system_error>

namespace nilka {
namespace os {

void guardMemory(); // один раз на старті: запас, з якого береться сам виняток (аварійного пулу в ядрі немає)
void outOfMemory(const char* what); // журнал; запас — знову

// Чи можна скриптові взяти ще n байтів: останнє (PSRAM 256 КБ, без неї — 8 КБ RAM) лишається системі. Інакше один скрипт
// забирав усе, і екрану не було на чому навіть намалювати відмову
// keep — лишити ще стільки (сервіс без PSRAM: консоль і екрани мають відкритись поруч)
bool roomForScript(size_t n, size_t keep = 0);

// Виконати fn. false — забракло пам'яті: усе, що fn устигла виділити, вже звільнено деструкторами. Інші винятки не ловимо —
// це помилки коду, їм місце у crash.log. Між fn і місцем браку не має бути функцій C (у них немає таблиць розкрутки):
// виклики назад із LVGL і Lua ловить nilka_guard_* (src/system/guard.cpp).
template <class Fn>
bool survive(const char* what, Fn&& fn) {
    try {
        fn();
        return true;
    } catch (const std::bad_alloc&) {
    } catch (const std::system_error&) { // std::mutex: на м'ютекс FreeRTOS не вистачило
    }
    outOfMemory(what);
    return false;
}

} // namespace os
} // namespace nilka
