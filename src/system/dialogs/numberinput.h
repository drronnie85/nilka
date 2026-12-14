#pragma once
// Введення числа: велике значення з одиницями, межі, підказка.
//
//   ui::NumberSpec s; s.value = 15; s.min = 5; s.max = 60; s.hasMin = s.hasMax = true; s.unit = "min";
//   ui::pickNumber(ui::tr("Refresh"), s, [](double v) { ... });
//
// Керування: енкодер / ←→ — ±step (швидке обертання — більші кроки), ↑↓ — ±10 кроків, тап / A — OK.
// Колбек — наступним циклом LVGL після закриття; Back — скасування без колбека (з onChange — теж зберігає).
#include <functional>
#include <string>

#include "system/app.h"

namespace ui {

struct NumberSpec {
    double value = 0;
    double min = 0, max = 0, step = 1;
    bool hasMin = false, hasMax = false;
    std::string unit;
    std::string help;
    std::function<void(double)> onChange; // кожна зміна (перегляд наживо); тоді й Back зберігає (як повзунок)
};

using NumberCallback = std::function<void(double)>;

App* makeNumberInput(std::string title, NumberSpec spec, NumberCallback onDone); // не відкриває
void pickNumber(std::string title, NumberSpec spec, NumberCallback onDone);

} // namespace ui
