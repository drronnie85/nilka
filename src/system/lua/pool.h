#pragma once
// Пул дрібних об'єктів одного стану Lua. Купа ESP на кожне виділення додає 16 байтів (заголовок і «отруєння»), а в Lua майже все —
// шматки до 88 байтів: екран WiFi — ~800 об'єктів, ~14 КБ самих обгорток. Тут дрібне лежить щільно в плитах по SLAB байтів, кожна —
// для одного розміру; порожня плита одразу повертається в купу, а lua_close віддає всі. Один стан — один таск за раз: замків немає.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <new>
#include <vector>

#include <nilka.h>

extern "C" int nilka_in_flash(const void* p); // runtime.cpp

namespace luart {

class Pool {
public:
    size_t keep = 0; // roomForScript
    Pool() = default;
    ~Pool() { // після lua_close плит уже немає; решта — невдале створення стану
        for (auto& v : slabs)
            for (Slab* s : v)
                nilka::os::reallocLarge(s, 0);
    }
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;

    // lua_Alloc: old без p — вид об'єкта, а не розмір
    static void* alloc(void* self, void* p, size_t old, size_t n) {
#if NILKA_LITE && !defined(NILKA_SIM)
        if (p && nilka_in_flash(p)) // код скрипта /rom (tools/opt_flags.py): лежить у прошивці
            return nullptr;
#endif
        return static_cast<Pool*>(self)->realloc(p, p ? old : 0, n);
    }

private:
    static constexpr size_t W = sizeof(void*);
    static constexpr size_t SIZES[] = {4 * W, 5 * W, 6 * W, 7 * W, 8 * W, 10 * W, 14 * W, 22 * W}; // ESP: 16 20 24 28 32 40 56 88
    static constexpr int N = sizeof(SIZES) / sizeof(SIZES[0]);
    static constexpr size_t MAX = SIZES[N - 1];
    static constexpr size_t SLAB = NILKA_LITE ? 496 : 2032; // разом з обгорткою купи — 512 і 2048

    struct Slab {
        Slab *next, *prev; // список плит цього розміру з вільним місцем
        void* free; // звільнені комірки
        uint16_t used, fresh; // зайнято; скільки комірок уже починали
    };
    static_assert(sizeof(Slab) % W == 0, "Slab");

    static int classOf(size_t n) {
        int c = 0;
        while (SIZES[c] < n)
            c++;
        return c;
    }
    static size_t room(int c) {
        return (SLAB - sizeof(Slab)) / SIZES[c];
    }

    void link(int c, Slab* s) {
        s->prev = nullptr;
        s->next = open[c];
        if (open[c])
            open[c]->prev = s;
        open[c] = s;
    }
    void unlink(int c, Slab* s) {
        (s->prev ? s->prev->next : open[c]) = s->next;
        if (s->next)
            s->next->prev = s->prev;
    }

    void* take(int c, bool must) {
        Slab* s = open[c];
        if (!s) {
            if (!must && !nilka::os::roomForScript(SLAB, keep))
                return nullptr;
            s = static_cast<Slab*>(nilka::os::reallocLarge(nullptr, SLAB));
            if (!s)
                return nullptr;
            *s = Slab{};
            try {
                slabs[c].insert(std::upper_bound(slabs[c].begin(), slabs[c].end(), s), s);
            } catch (const std::bad_alloc&) { // крізь C-код Lua винятку не можна
                nilka::os::reallocLarge(s, 0);
                return nullptr;
            }
            link(c, s);
        }
        void* p = s->free;
        if (p)
            memcpy(&s->free, p, sizeof(void*));
        else
            p = reinterpret_cast<uint8_t*>(s + 1) + SIZES[c] * s->fresh++;
        if (++s->used == room(c))
            unlink(c, s);
        return p;
    }

    void give(int c, void* p) {
        auto it = std::upper_bound(slabs[c].begin(), slabs[c].end(), static_cast<Slab*>(p)) - 1;
        Slab* s = *it;
        if (s->used == room(c))
            link(c, s);
        memcpy(p, &s->free, sizeof(void*));
        s->free = p;
        if (--s->used)
            return;
        unlink(c, s);
        slabs[c].erase(it);
        nilka::os::reallocLarge(s, 0);
    }

    void* realloc(void* p, size_t old, size_t n) {
        const int from = p && old <= MAX ? classOf(old) : -1, to = n && n <= MAX ? classOf(n) : -1;
        if (from >= 0 && from == to)
            return p;
        const bool grow = n > old; // зменшення не відмовляє (вимога Lua) — межу roomForScript не питаємо
        if (from < 0 && to < 0) {
            if (!p && !n)
                return nullptr;
            return grow && !nilka::os::roomForScript(n, keep) ? nullptr : nilka::os::reallocLarge(p, n);
        }
        void* r = nullptr;
        if (n) {
            r = to >= 0 ? take(to, !grow) : nilka::os::roomForScript(n, keep) ? nilka::os::reallocLarge(nullptr, n) : nullptr;
            if (!r)
                return nullptr; // Lua збере сміття й спробує ще раз, далі — помилка "not enough memory"
            if (p)
                memcpy(r, p, std::min(old, n));
        }
        if (from >= 0)
            give(from, p);
        else if (p)
            nilka::os::reallocLarge(p, 0);
        return r;
    }

    Slab* open[N] = {};
    std::vector<Slab*> slabs[N]; // за адресою: чия комірка — двійковим пошуком
};

} // namespace luart
