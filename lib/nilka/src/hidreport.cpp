#include "hidreport.h"

#include <algorithm>

namespace nilka {
namespace hid {

namespace {
constexpr uint32_t KEYBOARD_PAGE = 0x07;

uint32_t bits(const uint8_t* d, size_t len, uint32_t at, unsigned n) {
    uint32_t v = 0;
    for (unsigned i = 0; i < n && i < 32; i++) {
        const uint32_t b = at + i;
        if (b / 8 < len && (d[b / 8] >> (b % 8) & 1))
            v |= 1u << i;
    }
    return v;
}
} // namespace

bool Keyboard::parse(const uint8_t* m, size_t n) {
    fields.clear();
    states.clear();
    struct Global {
        uint32_t page = 0, size = 0, count = 0;
        int32_t logicalMin = 0;
        uint8_t id = 0;
    } g;
    std::vector<Global> stack;
    std::vector<uint32_t> usages;
    std::vector<uint32_t> at(256); // довжина кожного звіту, біт
    uint32_t usageMin = 0;
    bool range = false;
    for (size_t i = 0; i < n;) {
        const uint8_t head = m[i++];
        if (head == 0xFE) { // довгий елемент — пропустити
            if (i >= n)
                break;
            i += size_t(m[i]) + 2;
            continue;
        }
        const size_t len = (head & 3) == 3 ? 4 : head & 3;
        if (i + len > n)
            return false;
        uint32_t v = 0;
        for (size_t k = 0; k < len; k++)
            v |= uint32_t(m[i + k]) << (8 * k);
        i += len;
        const int32_t sv = len == 1 ? int8_t(v) : len == 2 ? int16_t(v) : int32_t(v);
        switch (head & 0xFC) {
            case 0x04: g.page = v; break;
            case 0x14: g.logicalMin = sv; break;
            case 0x74: g.size = v; break;
            case 0x94: g.count = v; break;
            case 0x84: g.id = uint8_t(v); break;
            case 0xA4: stack.push_back(g); break;
            case 0xB4:
                if (!stack.empty()) {
                    g = stack.back();
                    stack.pop_back();
                }
                break;
            case 0x08: usages.push_back(v); break;
            case 0x18:
                usageMin = v;
                range = true;
                break;
            case 0x80: { // Input
                if (g.size > 32 || g.count > 1024 || fields.size() > 64)
                    return false;
                // Сторінка може бути і в самому usage (4 байти)
                const uint32_t first = range ? usageMin : usages.empty() ? 0 : usages[0];
                const uint32_t page = first > 0xFFFF ? first >> 16 : g.page;
                if (page == KEYBOARD_PAGE && !(v & 1) && g.size) { // не константа
                    if ((v & 2) && !range) { // перелічені клавіші — кожна своїм полем
                        for (uint32_t k = 0; k < g.count && k < usages.size(); k++)
                            fields.push_back({g.id, true, at[g.id] + k * g.size, uint16_t(g.size), 1, uint16_t(usages[k]), 0});
                    } else {
                        fields.push_back({g.id, (v & 2) != 0, at[g.id], uint16_t(g.size), uint16_t(g.count),
                                          uint16_t(first), g.logicalMin});
                    }
                }
                at[g.id] += g.size * g.count;
                usages.clear();
                range = false;
                break;
            }
            case 0x90: // Output
            case 0xB0: // Feature
            case 0xA0: // Collection
            case 0xC0: // End collection
                usages.clear();
                range = false;
                break;
            default: break;
        }
    }
    return !fields.empty();
}

bool Keyboard::has(uint8_t id) const {
    return std::any_of(fields.begin(), fields.end(), [&](const Field& f) { return f.id == id; });
}

size_t Keyboard::decode(uint8_t id, const uint8_t* data, size_t len, uint8_t* mods, uint8_t out[MAX_KEYS]) {
    State now{id, 0, {}};
    bool overflow = false;
    const auto add = [&](uint32_t code) {
        if (code >= 0xE0 && code <= 0xE7)
            now.mods |= uint8_t(1u << (code - 0xE0));
        else if (code == 1)
            overflow = true; // натиснуто забагато — звіт не дійсний
        else if (code > 3 && code < 0xE0)
            now.keys.push_back(uint8_t(code));
    };
    for (const Field& f : fields) {
        if (f.id != id)
            continue;
        for (uint32_t k = 0; k < f.count; k++) {
            const uint32_t v = bits(data, len, f.bit + k * f.size, f.size);
            if (f.variable) {
                if (v)
                    add(f.first + k);
            } else if (v) {
                add(uint32_t(int32_t(v) - f.logicalMin) + f.first);
            }
        }
    }
    const auto old = std::find_if(states.begin(), states.end(), [&](const State& s) { return s.id == id; });
    if (old == states.end())
        states.push_back(now);
    else if (!overflow)
        *old = now;
    *mods = 0;
    size_t n = 0;
    for (const State& s : states) {
        *mods |= s.mods;
        for (uint8_t c : s.keys)
            if (n < MAX_KEYS && std::find(out, out + n, c) == out + n)
                out[n++] = c;
    }
    return n;
}

} // namespace hid
} // namespace nilka
