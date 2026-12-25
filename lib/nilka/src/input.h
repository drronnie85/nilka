#pragma once
// Уніфікований ввід nilka: кнопки (Лілка), енкодер і тач (Knob) -> одна черга подій.
// Окремий таск опитує залізо, розпізнає жести і кладе Event у чергу. Без LVGL.
#include <stdint.h>

namespace nilka {

enum class Key : uint8_t { Up, Down, Left, Right, A, B, C, D, Select, Start, Count };

// Свайпи класифікуються за тим, звідки і куди (координати відносно центру екрана, -1..+1):
//   From*  — почався в крайовій зоні і йде всередину (FromTop = від верхнього краю вниз)
//   To*    — почався в центрі і закінчився в крайовій зоні (ToTop = з центру до верхнього краю)
//   *To*   — повний: від крайової зони одного боку до крайової зони протилежного (TopToBottom — Back)
//   Swipe* — усе інше (напрямок руху)
enum class Gesture : uint8_t {
    Tap,
    LongPress,
    SwipeUp,
    SwipeDown,
    SwipeLeft,
    SwipeRight,
    FromTop,
    FromBottom,
    FromLeft,
    FromRight,
    ToTop,
    ToBottom,
    ToLeft,
    ToRight,
    TopToBottom,
    BottomToTop,
    LeftToRight,
    RightToLeft,
};

// Напрямок руху будь-якого свайпу (FromTop -> SwipeDown, ToTop -> SwipeUp, ...); Tap/LongPress — без змін
Gesture swipeDirection(Gesture g);

// Семантична дія — те, що цікавить більшість застосунків незалежно від заліза.
enum class Action : uint8_t {
    None,
    Next, // Rotate+ / Down / Right      (count = скільки кроків)
    Prev, // Rotate- / Up / Left
    Activate, // Tap / A
    Back, // TopToBottom (повний свайп згори донизу) / B
    Menu, // LongPress / Start
    Home, // BottomToTop (повний свайп знизу догори) / C — до кореня (робочий стіл)
    Settings, // RightToLeft (повний свайп справа наліво) / D — відкрити налаштування
};

enum class EventType : uint8_t {
    KeyDown,
    KeyUp,
    KeyRepeat,
    Rotate, // delta: + за годинниковою
    TouchDown, // pt
    TouchMove, // pt
    TouchUp, // pt (остання точка)
    Gesture, // gesture (+ pt — де почався)
    KbdDown, // kbd (фізична клавіатура, kbd.h)
    KbdUp,
    KbdRepeat,
};

struct Event {
    EventType type;
    Action action; // заповнюється input'ом; None, якщо подія не має семантики
    uint32_t time; // мс від старту
    union {
        Key key;
        int16_t delta;
        Gesture gesture;
        struct {
            uint8_t code; // kbd::Code — USB HID usage
            uint8_t mods; // біти kbd::Mod на момент події
        } kbd;
    };
    struct {
        int16_t x, y;
    } pt;
    // Жест енкодера «ривок»: KeyDown A/B — це ривок; Rotate — кроки, притримані, доки не ясно, чи це ривок
    // (delta 0 — крок щойно був, сама прокрутка — згодом)
    bool spin;
    // Для Next/Prev — кількість кроків (>=1), інакше 1
    int16_t count() const {
        return (type == EventType::Rotate) ? (delta < 0 ? -delta : delta) : 1;
    }
};

enum Caps : uint8_t {
    CapKeys = 1 << 0,
    CapEncoder = 1 << 1,
    CapTouch = 1 << 2,
    CapRoundDisplay = 1 << 3,
    CapKeyboard = 1 << 4, // під'єднано клавіатуру (змінюється під час роботи)
};

class Input {
public:
    void begin();
    uint8_t caps() const;
    // Неблокуюче: true, якщо подія вийнята з черги
    bool poll(Event& e);
    // Поточний стан тачу (для LVGL pointer-indev)
    bool touchState(int16_t& x, int16_t& y) const;
    // Ривок енкодером = A / B. false — кожен крок одразу (ігри, що ним керують)
    void setSpinGestures(bool on);
    // Подія ззовні (тести, віддалене керування): у ту саму чергу, Action — як у справжньої
    void inject(const Event& e);
    // Дотик ззовні: палець у (x, y), доки не down = false; жести розпізнаються, як у справжнього
    void injectTouch(int16_t x, int16_t y, bool down);
};

// Подія кнопки з її Action, повз чергу (ui: клавіша, якої застосунок не взяв, -> кнопка)
Event keyEvent(EventType t, Key k);

const char* toString(EventType t);
const char* toString(Gesture g);
const char* toString(Action a);

} // namespace nilka
