#include "ui.h"

#include <nilka.h>

#include <string.h>

#include <atomic>

#include "appmanager.h"
#include "notify.h"
#include "statusbar.h"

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
void* bufs[2] = {nullptr, nullptr};

// Пряма відправка кадру (pushFrame) ділить із LVGL буфери і колбек завершення DMA
std::atomic<bool> lvglFlushing{false}; // LVGL віддав буфер у DMA і ще не отримав flush_ready
std::atomic<bool> direct{false};
std::atomic<int> pending{0}; // передач pushFrame у польоті

uint32_t tickCb() {
    return nilka::os::millis();
}

void logCb(lv_log_level_t, const char* msg) {
    nilka::os::log("%s", msg);
}

void flushDone(void* ctx) {
    if (direct) {
        pending--;
        return;
    }
    lvglFlushing = false;
    lv_display_flush_ready(static_cast<lv_display_t*>(ctx));
}

void flushCb(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    lv_draw_sw_rgb565_swap(px, lv_area_get_size(a));
    while (direct) // pushFrame передає кадр — чекаємо (рідко: лише якщо LVGL щось перемалював під час гри)
        nilka::os::sleepMs(1);
    lvglFlushing = true;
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

// Чекати, поки у польоті лишиться не більше n передач; false — тайм-аут (передача зірвалась)
bool waitPending(int n) {
    const uint32_t t0 = nilka::os::millis();
    while (pending > n) {
        if (nilka::os::millis() - t0 > 500)
            return false;
        nilka::os::sleepMs(1);
    }
    return true;
}

// Прямокутник a (у межах екрана) шматками через буфери LVGL (внутрішня DMA-RAM; LVGL зараз стоїть): у буфер
// вміщається BUF_LINES повних рядків — вужчих більше. Копія шматка перекривається з передачею попереднього.
void pushCopy(const void* px, lv_area_t a) {
    // Парні межі по x — про всяк випадок для контролера (зайві пікселі беремо з того ж кадру)
    a.x1 &= ~1;
    a.x2 = LV_MIN(a.x2 | 1, NILKA_DISPLAY_WIDTH - 1);
    const int32_t w = a.x2 - a.x1 + 1;
    const int32_t perChunk = int32_t(BUF_BYTES / (size_t(w) * 2));
    const auto* src = static_cast<const uint16_t*>(px);
    pending = 0;
    for (int32_t y = a.y1, k = 0; y <= a.y2; y += perChunk, k++) {
        const int32_t rows = LV_MIN(perChunk, a.y2 - y + 1);
        if (!waitPending(1)) // буфер k&1 звільниться, коли завершиться передача k-2
            break;
        auto* dst = static_cast<uint16_t*>(bufs[k & 1]);
        for (int32_t r = 0; r < rows; r++)
            memcpy(dst + size_t(r) * w, src + size_t(y + r) * NILKA_DISPLAY_WIDTH + a.x1, size_t(w) * 2);
        pending++;
        if (!nilka::display.drawBitmap(a.x1, y, a.x2, y + rows - 1, dst))
            pending--;
    }
    if (!waitPending(0)) {
        nilka::os::log("[ui] pushFrame: timeout\n");
        pending = 0;
    }
}

bool pushFrame(lv_obj_t* scr, const void* px, const lv_area_t& area) {
    {
        Lock l;
        // Лише коли екран уже показаний і не анімується — інакше LVGL малює щось інше
        if (lv_screen_active() != scr || lv_display_get_screen_prev(disp) != nullptr)
            return false;
        // Поверх щось показано (повідомлення, статусбар) — хай LVGL складе кадр сам, інакше ми б його затерли
        if (notifyActive() || statusbar::visible())
            return false;
        while (lvglFlushing) {
        } // останній шматок LVGL ще передається
        direct = true; // з цього моменту flushCb LVGL чекає; Lock відпускаємо — Lua малює далі
    }
    // Не DMA прямо з PSRAM (psram_dma_direct): PSRAM не встигає за QSPI -> "DMA TX underflow" і зламана шина
    pushCopy(px, area);
    direct = false;
    return true;
}

void begin() {
    mtx = new RecursiveMutex();

    lv_init();
    lv_tick_set_cb(tickCb);
    lv_log_register_print_cb(logCb);

    disp = lv_display_create(NILKA_DISPLAY_WIDTH, NILKA_DISPLAY_HEIGHT);
    bufs[0] = nilka::os::allocDma(BUF_BYTES);
    bufs[1] = nilka::os::allocDma(BUF_BYTES);
    lv_display_set_buffers(disp, bufs[0], bufs[1], BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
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

    statusbar::begin(); // таск LVGL ще не запущено — Lock не потрібен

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
