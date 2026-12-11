#pragma once
// Стек застосунків. Верхній отримує події; необроблений Back закриває його (корінь не закривається).
// Усе — з LVGL-таску або під ui::Lock.
#include <vector>

#include "app.h"

namespace ui {

class AppManager {
public:
    static void start(App* root); // корінь стеку (лаунчер); не закривається
    static void open(App* app); // відкрити поверх (бере володіння)
    // Закрити (App::close()). anim — як іде застосунок: за жестом (FromLeft -> OUT_RIGHT), інакше вниз
    static void close(App* app, lv_screen_load_anim_t anim = LV_SCR_LOAD_ANIM_OUT_BOTTOM);
    static App* top();
    static void relayout(); // змінились розміри екрана (поворот) — перерозкласти вміст усіх застосунків
    // Замінити весь стек новими застосунками (корінь..верхній), без анімації — напр. після зміни мови
    static void rebuild(std::vector<App*> apps);

    // Подія вводу -> верхній застосунок. true — оброблено (не віддавати в LVGL-фокус).
    static bool dispatch(const nilka::Event& e);
};

} // namespace ui
