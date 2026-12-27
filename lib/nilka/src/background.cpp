#include "os.h"

#include <mutex>
#include <vector>

#include "config.h"
#include "oom.h"

namespace nilka {
namespace os {

namespace {

uint32_t step(const char* name, uint32_t (*fn)()) {
    uint32_t next = 1000; // виняток посеред кроку (забракло пам'яті) — спробувати знову
    survive(name, [&] { next = fn(); });
    return next;
}

#if NILKA_LITE
constexpr uint32_t STACK = 6656; // найбільше просять ключі SSH і звіт про падіння

struct Service {
    const char* name;
    uint32_t (*fn)();
    uint32_t at;
};
std::vector<Service> list;
RecursiveMutex mtx;

void house(void*) {
    for (;;) {
        uint32_t wait = 100; // не довше: нову службу помітити вчасно
        for (size_t i = 0;; i++) {
            Service s;
            {
                std::lock_guard<RecursiveMutex> g(mtx);
                if (i >= list.size())
                    break;
                s = list[i];
            }
            const int32_t left = int32_t(s.at - millis());
            if (left > 0) {
                wait = uint32_t(left) < wait ? uint32_t(left) : wait;
                continue;
            }
            const uint32_t next = step(s.name, s.fn);
            std::lock_guard<RecursiveMutex> g(mtx);
            if (next) {
                list[i].at = millis() + next;
                wait = next < wait ? next : wait;
            } else {
                list.erase(list.begin() + long(i--)); // нові лише дописуються в кінець — i ще вказує на неї
            }
        }
        sleepMs(wait ? wait : 1);
    }
}
#else
struct Own {
    const char* name;
    uint32_t (*fn)();
};

void ownTask(void* p) {
    const Own s = *static_cast<Own*>(p);
    delete static_cast<Own*>(p);
    while (const uint32_t next = step(s.name, s.fn))
        sleepMs(next);
}
#endif

} // namespace

bool background(const char* name, uint32_t (*fn)(), uint32_t stackBytes, bool psramStack) {
#if NILKA_LITE
    (void)stackBytes;
    (void)psramStack;
    std::lock_guard<RecursiveMutex> g(mtx);
    static bool started = false;
    list.push_back({name, fn, millis()});
    if (!started)
        started = startTask("house", house, nullptr, STACK, 1, -1);
    return started;
#else
    auto* own = new Own{name, fn};
    if (startTask(name, ownTask, own, stackBytes, 1, -1, psramStack))
        return true;
    delete own;
    return false;
#endif
}

} // namespace os
} // namespace nilka
