#pragma once
// Вибір кольору: зразок з #RRGGBB, три смуги — відтінок (веселка), насиченість, яскравість — і «OK».
//
//   ui::pickColor(ui::tr("Color"), 0x203040, [](uint32_t rgb) { ... });
//
// Керування: тап / тягнути смугу; енкодер змінює вибрану смугу (вибрати — тапнути її); кнопки: ↑↓ — смуга / OK,
// ←→ — значення, A — OK. Колбек (0xRRGGBB) — наступним циклом LVGL після закриття; Back — скасування без колбека.
#include <cstdint>
#include <functional>
#include <string>

#include "system/app.h"

namespace ui {

using ColorCallback = std::function<void(uint32_t rgb)>;

App* makeColorPicker(std::string title, uint32_t rgb, ColorCallback onPick); // не відкриває
void pickColor(std::string title, uint32_t rgb, ColorCallback onPick);

} // namespace ui
