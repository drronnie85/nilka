#pragma once
// Опис екрана для застосунків: розмір, форма, безпечна зона, можливості вводу.
// Застосунок малює в App::content() (вже вписаний у safe), або в App::screen() — на весь екран.
#include <lvgl.h>
#include <nilka.h>

namespace ui {

struct Screen {
    int32_t w, h;
    bool round;
    lv_area_t safe; // де контент гарантовано видно (на круглому — вписаний квадрат)
    uint8_t caps; // nilka::Caps

    int32_t safeW() const {
        return lv_area_get_width(&safe);
    }
    int32_t safeH() const {
        return lv_area_get_height(&safe);
    }
    bool has(nilka::Caps c) const {
        return caps & c;
    }
};

const Screen& screen();
void refreshScreen(); // після зміни розмірів (поворот)

} // namespace ui
