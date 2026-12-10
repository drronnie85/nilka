#include "screen.h"

namespace ui {

namespace {

Screen make() {
    Screen s = {};
    s.w = nilka::display.width();
    s.h = nilka::display.height();
    s.round = nilka::display.isRound();
    s.caps = nilka::input.caps();
    if (s.round) {
        // Квадрат, вписаний у коло: сторона = d / sqrt(2)
        const int32_t d = LV_MIN(s.w, s.h);
        const int32_t side = (d * 707 / 1000) & ~1;
        s.safe.x1 = (s.w - side) / 2;
        s.safe.y1 = (s.h - side) / 2;
        s.safe.x2 = s.safe.x1 + side - 1;
        s.safe.y2 = s.safe.y1 + side - 1;
    } else {
        s.safe.x1 = 0;
        s.safe.y1 = 0;
        s.safe.x2 = s.w - 1;
        s.safe.y2 = s.h - 1;
    }
    return s;
}

} // namespace

Screen& cached() {
    static Screen s = make();
    return s;
}

const Screen& screen() {
    return cached();
}

void refreshScreen() {
    cached() = make();
}

} // namespace ui
