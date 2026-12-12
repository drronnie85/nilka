#pragma once
// Іконки-картинки для меню: PNG/BMP/JPEG з файлу, зменшені (з пропорціями) у квадрат size x size, ARGB8888.
// Кеш назавжди (шлях + розмір; невдача теж кешується). Лише з LVGL-таску / під ui::Lock.
#include <lvgl.h>

#include <string>

namespace ui {

const lv_draw_buf_t* iconImage(const std::string& path, int size); // nullptr — не вдалося

} // namespace ui
