#include "input.h"
#include "config.h"
#include "encoder.h"
#include "kbd.h"
#include "keys.h"
#include "os.h"
#include "tca8418_kbd.h"
#include "tdeck_kbd.h"
#include "touch.h"
#include "trackball.h"
#include "nilka.h" // display: поворот тачу

#include <atomic>
#include <stdlib.h>

namespace nilka {

extern Encoder encoder;
extern Touch touch;
extern Keys keys;

namespace {

constexpr uint32_t POLL_MS = 10;
constexpr int QUEUE_LEN = 32;

// Жести
constexpr int MOVE_SLOP = 12; // px: менше — ще «тап»
constexpr int SWIPE_MIN = 50; // px: мінімальна довжина свайпу
constexpr uint32_t LONG_PRESS_MS = 600;
// Зони для From*/To* у тисячних від центру до краю (0 — центр, 1000 — край)
constexpr int EDGE_ZONE = 550; // далі — крайова зона
constexpr int CENTER_ZONE = 350; // ближче — центральна зона

// Кнопки
constexpr uint32_t KEY_DEBOUNCE_MS = 10;
constexpr uint32_t KEY_REPEAT_DELAY_MS = 400;
constexpr uint32_t KEY_REPEAT_RATE_MS = 80;

os::Queue* queue = nullptr;
std::atomic<bool> spinGestures{true};
volatile uint32_t touchPacked = 0; // bit31 = pressed, [30:16] = x, [15:0] = y
volatile uint32_t touchInjected = 0; // те саме від injectTouch

Action actionFor(const Event& e) {
    switch (e.type) {
        case EventType::Rotate:
            return e.delta > 0 ? Action::Next : e.delta < 0 ? Action::Prev : Action::None;
        case EventType::KeyDown:
        case EventType::KeyRepeat:
            switch (e.key) {
                case Key::Up:
                case Key::Left:
                    return Action::Prev;
                case Key::Down:
                case Key::Right:
                    return Action::Next;
                case Key::A:
                    return e.type == EventType::KeyDown ? Action::Activate : Action::None;
                case Key::B:
                    return e.type == EventType::KeyDown ? Action::Back : Action::None;
                case Key::Start:
                    return e.type == EventType::KeyDown ? Action::Menu : Action::None;
                case Key::C:
                    return e.type == EventType::KeyDown ? Action::Home : Action::None;
                case Key::D:
                    return e.type == EventType::KeyDown ? Action::Settings : Action::None;
                default:
                    return Action::None;
            }
        case EventType::Gesture:
            switch (e.gesture) {
                case Gesture::Tap:
                    return Action::Activate;
                case Gesture::TopToBottom:
                    return Action::Back; // «назад» — повний свайп від верхнього краю до нижнього
                case Gesture::LongPress:
                    return Action::Menu;
                case Gesture::BottomToTop:
                    return Action::Home; // дзеркально до Back
                case Gesture::RightToLeft:
                    return Action::Settings;
                default:
                    return Action::None;
            }
        default:
            return Action::None;
    }
}

void push(Event e) {
    e.time = os::millis();
    e.action = actionFor(e);
    queue->send(&e); // черга повна — подію губимо, не блокуємо опитування
}

Event make(EventType t) {
    Event e = {};
    e.type = t;
    return e;
}

#if NILKA_HAS_ENCODER
// Кнопка, яку натискає енкодер (своєю кнопкою або ривком). Відпускання — трохи згодом: LVGL і Lua мають побачити
// натиснуту.
constexpr uint32_t ENC_KEY_UP_MS = 40;

struct {
    bool held = false;
    Key key = Key::A;
    uint32_t upAt = 0;
} ek;

void encKeyUp() {
    if (!ek.held)
        return;
    ek.held = false;
    Event e = make(EventType::KeyUp);
    e.key = ek.key;
    push(e);
}

void encKey(Key k, bool flick = false) {
    encKeyUp();
    Event e = make(EventType::KeyDown);
    e.key = k;
    e.spin = flick;
    push(e);
    ek.held = true;
    ek.key = k;
    ek.upAt = os::millis() + ENC_KEY_UP_MS;
}

void sendRotate(int32_t d, bool spin) {
    Event e = make(EventType::Rotate);
    e.delta = int16_t(d);
    e.spin = spin;
    push(e);
}

#if NILKA_ENC_BTN >= 0
// Одна кнопка в осі енкодера -> події кнопок Лілки (як LILKA_ENCODER у Keira): клік — A, утримання — B,
// натиснути й крутити — стрілки ← →.
constexpr uint32_t ENC_HOLD_MS = 500;

struct {
    bool raw = false;
    bool down = false;
    bool used = false; // це натискання вже щось означало (утримання або поворот)
    uint32_t changedAt = 0, downAt = 0;
} eb;

void pollEncButton() {
    const uint32_t now = os::millis();
    const bool raw = encoder.buttonPressed();
    if (raw != eb.raw) {
        eb.raw = raw;
        eb.changedAt = now;
    }
    if (eb.raw != eb.down && now - eb.changedAt >= KEY_DEBOUNCE_MS) {
        eb.down = eb.raw;
        if (eb.down) {
            eb.downAt = now;
            eb.used = false;
        } else if (!eb.used) {
            encKey(Key::A);
        }
    }
    if (eb.down && !eb.used && now - eb.downAt >= ENC_HOLD_MS) {
        eb.used = true;
        encKey(Key::B);
    }
}
#endif

// Жест енкодера — ривок (різко крутнути й зупинитись) праворуч — A, ліворуч — B. Увесь рух — один короткий сплеск,
// за ним тиша. Межі — із запису рук на Knob: ривок — 5-10 кроків за 80-305 мс; звичайне гортання теж іде сплесками, але
// довшими, або за 230-300 мс — наступний. Поки рух схожий на ривок, кроки притримуються; повільний крок або довгий рух —
// віддати притримане одним Rotate, далі — наживо.
constexpr uint32_t FLICK_PAUSE_MS = 500; // тиша перед ривком
constexpr int FLICK_TURNS = 5;
constexpr uint32_t FLICK_GAP_MS = 250;
constexpr uint32_t FLICK_LEN_MS = 350;
constexpr uint32_t FLICK_QUIET_MS = 350; // тиша після
constexpr uint32_t FLICK_SLOW_MS = 70; // кроків ще мало, а наступного нема — повільний рух

struct {
    uint32_t startAt = 0, lastAt = 0;
    int dir = 0; // напрямок; 0 — це вже не ривок
    int turns = 0;
    int32_t held = 0; // притримані кроки
} fl;

void pollFlick(int32_t d) {
    const uint32_t now = os::millis();
    bool touching = touchPacked & 0x80000000u; // палець + обертання — знімок екрана, а не ривок
#if NILKA_ENC_BTN >= 0
    touching |= eb.down; // натиснута кнопка — так само
#endif
    if (!d) {
        if (!fl.dir)
            return;
        if (touching) {
            fl.dir = 0;
            fl.held = 0;
            return;
        }
        const uint32_t quiet = now - fl.lastAt;
        if (fl.turns >= FLICK_TURNS) {
            if (quiet >= FLICK_QUIET_MS) {
                const Key k = fl.dir > 0 ? Key::A : Key::B;
                fl.dir = 0;
                fl.held = 0;
                encKey(k, true);
            }
        } else if (fl.held && quiet >= FLICK_SLOW_MS) {
            sendRotate(fl.held, true);
            fl.held = 0;
        }
        return;
    }
    const uint32_t gap = now - fl.lastAt;
    fl.lastAt = now;
    const int dir = d > 0 ? 1 : -1;
    if (!spinGestures || touching)
        fl.dir = 0;
    else if (gap >= FLICK_PAUSE_MS) {
        fl.startAt = now;
        fl.dir = dir;
        fl.turns = 0;
    } else if (gap >= FLICK_GAP_MS || now - fl.startAt > FLICK_LEN_MS || dir != fl.dir)
        fl.dir = 0;
    if (fl.dir) {
        fl.turns += abs(d);
        fl.held += d;
        sendRotate(0, true); // відгук (вібро) і «хтось тут» — одразу, самі кроки — згодом
        return;
    }
    d += fl.held;
    fl.held = 0;
    if (d)
        sendRotate(d, false);
}

void pollEncoder() {
    if (ek.held && int32_t(os::millis() - ek.upAt) >= 0)
        encKeyUp();
    const int32_t d = encoder.takeDelta();
#if NILKA_ENC_BTN >= 0
    pollEncButton();
    if (d && eb.down) {
        eb.used = true;
        for (int32_t i = abs(d); i > 0; i--)
            encKey(d > 0 ? Key::Right : Key::Left);
        return;
    }
#endif
    pollFlick(d);
}
#endif

#if NILKA_HAS_TOUCH
struct {
    bool down = false;
    bool moved = false;
    bool longFired = false;
    int16_t x0 = 0, y0 = 0, x = 0, y = 0;
    uint32_t t0 = 0;
} tp;

// Координата відносно центру: -1000 (лівий/верхній край) .. +1000 (правий/нижній)
int norm(int v, int size) {
    return (2 * v - size) * 1000 / size;
}

Gesture classifySwipe(int x0, int y0, int x1, int y1) {
    const int dx = x1 - x0, dy = y1 - y0;
    const int W = display.width(), H = display.height();
    const int u0 = norm(x0, W), v0 = norm(y0, H);
    const int u1 = norm(x1, W), v1 = norm(y1, H);
    const bool fromCenter = abs(u0) < CENTER_ZONE && abs(v0) < CENTER_ZONE;

    if (abs(dx) > abs(dy)) {
        if (dx > 0) {
            if (u0 <= -EDGE_ZONE && u1 >= EDGE_ZONE)
                return Gesture::LeftToRight;
            if (u0 <= -EDGE_ZONE)
                return Gesture::FromLeft;
            if (fromCenter && u1 >= EDGE_ZONE)
                return Gesture::ToRight;
            return Gesture::SwipeRight;
        }
        if (u0 >= EDGE_ZONE && u1 <= -EDGE_ZONE)
            return Gesture::RightToLeft;
        if (u0 >= EDGE_ZONE)
            return Gesture::FromRight;
        if (fromCenter && u1 <= -EDGE_ZONE)
            return Gesture::ToLeft;
        return Gesture::SwipeLeft;
    }
    if (dy > 0) {
        if (v0 <= -EDGE_ZONE && v1 >= EDGE_ZONE)
            return Gesture::TopToBottom;
        if (v0 <= -EDGE_ZONE)
            return Gesture::FromTop;
        if (fromCenter && v1 >= EDGE_ZONE)
            return Gesture::ToBottom;
        return Gesture::SwipeDown;
    }
    if (v0 >= EDGE_ZONE && v1 <= -EDGE_ZONE)
        return Gesture::BottomToTop;
    if (v0 >= EDGE_ZONE)
        return Gesture::FromBottom;
    if (fromCenter && v1 <= -EDGE_ZONE)
        return Gesture::ToTop;
    return Gesture::SwipeUp;
}

void pollTouch() {
    int16_t x, y;
    bool pressed = touch.read(x, y);
    if (pressed) {
        display.touchToLogical(x, y);
    } else if (const uint32_t v = touchInjected; v & 0x80000000u) {
        pressed = true;
        x = int16_t((v >> 16) & 0x7FFF);
        y = int16_t(v & 0xFFFF);
    }
    const uint32_t now = os::millis();

    if (pressed) {
        touchPacked = 0x80000000u | (uint32_t(x & 0x7FFF) << 16) | uint16_t(y);
        if (!tp.down) {
            tp = {};
            tp.down = true;
            tp.x0 = tp.x = x;
            tp.y0 = tp.y = y;
            tp.t0 = now;
            Event e = make(EventType::TouchDown);
            e.pt = {x, y};
            push(e);
            return;
        }
        if (abs(x - tp.x) >= 2 || abs(y - tp.y) >= 2) {
            tp.x = x;
            tp.y = y;
            Event e = make(EventType::TouchMove);
            e.pt = {x, y};
            push(e);
        }
        if (abs(tp.x - tp.x0) > MOVE_SLOP || abs(tp.y - tp.y0) > MOVE_SLOP)
            tp.moved = true;
        if (!tp.moved && !tp.longFired && now - tp.t0 >= LONG_PRESS_MS) {
            tp.longFired = true;
            Event e = make(EventType::Gesture);
            e.gesture = Gesture::LongPress;
            e.pt = {tp.x0, tp.y0};
            push(e);
        }
        return;
    }

    touchPacked &= 0x7FFFFFFFu;
    if (!tp.down)
        return;
    tp.down = false;

    Event up = make(EventType::TouchUp);
    up.pt = {tp.x, tp.y};
    push(up);

    if (tp.longFired)
        return;
    const int dx = tp.x - tp.x0, dy = tp.y - tp.y0;
    Event g = make(EventType::Gesture);
    g.pt = {tp.x0, tp.y0};
    if (abs(dx) >= SWIPE_MIN || abs(dy) >= SWIPE_MIN) {
        g.gesture = classifySwipe(tp.x0, tp.y0, tp.x, tp.y);
        push(g);
    } else if (!tp.moved) {
        g.gesture = Gesture::Tap;
        push(g);
    }
}
#endif

#if NILKA_HAS_KEYS
struct {
    bool pressed = false;
    bool raw = false;
    uint32_t changedAt = 0;
    uint32_t nextRepeat = 0;
} keyState[int(Key::Count)];

bool repeats(Key k) {
    return k == Key::Up || k == Key::Down || k == Key::Left || k == Key::Right;
}

void pollKeys() {
    const uint32_t now = os::millis();
    for (int i = 0; i < int(Key::Count); i++) {
        auto& s = keyState[i];
        const bool raw = keys.pressed(i);
        if (raw != s.raw) {
            s.raw = raw;
            s.changedAt = now;
        }
        const Key k = Key(i);
        if (s.raw != s.pressed && now - s.changedAt >= KEY_DEBOUNCE_MS) {
            s.pressed = s.raw;
            s.nextRepeat = now + KEY_REPEAT_DELAY_MS;
            Event e = make(s.pressed ? EventType::KeyDown : EventType::KeyUp);
            e.key = k;
            push(e);
        } else if (s.pressed && repeats(k) && int32_t(now - s.nextRepeat) >= 0) {
            s.nextRepeat = now + KEY_REPEAT_RATE_MS;
            Event e = make(EventType::KeyRepeat);
            e.key = k;
            push(e);
        }
    }
}
#endif

void inputTask(void*) {
    for (;;) {
        const uint32_t start = os::millis();
#if NILKA_HAS_KEYS
        pollKeys();
#endif
#if NILKA_HAS_ENCODER
        pollEncoder();
#endif
#if NILKA_HAS_TOUCH
        pollTouch();
#endif
#if NILKA_HAS_TDECK_KBD && !defined(NILKA_SIM) // у симуляторі — клавіатура ПК
        tdeckkbd::poll();
#endif
#if NILKA_HAS_TCA8418 && !defined(NILKA_SIM)
        tcakbd::poll();
#endif
#if NILKA_HAS_TRACKBALL && !defined(NILKA_SIM)
        trackball::poll();
#endif
        kbd::tick();
        const uint32_t spent = os::millis() - start;
        os::sleepMs(spent < POLL_MS ? POLL_MS - spent : 1);
    }
}

} // namespace

void Input::begin() {
    queue = new os::Queue(sizeof(Event), QUEUE_LEN);
    os::startTask("nilka_input", inputTask, nullptr, NILKA_STACK(4096, 3072), 3, 0, true); // стек у PSRAM: flash не пише
}

uint8_t Input::caps() const {
    return (NILKA_HAS_KEYS ? CapKeys : 0) | (NILKA_HAS_ENCODER ? CapEncoder : 0) | (NILKA_HAS_TOUCH ? CapTouch : 0) | (NILKA_DISPLAY_ROUND ? CapRoundDisplay : 0) | (kbd::connected() ? CapKeyboard : 0);
}

bool Input::poll(Event& e) {
    return queue && queue->receive(&e);
}

void Input::setSpinGestures(bool on) {
    spinGestures = on;
}

void Input::inject(const Event& e) {
    if (queue)
        push(e);
}

void Input::injectTouch(int16_t x, int16_t y, bool down) {
    touchInjected = down ? 0x80000000u | (uint32_t(x & 0x7FFF) << 16) | uint16_t(y) : 0;
}

bool Input::touchState(int16_t& x, int16_t& y) const {
    const uint32_t v = touchPacked;
    x = int16_t((v >> 16) & 0x7FFF);
    y = int16_t(v & 0xFFFF);
    return v & 0x80000000u;
}

Event keyEvent(EventType t, Key k) {
    Event e = make(t);
    e.key = k;
    e.time = os::millis();
    e.action = actionFor(e);
    return e;
}

const char* toString(EventType t) {
    static const char* n[] = {"KeyDown", "KeyUp", "KeyRepeat", "Rotate", "TouchDown", "TouchMove", "TouchUp", "Gesture", "KbdDown", "KbdUp", "KbdRepeat"};
    return n[int(t)];
}

const char* toString(Gesture g) {
    static const char* n[] = {"Tap", "LongPress", "SwipeUp", "SwipeDown", "SwipeLeft", "SwipeRight", "FromTop", "FromBottom", "FromLeft", "FromRight", "ToTop", "ToBottom", "ToLeft", "ToRight", "TopToBottom", "BottomToTop", "LeftToRight", "RightToLeft"};
    return n[int(g)];
}

Gesture swipeDirection(Gesture g) {
    switch (g) {
        case Gesture::FromTop:
        case Gesture::ToBottom:
        case Gesture::TopToBottom:
            return Gesture::SwipeDown;
        case Gesture::FromBottom:
        case Gesture::ToTop:
        case Gesture::BottomToTop:
            return Gesture::SwipeUp;
        case Gesture::FromLeft:
        case Gesture::ToRight:
        case Gesture::LeftToRight:
            return Gesture::SwipeRight;
        case Gesture::FromRight:
        case Gesture::ToLeft:
        case Gesture::RightToLeft:
            return Gesture::SwipeLeft;
        default:
            return g;
    }
}

const char* toString(Action a) {
    static const char* n[] = {"None", "Next", "Prev", "Activate", "Back", "Menu", "Home", "Settings"};
    return n[int(a)];
}

} // namespace nilka
