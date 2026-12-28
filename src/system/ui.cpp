#include "ui.h"

#include <algorithm>
#include <vector>

#include <nilka.h>

#include <string.h>

#include <atomic>
#include <mutex>

#include "appmanager.h"
#include "feedback.h"
#include "i18n.h"
#include "keyboard.h"
#include "lvmem.h"
#include "notify.h"
#include "screen.h"
#include "screenshot.h"
#include "statusbar.h"
#include "theme.h"
#include "system/screensaver.h"
#include "system/users.h"
#include "system/wallpaper.h"
#include "simtext.h"
#ifdef NILKA_SIM
#include <sim/sim.h>
#endif

#include "src/core/lv_obj_draw_private.h"
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"

using nilka::os::RecursiveMutex;

namespace ui {

namespace {

// 2 буфери у внутрішній DMA-RAM. Більше рядків — менше смуг на кадр (LVGL у кожній заново обходить об'єкти, малює дугу,
// тягне шпалери з PSRAM). Замір на Knob (прокрутка Settings, мс/кадр середнє / найдовший; вільна внутрішня RAM):
// 20 — 64-83 / 146, 49 КБ; 30 — 55-64 / 105, 38 КБ; 40 — 48-57 / 88, 24 КБ. Вибір — Параметри -> Розробнику (prefs
// "display"/"buflines", діє з перезапуску; 40 — межа однієї SPI-транзакції, nilka::begin). Не вистачило RAM — BUF_LINES_MIN.
#ifndef NILKA_UI_BUF_LINES
#define NILKA_UI_BUF_LINES (NILKA_LITE ? 10 : 40)
#endif
constexpr int BUF_LINES_DEFAULT = NILKA_UI_BUF_LINES;
constexpr int BUF_LINES_MIN = NILKA_LITE ? 8 : 20;
constexpr int BUF_LINES_MAX = 40;
int savedBufLines() {
    if (NILKA_LITE)
        return BUF_LINES_DEFAULT;
    const int n = int(nilka::prefs::getInt("display", "buflines", BUF_LINES_DEFAULT));
    return n < BUF_LINES_MIN ? BUF_LINES_MIN : n > BUF_LINES_MAX ? BUF_LINES_MAX : n;
}
constexpr size_t BUF_LINE_BYTES = LV_MAX(NILKA_DISPLAY_WIDTH, NILKA_DISPLAY_HEIGHT) * 2; // з поворотом ширина може бути будь-якою
size_t bufBytes = 0; // фактичний розмір кожного з bufs

RecursiveMutex* mtx = nullptr;
lv_display_t* disp = nullptr;
lv_indev_t* touchDev = nullptr;
lv_indev_t* encDev = nullptr;
int32_t encDiff = 0; // накопичене для LVGL encoder-indev
bool encEnter = false; // A на Лілці = ENTER
bool encLatched = false; // натискання A, якого LVGL ще не бачив (як touchLatched)
bool firstFrame = true;
std::atomic<bool> screenOff{false}; // setScreenPower
int shownBright = 100; // остання яскравість (повернути після ввімкнення екрана)
void* bufs[2] = {nullptr, nullptr};

// Пряма відправка кадру (pushFrame) ділить із LVGL буфери і колбек завершення DMA
std::atomic<bool> lvglFlushing{false}; // LVGL віддав буфер у DMA і ще не отримав flush_ready
std::atomic<bool> direct{false};
std::atomic<int> pending{0}; // передач pushFrame у польоті
std::atomic<uint32_t> lvglFrames{0}; // кадрів, які LVGL домалював до кінця
const std::function<void(int, const uint16_t*)>* captureRow = nullptr; // captureScreen(): рядки кадру (RGB565, порядок CPU) під час повного перемальовування
bool selectHeld = false; // Select+Start — знімок екрана
bool touchHeld = false; // палець на екрані + поворот енкодера — знімок (Knob, кнопок нема)
bool touchShot = false; // знімок цим дотиком уже зроблено: решту поворотів і жестів до відпускання ковтаємо
std::atomic<uint32_t> directFrames{0}; // кадрів через pushFrame

uint32_t tickCb() {
    return nilka::os::millis();
}

void logCb(lv_log_level_t, const char* msg) {
    nilka::os::log("%s", msg);
}

nilka::os::Signal* pushDone = nullptr; // передача шматка pushFrame завершилась (з колбека DMA)

void flushDone(void* ctx) {
    if (direct) {
        pending--;
        pushDone->give();
        return;
    }
    lvglFlushing = false;
    lv_display_flush_ready(static_cast<lv_display_t*>(ctx));
}

// Програмна яскравість (плата без керованої підсвітки, NILKA_LCD_BL < 0): пікселі темнішають перед передачею.
// 256 — без змін. Буфери, що йдуть у drawBitmap, — робочі (LVGL / шматки pushCopy), тож міняємо на місці.
std::atomic<int> softDim{256};

// px — RGB565 у порядку панелі (байти переставлені)
void dimPixels(void* px, size_t n) {
    const int k = softDim.load();
    if (k >= 256)
        return;
    auto* p = static_cast<uint16_t*>(px);
    for (size_t i = 0; i < n; i++) {
        const uint16_t v = uint16_t((p[i] >> 8) | (p[i] << 8));
        const uint32_t r = ((v >> 11) * k) >> 8, g = (((v >> 5) & 63) * k) >> 8, b = ((v & 31) * k) >> 8;
        const uint16_t o = uint16_t((r << 11) | (g << 5) | b);
        p[i] = uint16_t((o >> 8) | (o << 8));
    }
}

void flushCb(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    if (captureRow) { // перемальовується весь екран — смуги на всю ширину, згори вниз
        const int32_t w = lv_area_get_width(a);
        const uint16_t* s = reinterpret_cast<const uint16_t*>(px);
        for (int32_t y = a->y1; y <= a->y2; y++, s += w)
            (*captureRow)(int(y), s);
    }
    if (screenOff) {
        lv_display_flush_ready(d);
        return;
    }
    lv_draw_sw_rgb565_swap(px, lv_area_get_size(a));
    dimPixels(px, lv_area_get_size(a));
    while (direct) // pushFrame передає кадр — чекаємо (рідко: лише якщо LVGL щось перемалював під час гри)
        nilka::os::sleepMs(1);
    lvglFlushing = true;
    nilka::display.drawBitmap(a->x1, a->y1, a->x2, a->y2, px);
    if (lv_display_flush_is_last(d))
        lvglFrames++;
    if (firstFrame && lv_display_flush_is_last(d)) {
        firstFrame = false;
        shownBright = brightness();
        nilka::backlight.set(uint8_t(shownBright)); // вмикаємо підсвітку після першого кадру — без «сміття» на старті
    }
}

// Дотик, якого LVGL ще не бачив: якщо LVGL довго рендерить (Lua-шпалери ~170 мс), натискання й відпускання
// встигають статися між двома читаннями — короткий тап губився. dispatchInput запам'ятовує TouchDown, читання
// віддає його хоч раз.
bool touchLatched = false;
int16_t latchX = 0, latchY = 0;

void touchReadCb(lv_indev_t*, lv_indev_data_t* data) {
    int16_t x, y;
    if (touchLatched) {
        touchLatched = false;
        data->point.x = latchX;
        data->point.y = latchY;
        data->state = LV_INDEV_STATE_PRESSED;
        return;
    }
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
    data->state = encEnter || encLatched ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    encLatched = false;
}

// Клавіатура: спершу — розкладка й застосунок (поля вводу, термінал), що вміє клавіші; решті — кнопки Лілки.
// true — у e тепер подія кнопки, обробляти далі.
bool fromKeyboard(nilka::Event& e) {
    namespace kbd = nilka::kbd;
    using nilka::EventType;
    using nilka::Key;
    if (keyboard::onKey(e))
        return false;
    const uint8_t c = e.kbd.code;
    if (c == kbd::PrintScreen) {
        if (e.type == EventType::KbdDown)
            screenshotAsync();
        return false;
    }
    if (AppManager::dispatch(e))
        return false;
    static constexpr struct {
        uint8_t code;
        Key key;
    } MAP[] = {
        {kbd::Up, Key::Up}, {kbd::Down, Key::Down}, {kbd::Left, Key::Left}, {kbd::Right, Key::Right},
        {kbd::Enter, Key::A}, {kbd::PadEnter, Key::A}, {kbd::Space, Key::A}, {kbd::Esc, Key::B}, {kbd::Backspace, Key::B},
        {kbd::Home, Key::C}, {kbd::F1 + 1, Key::D}, {kbd::Tab, Key::Select}, {kbd::Menu, Key::Start}, {kbd::F1, Key::Start},
    };
#if NILKA_HAS_TCA8418 // стрілки намальовано на ; , . / — тут, де літери нікому не потрібні, Fn не треба; ` — Esc
    static constexpr struct {
        uint8_t code;
        Key key;
    } BARE[] = {{kbd::Semicolon, Key::Up}, {kbd::Dot, Key::Down}, {kbd::Comma, Key::Left}, {kbd::Slash, Key::Right}, {kbd::Grave, Key::B},
                {kbd::Tab, Key::Start}}; // Tab — меню пункту: F1 тут — Fn+1
    for (const auto& m : BARE)
        if (m.code == c) {
            e = nilka::keyEvent(e.type == EventType::KbdDown ? EventType::KeyDown
                                : e.type == EventType::KbdUp ? EventType::KeyUp : EventType::KeyRepeat, m.key);
            return true;
        }
#endif
    for (const auto& m : MAP)
        if (m.code == c) {
            e = nilka::keyEvent(e.type == EventType::KbdDown ? EventType::KeyDown
                                : e.type == EventType::KbdUp ? EventType::KeyUp : EventType::KeyRepeat, m.key);
            return true;
        }
    return false;
}

constexpr uint32_t SPIN_END_MS = 400; // наприкінці руху кроки рідшають
bool spinIgnored = false;
std::atomic<bool> spinOn{true}; // жести енкодера (налаштування користувача)
uint32_t spinAt = 0;

// Події вводу -> верхній застосунок; необроблене -> LVGL encoder-indev (фокус). Під Lock.
void dispatchInput() {
    nilka::Event e;
    {
        App* top = AppManager::top();
        nilka::input.setSpinGestures(spinOn && (!top || top->spinGestures()));
    }
    while (nilka::input.poll(e)) {
        const bool kbdEvent = e.type >= nilka::EventType::KbdDown && e.type <= nilka::EventType::KbdRepeat;
        if (screensaver::onInput(e)) { // ввід, що будить із заставки, далі не йде — і LVGL його не бачить
            touchLatched = false;
            encEnter = encLatched = false;
            if (touchDev)
                lv_indev_wait_release(touchDev);
            if (e.type == nilka::EventType::Rotate)
                ignoreSpin(e.time); // решта того самого руху — теж (і ривок, яким він скінчиться)
            continue;
        }
        if (kbdEvent && !fromKeyboard(e))
            continue;
        if (spinIgnored && e.type == nilka::EventType::Rotate) {
            spinIgnored = int32_t(e.time - spinAt) < int32_t(SPIN_END_MS);
            spinAt = e.time;
            if (spinIgnored)
                continue;
        }
        if (spinIgnored && e.spin && e.type == nilka::EventType::KeyDown)
            continue;
        if (!(e.spin && e.type == nilka::EventType::Rotate && e.delta)) // притримані кроки вже відгукнулись
            feedback::onInput(e);
        if (e.type == nilka::EventType::Rotate && !e.delta)
            continue;
        if (e.type == nilka::EventType::KeyUp && e.key == nilka::Key::A)
            encEnter = false;
        if (e.key == nilka::Key::Select && (e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyUp))
            selectHeld = e.type == nilka::EventType::KeyDown;
        if (selectHeld && e.type == nilka::EventType::KeyDown && e.key == nilka::Key::Start) {
            screenshotAsync(); // Select+Start, як у Keira
            continue;
        }
        // Select+C / Select+D — «додому» / налаштування з будь-якого застосунку, і з Lua-полотна, де самі C і D
        // належать грі (трекер — масштаб карти)
        if (selectHeld && e.type == nilka::EventType::KeyDown && (e.key == nilka::Key::C || e.key == nilka::Key::D)) {
            if (e.key == nilka::Key::C)
                AppManager::home();
            else
                AppManager::openSettings();
            continue;
        }
        if (e.type == nilka::EventType::TouchDown) {
            touchHeld = true;
            touchLatched = true;
            latchX = e.pt.x;
            latchY = e.pt.y;
        }
        if (e.type == nilka::EventType::TouchUp) {
            touchHeld = false;
            touchShot = false;
        }
        if (e.type == nilka::EventType::Rotate && touchHeld) {
            // Lua-полотно (ігри) — ні: там утримання + енкодер — звичайне керування (asteroids: тяга + поворот)
            App* top = AppManager::top();
            if (!top || strcmp(top->name(), "lua display") != 0) {
                if (!touchShot)
                    screenshotAsync();
                touchShot = true;
            }
        }
        if (touchShot && (e.type == nilka::EventType::Rotate || e.type == nilka::EventType::Gesture))
            continue;
        App* const before = AppManager::top();
        const bool handled = AppManager::dispatch(e);
        if (AppManager::top() != before && touchDev) {
            // Екран змінився жестом: дотик, якого LVGL ще не бачив (кадр був довгий), — не тап по новому екрану
            touchLatched = false;
            lv_indev_wait_release(touchDev);
        }
        if (handled)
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
                    encEnter = encLatched = true;
                break;
            default:
                break;
        }
    }
}

// ui::post: своя черга, а не lv_async_call — той без замка (з чужого таску) ставить таймер у список LVGL раніше,
// ніж дописує його, і таск екрана падав на недописаному. Замок LVGL тут не беремо: post не чекає довгого кадру.
nilka::os::RecursiveMutex postMtx;
std::vector<std::function<void()>> posted;

void runPosted() {
    std::vector<std::function<void()>> run;
    postMtx.lock();
    run.swap(posted);
    postMtx.unlock();
    for (auto& fn : run)
        nilka::os::survive("ui post", fn);
}

std::atomic<uint32_t> ranOutAt{0};

// LVGL уже взяв запас (lvmem.cpp): закрити все до столу, доки він не скінчився
void freeMemory() {
    static uint32_t told = 0;
    ranOutAt = nilka::os::millis() | 1;
    AppManager::home(LV_SCR_LOAD_ANIM_NONE);
    lvMemoryReserve();
    if (told && nilka::os::millis() - told < 10000)
        return;
    told = nilka::os::millis() | 1;
    nilka::os::log("[ui] out of memory: apps closed\n");
    notify(tr("out of memory"), 4000, NotifyKind::Error);
}

void lvglTask(void*) {
    for (;;) {
        uint32_t wait;
        {
            Lock l;
            nilka::os::survive("ui input", dispatchInput);
            // pushFrame пише кадр у ті самі буфери, куди LVGL рендерить, — поки йде передача, LVGL не малює
            if (!direct)
                runPosted();
            wait = direct ? 1 : lv_timer_handler();
            if (lvMemoryLow())
                nilka::os::survive("ui memory", freeMemory);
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
// Чекати сигналу з колбека DMA, а не sleepMs(1): шматок 20 рядків іде ~0.6 мс, а сон — 1-2 мс (тік),
// повний кадр займав ~40 мс замість ~11
bool waitPending(int n) {
    const uint32_t t0 = nilka::os::millis();
    while (pending > n) {
        if (nilka::os::millis() - t0 > 500)
            return false;
        pushDone->wait(10); // сигнал міг лишитись від попереднього шматка — тоді просто перевіримо ще раз
    }
    return true;
}

// Статусбар для pushFrame (круглий): знімок віджетів, розкладений на відрізки непрозорих пікселів. pushCopy
// змішує їх у кожен шматок сам — кадр іде суцільними шматками, без нарізки навколо віджетів і без перемальовування
// під ними засобами LVGL (повернуті віджети — ~40 мс на кадр). Перебудова — коли змінився statusbar::version().
struct OvRun {
    int16_t y, x, n; // екран
    uint32_t off; // перший піксель в ovPx
};
std::vector<OvRun> ovRuns; // зверху вниз
std::vector<uint32_t> ovPx; // (alpha << 16) | RGB565
uint32_t ovVersion = 0;
bool ovValid = false;
lv_area_t ovBox = {0, 0, -1, -1}; // рамка всіх відрізків (порожня — x2 < x1)
uint32_t ovStreamMs = 0; // останній кадр pushFrame з накладкою
bool ovUse = false; // поточний pushFrame змішує статусбар
bool ntUse = false; // поточний pushFrame змішує повідомлення

bool buildOverlay() {
    ovRuns.clear();
    ovPx.clear();
    std::vector<statusbar::Piece> ps;
    statusbar::pieces(ps);
    const int32_t sw = nilka::display.width(), sh = nilka::display.height();
    for (const statusbar::Piece& pc : ps) {
        const lv_draw_buf_t* b = pc.buf;
        const int32_t w = b->header.w, h = b->header.h;
        for (int32_t y = 0; y < h; y++) {
            const int32_t sy = y + pc.y;
            if (sy < 0 || sy >= sh)
                continue;
            const auto* p = reinterpret_cast<const lv_color32_t*>(b->data + size_t(y) * b->header.stride);
            for (int32_t x = 0; x < w;) {
                if (p[x].alpha == 0 || x + pc.x < 0 || x + pc.x >= sw) {
                    x++;
                    continue;
                }
                const int32_t start = x;
                const uint32_t off = uint32_t(ovPx.size());
                for (; x < w && p[x].alpha != 0 && x + pc.x < sw; x++) {
                    const lv_color32_t c = p[x];
                    const uint32_t v = uint32_t((c.red & 0xF8) << 8 | (c.green & 0xFC) << 3 | c.blue >> 3);
                    ovPx.push_back(uint32_t(c.alpha) << 16 | v);
                }
                ovRuns.push_back({int16_t(sy), int16_t(start + pc.x), int16_t(x - start), off});
            }
        }
    }
    ovBox = {0, 0, -1, -1};
    for (const OvRun& r : ovRuns) {
        if (ovBox.x2 < ovBox.x1) {
            ovBox = {r.x, r.y, r.x + r.n - 1, r.y};
            continue;
        }
        ovBox.x1 = LV_MIN(ovBox.x1, int32_t(r.x));
        ovBox.x2 = LV_MAX(ovBox.x2, int32_t(r.x + r.n - 1));
        ovBox.y1 = LV_MIN(ovBox.y1, int32_t(r.y));
        ovBox.y2 = LV_MAX(ovBox.y2, int32_t(r.y));
    }
    // Відрізки — зверху вниз (blendOverlay обриває перегляд на першому нижчому)
    std::stable_sort(ovRuns.begin(), ovRuns.end(), [](const OvRun& a, const OvRun& b) {
        return a.y < b.y;
    });
    return true;
}

// Змішати відрізки (зверху вниз; зсунуті на dx, dy) у шматок dst (w пікселів у рядку від x1; рядки екрана
// sy..sy+rows-1; RGB565 з переставленими байтами)
void blendRuns(const std::vector<OvRun>& runs, const std::vector<uint32_t>& pxs, int32_t dx, int32_t dy, uint16_t* dst, int32_t x1, int32_t w, int32_t sy, int32_t rows) {
    for (const OvRun& r : runs) {
        const int32_t ry = r.y + dy, rx = r.x + dx;
        if (ry < sy)
            continue;
        if (ry >= sy + rows)
            break;
        const int32_t xs = LV_MAX(rx, x1), xe = LV_MIN(rx + r.n, x1 + w);
        if (xs >= xe)
            continue;
        uint16_t* d = dst + size_t(ry - sy) * w + (xs - x1);
        const uint32_t* s = pxs.data() + r.off + (xs - rx);
        for (int32_t i = 0; i < xe - xs; i++) {
            const uint32_t a = s[i] >> 16, sv = s[i] & 0xFFFF;
            if (a >= 255) {
                d[i] = uint16_t(sv >> 8 | sv << 8);
                continue;
            }
            const uint32_t dv = uint32_t((d[i] >> 8 | d[i] << 8) & 0xFFFF), na = 255 - a; // без маски d << 8 лишає біти 16..23 (int)
            const uint32_t rr = ((sv >> 11) * a + (dv >> 11) * na) / 255;
            const uint32_t gg = (((sv >> 5) & 63) * a + ((dv >> 5) & 63) * na) / 255;
            const uint32_t bb = ((sv & 31) * a + (dv & 31) * na) / 255;
            const uint32_t v = rr << 11 | gg << 5 | bb;
            d[i] = uint16_t(v >> 8 | v << 8);
        }
    }
}

// Повідомлення (ui::notify) над прямим кадром: знімок пігулки (відрізки відносно її лівого верхнього кута), змішується
// там, де пігулка зараз. Поки кадри йдуть напряму, пігулка рухається без інвалідації (QuietOverlayChange) — смугу,
// де вона була й стала, передає pushFrame.
std::vector<OvRun> ntRuns;
std::vector<uint32_t> ntPx;
uint32_t ntSerial = 0;
bool ntValid = false;
lv_area_t ntShown = {0, 0, -1, -1}; // де пігулка в останньому прямому кадрі
uint32_t streamMs = 0; // останній прямий кадр (pushFrame / pushWallpaper)
bool streaming = false;

bool buildNotify(lv_obj_t* pill) {
    ntRuns.clear();
    ntPx.clear();
    lv_draw_buf_t* b = lv_snapshot_take(pill, LV_COLOR_FORMAT_ARGB8888);
    if (!b)
        return false;
    for (int32_t y = 0; y < int32_t(b->header.h); y++) {
        const auto* p = reinterpret_cast<const lv_color32_t*>(b->data + size_t(y) * b->header.stride);
        for (int32_t x = 0; x < int32_t(b->header.w);) {
            if (p[x].alpha == 0) {
                x++;
                continue;
            }
            const int32_t start = x;
            const uint32_t off = uint32_t(ntPx.size());
            for (; x < int32_t(b->header.w) && p[x].alpha != 0; x++) {
                const lv_color32_t c = p[x];
                ntPx.push_back(uint32_t(c.alpha) << 16 | uint32_t((c.red & 0xF8) << 8 | (c.green & 0xFC) << 3 | c.blue >> 3));
            }
            ntRuns.push_back({int16_t(y), int16_t(start), int16_t(x - start), off});
        }
    }
    lv_draw_buf_destroy(b);
    return true;
}

// Прямі кадри припинились (під Lock): пігулку, яку ми малювали самі, хай далі малює LVGL — інвалідувати, де вона
// була в останньому прямому кадрі й де вона зараз
void stopStreaming() {
    streaming = false;
    if (ntShown.x2 < ntShown.x1)
        return;
    OwnInvalidation own;
    lv_obj_invalidate_area(lv_layer_top(), &ntShown);
    ntShown = {0, 0, -1, -1};
    if (lv_obj_t* p = notifyPill(nullptr))
        lv_obj_invalidate(p);
}

bool directStreaming() {
    return streaming && nilka::os::millis() - streamMs < 150;
}

void joinArea(lv_area_t& d, const lv_area_t& a) {
    if (a.x2 < a.x1 || a.y2 < a.y1)
        return;
    if (d.x2 < d.x1 || d.y2 < d.y1) {
        d = a;
        return;
    }
    d = {LV_MIN(d.x1, a.x1), LV_MIN(d.y1, a.y1), LV_MAX(d.x2, a.x2), LV_MAX(d.y2, a.y2)};
}

void blendOverlay(uint16_t* dst, int32_t x1, int32_t w, int32_t sy, int32_t rows) {
    blendRuns(ovRuns, ovPx, 0, 0, dst, x1, w, sy, rows);
}

// ---------------------------------------------------------------- накладка екрана (меню над Lua-шпалерами)
// Поки звичайний екран нерухомий, кадр Lua-шпалер передаємо напряму, а екран (меню) змішуємо самі — LVGL інакше
// складав би шпалери з меню щокадру (~170 мс). Знімок — один прохід на прозорий ARGB8888 (для меню збігається зі
// знімками на чорному й білому тлі до ±3; ARGB-картинки на прозорий шар LVGL 9.3 змішує хибно — їх у меню нема).
// Будь-яка інвалідація, крім наших власних, — екран змінився: назад до LVGL,
// поки він не постоїть SCR_STABLE_MS; перезнімається лише змінена область (scrDirty). Меню під Lua-шпалерами
// без анімацій (Menu::setAnimations) — зміни миттєві.
constexpr uint32_t SCR_STABLE_MS = 100;
lv_area_t scrDirty = {0, 0, -1, -1}; // що змінилось на екрані з останнього знімка
std::vector<OvRun> scrRuns;
std::vector<uint32_t> scrPx; // alpha << 16 | RGB565 (колір помножений на альфу)
std::vector<uint32_t> scrRowStart; // відрізки рядка y: scrRuns[scrRowStart[y] .. scrRowStart[y + 1])
lv_obj_t* scrOvScreen = nullptr;
bool scrOvValid = false;
bool scrOvUse = false; // поточна передача змішує екран
uint32_t scrChangedMs = 0;
int ownInvalidation = 0; // > 0 — інвалідації наші (кадр шпалер), екран не змінився

void onDisplayInvalidate(lv_event_t* e) {
    if (ownInvalidation > 0)
        return;
    const auto* a = static_cast<const lv_area_t*>(lv_event_get_param(e));
    if (a && a->x1 == 0 && a->x2 == 0 && a->y1 == 0)
        return; // не інвалідація: так LVGL у кожному рендері питає округлення висоти буфера (get_max_row)
    if (a && !screen().round && a->y2 < statusbar::HEIGHT)
        return; // смужка статусбару — її pushFrame складає окремо
    scrChangedMs = nilka::os::millis();
    scrOvValid = false;
    const int32_t sw = nilka::display.width(), sh = nilka::display.height();
    lv_area_t d = a ? *a : lv_area_t{0, 0, sw - 1, sh - 1};
    d = {LV_MAX(d.x1, int32_t(0)), LV_MAX(d.y1, int32_t(0)), LV_MIN(d.x2, sw - 1), LV_MIN(d.y2, sh - 1)};
    joinArea(scrDirty, d);
}

// Намалювати scr (його тло прозоре) в області a (екран) на прозорий ARGB8888 — як lv_snapshot, але лише частину
// екрана й без зміни стилів (інвалідації)
lv_draw_buf_t* renderArea(lv_obj_t* scr, const lv_area_t& a) {
    const lv_color_format_t cf = LV_COLOR_FORMAT_ARGB8888;
    const int32_t w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    lv_draw_buf_t* buf = lv_draw_buf_create(uint32_t(w), uint32_t(h), cf, LV_STRIDE_AUTO);
    if (!buf)
        return nullptr;
    for (int32_t y = 0; y < h; y++)
        memset(buf->data + size_t(y) * buf->header.stride, 0, size_t(w) * 4);
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = buf;
    layer.buf_area = a;
    layer.color_format = cf;
    layer._clip_area = a;
    layer.phy_clip_area = a;
    lv_display_t* old = lv_refr_get_disp_refreshing();
    lv_layer_t* oldHead = disp->layer_head;
    disp->layer_head = &layer;
    lv_refr_set_disp_refreshing(disp);
    lv_obj_redraw(&layer, scr);
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    disp->layer_head = oldHead;
    lv_refr_set_disp_refreshing(old);
    return buf;
}

// Знімок екрана (меню) для blendScreen: той самий екран — лише змінена область (scrDirty), інші рядки й решта
// рядків смуги — зі старого знімка
bool buildScreenOverlay(lv_obj_t* scr) {
    const int32_t sw = nilka::display.width(), sh = nilka::display.height();
    const bool partial = scrOvScreen == scr && scrRowStart.size() == size_t(sh) + 1;
    lv_area_t a = {0, 0, sw - 1, sh - 1};
    if (partial) {
        if (scrDirty.x2 < scrDirty.x1 || scrDirty.y2 < scrDirty.y1) {
            scrOvScreen = scr;
            return true; // нічого не змінилось
        }
        a = scrDirty;
    }
    scrDirty = {0, 0, -1, -1};
    lv_draw_buf_t* buf;
    {
        OwnInvalidation own;
        buf = renderArea(scr, a);
    }
    if (!buf) {
        scrOvScreen = nullptr;
        return false;
    }
    std::vector<OvRun> runs;
    std::vector<uint32_t> pxs, rowStart(size_t(sh) + 1, 0), line(static_cast<size_t>(sw));
    runs.reserve(scrRuns.size() + 64);
    pxs.reserve(scrPx.size() + 1024);
    for (int32_t y = 0; y < sh; y++) {
        rowStart[size_t(y)] = uint32_t(runs.size());
        const bool band = y >= a.y1 && y <= a.y2;
        if (!band) {
            if (!partial)
                continue;
            for (uint32_t k = scrRowStart[size_t(y)]; k < scrRowStart[size_t(y) + 1]; k++) {
                OvRun r = scrRuns[k];
                const uint32_t off = uint32_t(pxs.size());
                pxs.insert(pxs.end(), scrPx.begin() + r.off, scrPx.begin() + r.off + r.n);
                r.off = off;
                runs.push_back(r);
            }
            continue;
        }
        std::fill(line.begin(), line.end(), 0u);
        if (partial)
            for (uint32_t k = scrRowStart[size_t(y)]; k < scrRowStart[size_t(y) + 1]; k++) {
                const OvRun& r = scrRuns[k];
                std::copy(scrPx.begin() + r.off, scrPx.begin() + r.off + r.n, line.begin() + r.x);
            }
        const auto* p = reinterpret_cast<const lv_color32_t*>(buf->data + size_t(y - a.y1) * buf->header.stride);
        for (int32_t x = a.x1; x <= a.x2; x++) {
            const lv_color32_t q = p[x - a.x1];
            const uint32_t al = q.alpha;
            if (al <= 2) {
                line[size_t(x)] = 0;
                continue;
            }
            // Колір — помножений на альфу (blendScreen додає фон * (1 - альфа))
            const uint32_t r = (q.red * al + 127) / 255, g = (q.green * al + 127) / 255, b = (q.blue * al + 127) / 255;
            line[size_t(x)] = al << 16 | (r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3;
        }
        for (int32_t x = 0; x < sw;) {
            if ((line[size_t(x)] >> 16) == 0) {
                x++;
                continue;
            }
            const int32_t start = x;
            const uint32_t off = uint32_t(pxs.size());
            for (; x < sw && (line[size_t(x)] >> 16) != 0; x++)
                pxs.push_back(line[size_t(x)]);
            runs.push_back({int16_t(y), int16_t(start), int16_t(x - start), off});
        }
    }
    rowStart[size_t(sh)] = uint32_t(runs.size());
    lv_draw_buf_destroy(buf);
    scrRuns.swap(runs);
    scrPx.swap(pxs);
    scrRowStart.swap(rowStart);
    scrOvScreen = scr;
    return true;
}

// Змішати екран (колір помножений на альфу) у шматок dst — як blendOverlay
void blendScreen(uint16_t* dst, int32_t x1, int32_t w, int32_t sy, int32_t rows) {
    const int32_t sh = int32_t(scrRowStart.size()) - 1;
    for (int32_t row = 0; row < rows; row++) {
        const int32_t y = sy + row;
        if (y < 0 || y >= sh)
            continue;
        for (uint32_t k = scrRowStart[size_t(y)]; k < scrRowStart[size_t(y) + 1]; k++) {
            const OvRun& r = scrRuns[k];
            const int32_t xs = LV_MAX(int32_t(r.x), x1), xe = LV_MIN(int32_t(r.x) + r.n, x1 + w);
            if (xs >= xe)
                continue;
            uint16_t* d = dst + size_t(row) * w + (xs - x1);
            const uint32_t* s = scrPx.data() + r.off + (xs - r.x);
            for (int32_t i = 0; i < xe - xs; i++) {
                const uint32_t a = s[i] >> 16, sv = s[i] & 0xFFFF;
                if (a >= 253) {
                    d[i] = uint16_t(sv >> 8 | sv << 8);
                    continue;
                }
                const uint32_t dv = uint32_t((d[i] >> 8 | d[i] << 8) & 0xFFFF), na = 255 - a;
                const uint32_t rr = LV_MIN(31u, (sv >> 11) + ((dv >> 11) * na + 127) / 255);
                const uint32_t gg = LV_MIN(63u, ((sv >> 5) & 63) + (((dv >> 5) & 63) * na + 127) / 255);
                const uint32_t bb = LV_MIN(31u, (sv & 31) + ((dv & 31) * na + 127) / 255);
                const uint32_t v = rr << 11 | gg << 5 | bb;
                d[i] = uint16_t(v >> 8 | v << 8);
            }
        }
    }
}

// Прямокутник a (у межах екрана) шматками через буфери LVGL (внутрішня DMA-RAM; LVGL зараз стоїть): у буфер
// вміщається bufBytes / рядок повних рядків — вужчих більше. Копія шматка перекривається з передачею попереднього.
void pushCopy(const void* px, lv_area_t a, int32_t oy) {
    // Парні межі по x — про всяк випадок для контролера (зайві пікселі беремо з того ж кадру)
    a.x1 &= ~1;
    const int32_t sw = nilka::display.width();
    a.x2 = LV_MIN(a.x2 | 1, sw - 1);
    const int32_t w = a.x2 - a.x1 + 1;
    const int32_t perChunk = int32_t(bufBytes / (size_t(w) * 2));
    const auto* src = static_cast<const uint16_t*>(px);
    pending = 0;
    for (int32_t y = a.y1, k = 0; y <= a.y2; y += perChunk, k++) {
        const int32_t rows = LV_MIN(perChunk, a.y2 - y + 1);
        if (!waitPending(1)) // буфер k&1 звільниться, коли завершиться передача k-2
            break;
        auto* dst = static_cast<uint16_t*>(bufs[k & 1]);
        // На всю ширину рядки суцільні — одна копія DMA (повз кеш: Lua з купою в PSRAM не сповільнюється вчетверо)
        if (w != sw || !nilka::os::dmaCopy(dst, src + size_t(y) * sw, size_t(rows) * w * 2))
            for (int32_t r = 0; r < rows; r++)
                memcpy(dst + size_t(r) * w, src + size_t(y + r) * sw + a.x1, size_t(w) * 2);
        if (scrOvUse)
            blendScreen(dst, a.x1, w, y + oy, rows);
        if (ntUse)
            blendRuns(ntRuns, ntPx, ntShown.x1, ntShown.y1, dst, a.x1, w, y + oy, rows);
        if (ovUse)
            blendOverlay(dst, a.x1, w, y + oy, rows);
        dimPixels(dst, size_t(rows) * size_t(w));
        pending++;
        if (!nilka::display.drawBitmap(a.x1, y + oy, a.x2, y + oy + rows - 1, dst))
            pending--;
    }
    if (!waitPending(0)) {
        nilka::os::log("[ui] pushFrame: timeout\n");
        pending = 0;
    }
}

// a мінус boxes -> прямокутники (зверху вниз): зрізи за межами boxes по y, у кожному — вільні відрізки по x
void subtract(const lv_area_t& a, const std::vector<lv_area_t>& boxes, std::vector<lv_area_t>& out) {
    std::vector<int32_t> ys{a.y1, a.y2 + 1};
    for (const lv_area_t& b : boxes) {
        if (b.y1 > a.y1 && b.y1 <= a.y2)
            ys.push_back(b.y1);
        if (b.y2 + 1 > a.y1 && b.y2 + 1 <= a.y2)
            ys.push_back(b.y2 + 1);
    }
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    std::vector<std::pair<int32_t, int32_t>> blocked;
    for (size_t i = 0; i + 1 < ys.size(); i++) {
        const int32_t y1 = ys[i], y2 = ys[i + 1] - 1;
        blocked.clear();
        for (const lv_area_t& b : boxes)
            if (b.y1 <= y1 && b.y2 >= y2 && b.x2 >= a.x1 && b.x1 <= a.x2)
                blocked.push_back({b.x1, b.x2});
        std::sort(blocked.begin(), blocked.end());
        int32_t x = a.x1;
        for (const auto& bx : blocked) {
            if (bx.first > x)
                out.push_back({x, y1, bx.first - 1, y2});
            x = LV_MAX(x, bx.second + 1);
        }
        if (x <= a.x2)
            out.push_back({x, y1, a.x2, y2});
    }
}

// Знімки кадру під віджетами статусбару: перемальовувати віджет (LVGL, з поворотом — дорого) лише коли під ним
// справді змінились пікселі, а не щоразу, як рамка змін кадру його зачепила
struct Snap {
    lv_area_t a; // у координатах екрана
    uint32_t hash; // FNV-1a пікселів під віджетом — без копії (копії з'їдали внутрішню RAM)
};
std::vector<Snap> snaps;
lv_obj_t* snapCanvas = nullptr;

// true — пікселі кадру в b (екран; кадр зсунутий на oy, ширина stride) змінились відтоді, як їх бачив LVGL
bool changedUnder(const lv_area_t& b, const uint16_t* frame, int32_t stride, int32_t oy) {
    uint32_t h = 2166136261u;
    for (int32_t y = b.y1; y <= b.y2; y++) {
        const uint16_t* row = frame + size_t(y - oy) * stride;
        for (int32_t x = b.x1; x <= b.x2; x++)
            h = (h ^ row[x]) * 16777619u;
    }
    for (Snap& s : snaps) {
        if (s.a.x1 == b.x1 && s.a.y1 == b.y1 && s.a.x2 == b.x2 && s.a.y2 == b.y2) {
            const bool changed = s.hash != h;
            s.hash = h;
            return changed;
        }
    }
    snaps.push_back({b, h});
    return true;
}

bool overlayStreaming() {
    return ovUse && nilka::os::millis() - ovStreamMs < 150;
}

bool pushFrameImpl(lv_obj_t* scr, lv_obj_t* canvas, const void* px, const lv_area_t& area, bool withScreen) {
    if (screenOff)
        return true; // ніхто не бачить
    std::vector<lv_area_t> boxes, direct_, under; // у координатах екрана
    int32_t oy;
    {
        Lock l;
        // Лише коли екран уже показаний і не анімується — інакше LVGL малює щось інше
        if (lv_screen_active() != scr || lv_display_get_screen_prev(disp) != nullptr) {
            stopStreaming();
            return false;
        }
        // canvas могли видалити, поки ми не тримали Lock (MadPlayer перейшов з відео на інший файл)
        if (!lv_obj_is_valid(canvas) || (withScreen && (!scrOvValid || scrOvScreen != scr))) {
            stopStreaming();
            return false; // екран змінився, поки ми не тримали Lock
        }
        lv_area_t c;
        lv_obj_get_coords(canvas, &c);
        oy = c.y1;
        const lv_area_t abs = {area.x1, area.y1 + oy, area.x2, area.y2 + oy};
        // Круглий: статусбар змішуємо самі (знімок) — кадр цілим прямокутником
        ovUse = false;
        lv_area_t extra = {0, 0, -1, -1}; // статусбар змінився — передати й смугу, де він був / став
        if (screen().round && statusbar::visible()) {
            if (!ovValid || ovVersion != statusbar::version()) {
                extra = ovValid ? ovBox : extra;
                ovVersion = statusbar::version();
                ovValid = buildOverlay();
            }
            ovUse = ovValid;
            if (ovUse && ovBox.x2 >= ovBox.x1) {
                if (extra.x2 < extra.x1)
                    extra = ovBox;
                else
                    extra = {LV_MIN(extra.x1, ovBox.x1), LV_MIN(extra.y1, ovBox.y1), LV_MAX(extra.x2, ovBox.x2), LV_MAX(extra.y2, ovBox.y2)};
            }
        }
        // Інакше під віджетами статусбару кадр складає LVGL (полотно + віджет), решту передаємо напряму
        if (ovUse) {
            direct_.push_back(abs);
            ovStreamMs = nilka::os::millis();
            // Смуга статусбару в межах полотна, якщо кадр її не покриває
            const lv_area_t e = {LV_MAX(extra.x1, c.x1), LV_MAX(extra.y1, c.y1), LV_MIN(extra.x2, c.x2), LV_MIN(extra.y2, c.y2)};
            if (e.x1 <= e.x2 && e.y1 <= e.y2 && !(e.x1 >= abs.x1 && e.y1 >= abs.y1 && e.x2 <= abs.x2 && e.y2 <= abs.y2))
                direct_.push_back(e);
        }
        else
            statusbar::covered(boxes);
        if (!ovUse)
            subtract(abs, boxes, direct_);
        // Повідомлення: змішуємо знімок пігулки; передати й смугу, де вона була / стала
        lv_area_t ntExtra = ntShown;
        ntUse = false;
        ntShown = {0, 0, -1, -1};
        uint32_t serial = 0;
        if (lv_obj_t* pill = notifyPill(&serial)) {
            if (!ntValid || serial != ntSerial) {
                ntSerial = serial;
                ntValid = buildNotify(pill);
            }
            if (ntValid) {
                lv_area_t pc;
                lv_obj_get_coords(pill, &pc);
                // Знімок (lv_snapshot) — з запасом ext_draw_size навколо: його кут лівіше й вище за кут пігулки.
                // Без цього в прямих кадрах пігулка стояла на кілька px нижче/правіше, ніж її малює LVGL, — і
                // «стрибала» на кожній анімації меню
                lv_area_increase(&pc, lv_obj_get_ext_draw_size(pill), lv_obj_get_ext_draw_size(pill));
                ntShown = pc;
                ntUse = true;
                joinArea(ntExtra, pc);
            } else {
                stopStreaming();
                return false;
            }
        }
        {
            const lv_area_t e = {LV_MAX(ntExtra.x1, c.x1), LV_MAX(ntExtra.y1, c.y1), LV_MIN(ntExtra.x2, c.x2), LV_MIN(ntExtra.y2, c.y2)};
            if (e.x1 <= e.x2 && e.y1 <= e.y2 && !(e.x1 >= abs.x1 && e.y1 >= abs.y1 && e.x2 <= abs.x2 && e.y2 <= abs.y2))
                direct_.push_back(e);
        }
        if (snapCanvas != canvas || boxes.size() > 16) {
            snaps.clear();
            snapCanvas = canvas;
        }
        if (snaps.size() > 16)
            snaps.clear(); // віджети переїхали — старі знімки не потрібні
        for (const lv_area_t& b : boxes) {
            // Віджет у межах полотна, і рамка змін його зачепила
            const lv_area_t bc = {LV_MAX(b.x1, c.x1), LV_MAX(b.y1, c.y1), LV_MIN(b.x2, c.x2), LV_MIN(b.y2, c.y2)};
            const bool hit = bc.x1 <= bc.x2 && bc.y1 <= bc.y2 && bc.x2 >= abs.x1 && bc.x1 <= abs.x2 && bc.y2 >= abs.y1 && bc.y1 <= abs.y2;
            if (hit && changedUnder(bc, static_cast<const uint16_t*>(px), lv_area_get_width(&c), oy))
                under.push_back(bc);
        }
        if (!direct_.empty()) {
            while (lvglFlushing) {
            } // останній шматок LVGL ще передається
            direct = true; // з цього моменту flushCb LVGL чекає; Lock відпускаємо — Lua малює далі
            scrOvUse = withScreen;
            streaming = true;
            streamMs = nilka::os::millis();
        }
    }
    // Не DMA прямо з PSRAM (psram_dma_direct): PSRAM не встигає за QSPI -> "DMA TX underflow" і зламана шина
    for (lv_area_t r : direct_) {
        r.y1 -= oy;
        r.y2 -= oy;
        pushCopy(px, r, oy);
    }
    direct = false;
    scrOvUse = false;
    ntUse = false;
    if (!under.empty()) {
        Lock l;
        OwnInvalidation own;
        for (const lv_area_t& u : under)
            lv_obj_invalidate_area(canvas, &u);
        // Домалювати одразу, а не наступним циклом LVGL (до ~33 мс) — інакше під віджетами кадр запізнюється
        lv_refr_now(disp);
    }
    directFrames++;
    return true;
}

bool pushFrame(lv_obj_t* scr, lv_obj_t* canvas, const void* px, const lv_area_t& area) {
    return pushFrameImpl(scr, canvas, px, area, false);
}

int32_t maxPushRows() {
    return int32_t(bufBytes / (size_t(nilka::display.width()) * 2));
}

bool pushRows(lv_obj_t* scr, int32_t y, int32_t rows, const std::function<void(uint16_t*)>& fill) {
    const int32_t w = nilka::display.width();
    if (rows < 1 || rows > maxPushRows() || y < 0 || y + rows > nilka::display.height())
        return false;
    {
        Lock l;
        if (screenOff || firstFrame || lv_screen_active() != scr || lv_display_get_screen_prev(disp) != nullptr)
            return false;
        while (lvglFlushing)
            nilka::os::sleepMs(1);
        direct = true;
    }
    auto* dst = static_cast<uint16_t*>(bufs[0]);
    fill(dst);
    dimPixels(dst, size_t(rows) * size_t(w));
    pending = 1;
    if (!nilka::display.drawBitmap(0, int(y), int(w) - 1, int(y + rows) - 1, dst))
        pending = 0;
    const bool ok = waitPending(0);
    pending = 0;
    direct = false;
    return ok;
}

bool pushWallpaper(lv_obj_t* view, const void* px, const lv_area_t& area) {
    lv_obj_t* scr;
    {
        Lock l;
        scr = lv_screen_active();
        if (lv_display_get_screen_prev(disp) != nullptr || !lv_obj_is_valid(view)) {
            stopStreaming();
            return false;
        }
        if (!scrOvValid || scrOvScreen != scr) {
            if (nilka::os::millis() - scrChangedMs < SCR_STABLE_MS) {
                stopStreaming();
                return false; // екран ще рухається — хай складає LVGL
            }
            scrOvValid = buildScreenOverlay(scr); // лише змінена область; увесь екран — ~140 мс на Knob
            if (!scrOvValid) {
                stopStreaming();
                return false;
            }
        }
    }
    return pushFrameImpl(scr, view, px, area, true);
}

OwnInvalidation::OwnInvalidation() {
    ownInvalidation++;
}

OwnInvalidation::~OwnInvalidation() {
    ownInvalidation--;
}

QuietOverlayChange::QuietOverlayChange() : quiet(directStreaming()) {
    ownInvalidation++;
    if (quiet)
        lv_display_enable_invalidation(disp, false);
    else
        stopStreaming(); // LVGL малює пігулку сам — і стерти її там, де її востаннє малювали ми
}

QuietOverlayChange::~QuietOverlayChange() {
    if (quiet)
        lv_display_enable_invalidation(disp, true);
    ownInvalidation--;
}

namespace {
uint32_t renderStart = 0;
std::atomic<uint32_t> rsFrames{0}, rsTotal{0}, rsMax{0};

void onRenderEvent(lv_event_t* e) {
    const uint32_t now = nilka::os::millis();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) {
        renderStart = now;
        return;
    }
    const uint32_t d = now - renderStart;
    rsFrames++;
    rsTotal += d;
    if (d > rsMax)
        rsMax = d;
}
} // namespace

RenderStats takeRenderStats() {
    return {rsFrames.exchange(0), rsTotal.exchange(0), rsMax.exchange(0)};
}

void frameCounters(uint32_t& lvgl, uint32_t& pushed) {
    lvgl = lvglFrames;
    pushed = directFrames;
}

namespace {
void collectText(lv_obj_t* o, std::string& out) {
    if (lv_obj_check_type(o, &lv_label_class)) {
        lv_area_t a;
        lv_obj_get_coords(o, &a);
        const char* t = lv_label_get_text(o);
        if (*t && lv_obj_area_is_visible(o, &a)) { // a — уже лише видима частина
            lv_obj_t* parent = lv_obj_get_parent(o);
            const bool selected = lv_obj_has_flag(parent, SIM_SELECTED_FLAG) || lv_obj_has_state(parent, LV_STATE_FOCUS_KEY);
            char pos[56];
            snprintf(pos, sizeof pos, "%d %d %d %d %d ", int(a.x1), int(a.y1), int(lv_area_get_width(&a)), int(lv_area_get_height(&a)), selected);
            out += pos;
            for (; *t; t++)
                out += *t == '\n' ? ' ' : *t;
            out += '\n';
        }
    }
    if (lv_obj_has_flag(o, SIM_COPY_FLAG)) { // намальоване картинкою: заголовок дугою, зменшений пункт каруселі
        lv_area_t a;
        lv_obj_get_coords(o, &a);
        if (lv_obj_area_is_visible(o, &a)) {
            char pos[56];
            snprintf(pos, sizeof pos, "%d %d %d %d 0 ", int(a.x1), int(a.y1), int(lv_area_get_width(&a)), int(lv_area_get_height(&a)));
            out += pos + *static_cast<std::string*>(lv_obj_get_user_data(o)) + '\n';
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
        collectText(lv_obj_get_child(o, int32_t(i)), out);
}

} // namespace

std::string screenText() {
    Lock l;
    std::string out;
    collectText(lv_screen_active(), out);
    collectText(lv_layer_top(), out);
    return out;
}

void begin() {
    mtx = new RecursiveMutex();
#ifdef NILKA_SIM
    nilka::sim::screenText = screenText;
#endif

    lv_init();
    lvMemoryReserve();
    lv_tick_set_cb(tickCb);
    lv_log_register_print_cb(logCb);

    disp = lv_display_create(nilka::display.width(), nilka::display.height());
    for (int lines : {savedBufLines(), BUF_LINES_MIN}) {
        bufBytes = BUF_LINE_BYTES * size_t(lines);
        bufs[0] = nilka::os::allocDma(bufBytes);
        bufs[1] = bufs[0] ? nilka::os::allocDma(bufBytes) : nullptr;
        if (bufs[1])
            break;
        free(bufs[0]); // allocDma — heap_caps_malloc (ESP) / malloc (sim): free годиться для обох
        bufs[0] = nullptr;
    }
    nilka::os::log("[ui] draw buffers: 2 x %u bytes (%u lines)\n", unsigned(bufBytes), unsigned(bufBytes / BUF_LINE_BYTES));
    lv_display_set_buffers(disp, bufs[0], bufs[1], uint32_t(bufBytes), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flushCb);
#if NILKA_LCD_BL < 0
    {
        const int b = brightness();
        softDim = b >= 100 ? 256 : b * 256 / 100;
    }
#endif
    theme::load(); // до входу — спільне налаштування; після входу login::applyPersonal перечитує сеансове
    pushDone = new nilka::os::Signal();
    nilka::display.setFlushDoneCallback(flushDone, disp);

    touchDev = lv_indev_create();
    lv_indev_set_type(touchDev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touchDev, touchReadCb);

    // Фокус-навігація LVGL (lv_group) — однакова для крутилки і кнопок.
    // Група не призначена: застосунок/AppManager вирішує сам (lv_indev_set_group(ui::encoderIndev(), g)).
    encDev = lv_indev_create();
    lv_indev_set_type(encDev, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(encDev, encReadCb);

    lv_display_add_event_cb(disp, onDisplayInvalidate, LV_EVENT_INVALIDATE_AREA, nullptr);
    lv_display_add_event_cb(disp, onRenderEvent, LV_EVENT_RENDER_START, nullptr);
    lv_display_add_event_cb(disp, onRenderEvent, LV_EVENT_RENDER_READY, nullptr);
    statusbar::begin(); // таск LVGL ще не запущено — Lock не потрібен

    // 8 КБ переповнювались (рендер + переривання) і псували купу — падіння в чужих мʼютексах
    nilka::os::startTask("lvgl", lvglTask, nullptr, NILKA_STACK(16384, 12288), 2, 1);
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

bool captureScreen(const std::function<void(int, const uint16_t*)>& row) {
    Lock l;
    lv_display_t* d = lv_display_get_default();
    if (!d)
        return false;
    while (direct) // буфери LVGL зайняті кадром pushFrame: перша смуга знімка була б зіпсована
        nilka::os::sleepMs(1);
    captureRow = &row;
    lv_obj_invalidate(lv_layer_sys()); // шар на весь екран — перемалювати все (з усіма шарами)
    lv_refr_now(d);
    captureRow = nullptr;
    return true;
}

bool spinGestures() {
    return spinOn;
}

void setSpinGestures(bool on) {
    spinOn = on;
    users::putPrefInt("input", "spin", on ? 1 : 0);
}

void loadSpinGestures() {
    spinOn = users::prefInt("input", "spin", 1) != 0;
}

void ignoreSpin(uint32_t time) {
    spinIgnored = true;
    spinAt = time;
}

bool ranOutSince(uint32_t ms) {
    const uint32_t at = ranOutAt;
    return at && int32_t(at - ms) >= 0;
}

void post(std::function<void()> fn) {
    std::lock_guard<nilka::os::RecursiveMutex> g(postMtx);
    posted.push_back(std::move(fn));
}

BufferLines bufferLines() {
    return {int(bufBytes / BUF_LINE_BYTES), savedBufLines()};
}

bool setBufferLines(int lines) {
    if (lines != 20 && lines != 30 && lines != 40) // заміряні варіанти
        return false;
    nilka::prefs::putInt("display", "buflines", lines);
    return true;
}

int rotation() {
    return nilka::display.rotation();
}

bool brightnessSupported() {
    return true; // без керованої підсвітки — програмно (темніші пікселі; енергію не економить)
}

namespace {
int clampBrightness(int v) {
    return v < 5 ? 5 : v > 100 ? 100 : v;
}
} // namespace

int brightness() {
    return clampBrightness(int(nilka::prefs::getInt("display", "bright", 100)));
}

void setBrightness(int percent, bool save) {
    percent = clampBrightness(percent);
    if (save)
        nilka::prefs::putInt("display", "bright", percent);
#if NILKA_LCD_BL >= 0
    shownBright = percent;
    if (!firstFrame && !screenOff) // до першого кадру підсвітка вимкнена — увімкнеться з цим значенням
        nilka::backlight.set(uint8_t(percent));
#else
    const int k = percent >= 100 ? 256 : percent * 256 / 100;
    if (softDim.exchange(k) != k && disp) { // перемалювати все з новою яскравістю (кадри Lua — з наступного)
        Lock l;
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
        lv_obj_invalidate(lv_layer_bottom());
    }
#endif
}

bool screenPowered() {
    return !screenOff;
}

void setScreenPower(bool on) {
    Lock l;
    if (on == !screenOff || firstFrame)
        return;
    while (direct) // кадр pushFrame ще передається
        nilka::os::sleepMs(1);
    if (!on) {
        screenOff = true;
        while (lvglFlushing) // і останній шматок LVGL
            nilka::os::sleepMs(1);
        nilka::backlight.set(0);
        nilka::display.setPower(false);
        return;
    }
    nilka::display.setPower(true);
    screenOff = false;
    stopStreaming();
    lv_obj_invalidate(lv_layer_sys()); // на весь екран — перемалювати все, поки підсвітка ще не горить
    lv_refr_now(disp);
    while (lvglFlushing)
        nilka::os::sleepMs(1);
    nilka::backlight.set(uint8_t(shownBright));
}

void setRotation(int r) {
    r &= 3;
    nilka::prefs::putInt("display", "rot", r);
    Lock l;
    const int w0 = nilka::display.width();
    nilka::display.setRotation(uint8_t(r));
    if (nilka::display.width() != w0) {
        // Прямокутний, 90/270: нові розміри LVGL (екрани й шари тягнуться самі), перерозкласти застосунки й статусбар.
        // Меню розкладаються у відсотках; застосунки з піксельною розкладкою в стеку зараз не лежать (поворот — з налаштувань).
        lv_display_set_resolution(disp, nilka::display.width(), nilka::display.height());
        refreshScreen();
        AppManager::relayout();
        statusbar::resize();
        wallpaper::apply(); // нова область вмісту
    }
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

} // namespace ui
