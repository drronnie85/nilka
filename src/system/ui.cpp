#include "ui.h"

#include <nilka.h>

#include "appmanager.h"

using nilka::os::RecursiveMutex;

namespace ui {

namespace {

constexpr int BUF_LINES = 40;
constexpr size_t BUF_BYTES = NILKA_DISPLAY_WIDTH * BUF_LINES * 2;

RecursiveMutex* mtx = nullptr;
lv_display_t* disp = nullptr;
lv_indev_t* touchDev = nullptr;
lv_indev_t* encDev = nullptr;
int32_t encDiff = 0; // накопичене для LVGL encoder-indev
bool encEnter = false; // A на Лілці = ENTER
bool firstFrame = true;

uint32_t tickCb() {
    return nilka::os::millis();
}

void logCb(lv_log_level_t, const char* msg) {
    nilka::os::log("%s", msg);
}

void flushDone(void* ctx) {
    lv_display_flush_ready(static_cast<lv_display_t*>(ctx));
}

void flushCb(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    lv_draw_sw_rgb565_swap(px, lv_area_get_size(a));
    nilka::display.drawBitmap(a->x1, a->y1, a->x2, a->y2, px);
    if (firstFrame && lv_display_flush_is_last(d)) {
        firstFrame = false;
        nilka::backlight.set(100); // вмикаємо підсвітку після першого кадру — без «сміття» на старті
    }
}

void touchReadCb(lv_indev_t*, lv_indev_data_t* data) {
    int16_t x, y;
    if (nilka::input.touchState(x, y)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

void encReadCb(lv_indev_t*, lv_indev_data_t* data) {
    data->enc_diff = int16_t(encDiff);
    encDiff = 0;
    data->state = encEnter ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// Події вводу -> верхній застосунок; необроблене -> LVGL encoder-indev (фокус). Під Lock.
void dispatchInput() {
    nilka::Event e;
    while (nilka::input.poll(e)) {
        if (e.type == nilka::EventType::KeyUp && e.key == nilka::Key::A)
            encEnter = false;
        if (AppManager::dispatch(e))
            continue;
        switch (e.type) {
            case nilka::EventType::Rotate:
                encDiff += e.delta;
                break;
            case nilka::EventType::KeyDown:
            case nilka::EventType::KeyRepeat:
                if (e.action == nilka::Action::Next)
                    encDiff++;
                else if (e.action == nilka::Action::Prev)
                    encDiff--;
                else if (e.key == nilka::Key::A)
                    encEnter = true;
                break;
            default:
                break;
        }
    }
}

void lvglTask(void*) {
    for (;;) {
        uint32_t wait;
        {
            Lock l;
            dispatchInput();
            wait = lv_timer_handler();
        }
        if (wait < 2)
            wait = 2;
        if (wait > 10)
            wait = 10; // не рідше за опитування вводу
        nilka::os::sleepMs(wait);
    }
}

} // namespace

void begin() {
    mtx = new RecursiveMutex();

    lv_init();
    lv_tick_set_cb(tickCb);
    lv_log_register_print_cb(logCb);

    disp = lv_display_create(NILKA_DISPLAY_WIDTH, NILKA_DISPLAY_HEIGHT);
    void* buf1 = nilka::os::allocDma(BUF_BYTES);
    void* buf2 = nilka::os::allocDma(BUF_BYTES);
    lv_display_set_buffers(disp, buf1, buf2, BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flushCb);
    lv_display_set_theme(disp, lv_theme_default_init(disp, lv_color_hex(0x2E9BFF), lv_color_hex(0xFF9F2E), true, LV_FONT_DEFAULT));
    nilka::display.setFlushDoneCallback(flushDone, disp);

    touchDev = lv_indev_create();
    lv_indev_set_type(touchDev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touchDev, touchReadCb);

    // Фокус-навігація LVGL (lv_group) — однакова для крутилки і кнопок.
    // Група не призначена: застосунок/AppManager вирішує сам (lv_indev_set_group(ui::encoderIndev(), g)).
    encDev = lv_indev_create();
    lv_indev_set_type(encDev, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(encDev, encReadCb);

    nilka::os::startTask("lvgl", lvglTask, nullptr, 8192, 2, 1);
}

bool lock(uint32_t timeoutMs) {
    return mtx->lock(timeoutMs);
}

void unlock() {
    mtx->unlock();
}

lv_display_t* display() {
    return disp;
}
lv_indev_t* touchIndev() {
    return touchDev;
}
lv_indev_t* encoderIndev() {
    return encDev;
}

void post(std::function<void()> fn) {
    auto* p = new std::function<void()>(std::move(fn));
    lv_async_call(
        [](void* d) {
            auto* f = static_cast<std::function<void()>*>(d);
            (*f)();
            delete f;
        },
        p
    );
}

} // namespace ui
