#pragma once
// Розбір HID report map клавіатури: де у звіті модифікатори й натиснуті клавіші. Без заліза — перевіряється на ПК.
// Розуміє обидва звичайні вигляди: масив кодів (6 клавіш) і біт на клавішу (NKRO), кілька звітів з різними id.
#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace nilka {
namespace hid {

class Keyboard {
public:
    bool parse(const uint8_t* map, size_t n); // false — клавіатури в описі немає або він зіпсований
    bool has(uint8_t reportId) const; // у цьому звіті є клавіші
    // Звіт (без байта id) -> повний стан клавіатури за всіма звітами: модифікатори й коди клавіш. Повертає кількість кодів
    static constexpr size_t MAX_KEYS = 16;
    size_t decode(uint8_t reportId, const uint8_t* data, size_t len, uint8_t* mods, uint8_t keys[MAX_KEYS]);

private:
    struct Field {
        uint8_t id;
        bool variable; // біт на клавішу; інакше — масив кодів
        uint32_t bit; // зсув у звіті
        uint16_t size, count;
        uint16_t first; // код першої клавіші
        int32_t logicalMin;
    };
    struct State {
        uint8_t id, mods;
        std::vector<uint8_t> keys;
    };
    std::vector<Field> fields;
    std::vector<State> states;
};

} // namespace hid
} // namespace nilka
