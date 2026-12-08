#pragma once
// LVGL-порт nilka: дисплей, тач, окремий task для lv_timer_handler і м'ютекс.
// Будь-яка робота з lv_* поза LVGL-таском — тільки під ui::Lock.
#include <lvgl.h>
#include <nilka.h>

namespace ui {

void begin();

bool lock(uint32_t timeoutMs = UINT32_MAX);
void unlock();

class Lock {
public:
    Lock() { lock(); }
    ~Lock() { unlock(); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

lv_display_t* display();
lv_indev_t* touchIndev();
lv_indev_t* encoderIndev(); // ENCODER-indev для lv_group (Rotate / кнопки Лілки)

// Обробник подій вводу. Викликається з LVGL-таску під Lock — можна одразу lv_*.
// (Пізніше це робитиме AppManager, роздаючи події активному застосунку.)
using EventHandler = void (*)(const nilka::Event&);
void setEventHandler(EventHandler h);

} // namespace ui
