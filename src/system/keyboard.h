#pragma once
// Розкладки екранної (dialogs/textinput) і фізичної (nilka/kbd.h) клавіатури. Розкладка — один Lua-файл лише з даними (system/luadata.h), id — ім'я файла:
//   return {
//     name = "Українська", short = "укр",                  -- назва в налаштуваннях; підпис на кнопці перемикання (до 4 літер)
//     rows = {"йцукенгшщзхї", "фівапролджєґ", "ячсмитьбю'.-"}, -- сітка прямокутного екрана: 1..4 ряди до 14 символів
//     ring = "абвгґ...'",                                  -- кільце круглого (до 48 символів); немає — rows підряд
//     upper = {["ß"] = "ẞ"},                               -- великі літери, яких система не виведе сама
//     keys = {"'1234567890-=", "йцукенгшщзхїґ", "фівапролджє", "ячсмитьбю."},  -- фізична: ` 1..0 - = | Q..] \\ | A..' | Z../
//     shift = {"₴!\"№;%:?*()_+", "", "", ",,,"},            -- те саме з Shift; немає або порожній ряд — великі літери / US
//   }                                                    -- немає keys — rows, а чого бракує — US
// Ряд цифр, розділові знаки й службові кнопки — спільні для всіх. Де шукаються (перша з тим самим ім'ям перемагає):
// ~/.local/share/keyboards, /usr/share/keyboards (пакети: keyboards/ архіву), /rom/share/keyboards (en, uk).
// Увімкнено все, чого користувач не вимкнув (особисте "keyboard"/"off") — щойно встановлена працює одразу.
#include <nilka.h>

#include <string>
#include <vector>

namespace ui {
namespace keyboard {

using Chars = std::vector<std::string>; // по символу UTF-8

// Написи клавіш за кодом HID, одним рядком: окремий std::string на клавішу — це 5 КБ на розкладку
class KeyChars {
public:
    KeyChars() = default;
    explicit KeyChars(const std::vector<std::string>& v);
    size_t size() const {
        return at.empty() ? 0 : at.size() - 1;
    }
    std::string operator[](size_t code) const {
        return all.substr(at[code], at[code + 1] - at[code]);
    }

private:
    std::string all;
    std::vector<uint16_t> at;
};

struct Layout {
    std::string id, name, shortName;
    std::vector<Chars> rows[2]; // [0] малі, [1] великі
    Chars ring[2];
    KeyChars phys[2]; // фізична: індекс — код HID (kbd::Code), [1] — з Shift
};

struct Info {
    std::string id, name, shortName;
    bool enabled;
};

std::vector<Info> list(); // усі знайдені; вбудовані — першими
bool setEnabled(const std::string& id, bool on); // false — немає такої або вона остання ввімкнена
std::vector<Layout> active(); // увімкнені; щонайменше одна
bool find(const std::string& id, Layout& out); // будь-яка знайдена, і вимкнена (BLE-клавіатура друкує нею)
std::string last(); // остання вживана (особисте "keyboard"/"last"), типово "en"
void setLast(const std::string& id);
Chars split(const std::string& s); // рядок на символи

// Фізична клавіатура. Поточна розкладка — last(); перемикають Win+Space і Alt+Shift. Усе — у таску LVGL.
bool onKey(const nilka::Event& e); // Caps Lock і перемикання розкладки; true — подію оброблено
std::string text(const nilka::Event& e); // літера за поточною розкладкою; "" — не літера або з Ctrl / Win
void setCurrent(const std::string& id); // лише наживо, без запису (паролі — з en)
std::string current();
void reload(); // інший користувач, змінили перелік

} // namespace keyboard
} // namespace ui
