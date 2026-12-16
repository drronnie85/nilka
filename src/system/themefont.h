#pragma once
// Шрифт теми: файл .fnt (tools/mkfont.py) -> lv_font_t. Гліфи, яких немає (значки, рідкісні знаки), — з fallback.
// Висота рядка й базова лінія — не менші за fallback: розкладка екранів від теми не залежить.
#include <string>

#include <lvgl.h>

namespace ui {
namespace theme {

// nullptr — немає файлу або він зіпсований (файл — із пакета, тож усі межі перевіряються). Раз завантажений шрифт
// живе до перезапуску: на нього можуть посилатись екрани, що ще доживають анімацію; той самий файл удруге не вантажиться.
const lv_font_t* loadFont(const std::string& path, const lv_font_t* fallback);

} // namespace theme
} // namespace ui
