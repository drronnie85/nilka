#pragma once
// LVGL-порт nilka: дисплей, тач, окремий task для lv_timer_handler і м'ютекс.
// Будь-яка робота з lv_* поза LVGL-таском — тільки під ui::Lock.
#include <lvgl.h>
#include <nilka.h>

#include <functional>

namespace ui {

void begin();

bool lock(uint32_t timeoutMs = UINT32_MAX);
void unlock();

class Lock {
public:
    Lock() {
        lock();
    }
    ~Lock() {
        unlock();
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

lv_display_t* display();
lv_indev_t* touchIndev();
lv_indev_t* encoderIndev(); // ENCODER-indev для lv_group (Rotate / кнопки Лілки)

// Виконати fn у LVGL-таску наступним циклом. Для дій, що видаляють поточний екран
// (відкрити/закрити застосунок) з колбеків його ж віджетів. Викликати з LVGL-таску або під Lock.
void post(std::function<void()> fn);

} // namespace ui
