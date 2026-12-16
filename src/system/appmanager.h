#pragma once
// Стек застосунків. Верхній отримує події; необроблений Back закриває його (корінь не закривається).
// Усе — з LVGL-таску або під ui::Lock.
#include <functional>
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
    static bool ownsScreen(const App* app); // займає весь екран сам (гра, відео, клавіатура) — без шпалер / статусбару
    static void relayout(); // змінились розміри екрана (поворот) — перерозкласти вміст усіх застосунків
    // Замінити весь стек новими застосунками (корінь..верхній), без анімації — напр. після зміни мови
    // hold — непомітно: на екрані лишається старий (ввід стоїть), поки новий стек добудовується (відкриття й закриття — без
    // показу й анімацій), а release() показує верхній. Ніхто не покликав за HOLD_MS — покаже сам
    static void rebuild(std::vector<App*> apps, bool hold = false);
    static bool holding(); // з будь-якого таску
    static void release();

    // Подія вводу -> верхній застосунок. true — оброблено (не віддавати в LVGL-фокус).
    // Необроблені: Back — закрити верхній, Home — усе до кореня, Settings — налаштування.
    static bool dispatch(const nilka::Event& e);

    // Закрити все до кореня (проміжні — мовчки, верхній — з анімацією)
    static void home(lv_screen_load_anim_t anim = LV_SCR_LOAD_ANIM_OUT_TOP);
    // Хто відкриває налаштування (Action::Settings); відкриваються поверх поточного, Back — назад.
    // Уже відкриті (корінь позначено markSettings) — закриваються застосунки над ними.
    static void setSettings(std::function<void()> launcher);
    static void markSettings(App* app);
    static void openSettings();
};

} // namespace ui
