#pragma once
// Незмінний рядок зі спільним вмістом: копія — ще один вказівник, а не ще одна копія тексту. Пункт меню тримають скрипт,
// MenuApp і сам віджет: зі std::string це три копії й 72 байти самих лише об'єктів, тут — 12 і один текст.
// Лічильник атомарний: скрипт звільняє свої пункти не під ui::Lock.
#include <stdint.h>
#include <string.h>

#include <atomic>
#include <new>
#include <string>
#include <utility>

namespace ui {

class RcStr {
public:
    RcStr() = default;
    explicit RcStr(const char* s) : RcStr(s, s ? strlen(s) : 0) {
    }
    explicit RcStr(const std::string& s) : RcStr(s.data(), s.size()) {
    }
    RcStr(const char* s, size_t n) {
        if (!n)
            return; // порожній — без пам'яті
        p = new (::operator new(sizeof(Head) + n + 1)) Head{};
        memcpy(chars(), s, n);
        chars()[n] = 0;
    }
    RcStr(const RcStr& o) : p(o.p) {
        if (p)
            p->refs.fetch_add(1, std::memory_order_relaxed);
    }
    RcStr(RcStr&& o) noexcept : p(std::exchange(o.p, nullptr)) {
    }
    RcStr& operator=(RcStr o) noexcept {
        std::swap(p, o.p);
        return *this;
    }
    ~RcStr() {
        if (p && p->refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
            ::operator delete(p);
    }

    const char* c_str() const {
        return p ? chars() : "";
    }
    bool empty() const {
        return !p;
    }
    bool operator==(const RcStr& o) const {
        return p == o.p || strcmp(c_str(), o.c_str()) == 0;
    }
    bool operator==(const char* s) const {
        return strcmp(c_str(), s) == 0;
    }

private:
    struct Head {
        std::atomic<uint32_t> refs{1};
    };
    char* chars() const {
        return reinterpret_cast<char*>(p + 1);
    }
    Head* p = nullptr;
};

} // namespace ui
