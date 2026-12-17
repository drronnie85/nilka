#pragma once
// Фізична клавіатура (BLE, USB, вбудована): коди клавіш — USB HID usage (Keyboard/Keypad), тобто місце клавіші, а не
// літера. Джерело повідомляє натискання (set) або цілий звіт boot protocol (report); події KbdDown / KbdUp / KbdRepeat
// йдуть у чергу nilka::input. Літеру з коду робить розкладка (src/system/keyboard), кнопки для застосунків, що
// клавіатури не знають, — ui (стрілки, Enter = A, Esc = B...).
#include <stddef.h>
#include <stdint.h>

namespace nilka {
namespace kbd {

enum Code : uint8_t {
    A = 0x04, Z = 0x1D, D1 = 0x1E, D0 = 0x27,
    Enter = 0x28, Esc = 0x29, Backspace = 0x2A, Tab = 0x2B, Space = 0x2C, Minus = 0x2D, Equal = 0x2E, LBracket = 0x2F,
    RBracket = 0x30, Backslash = 0x31, Semicolon = 0x33, Quote = 0x34, Grave = 0x35, Comma = 0x36, Dot = 0x37, Slash = 0x38,
    CapsLock = 0x39, F1 = 0x3A, F12 = 0x45, PrintScreen = 0x46, Insert = 0x49, Home = 0x4A, PageUp = 0x4B, Delete = 0x4C,
    End = 0x4D, PageDown = 0x4E, Right = 0x4F, Left = 0x50, Down = 0x51, Up = 0x52,
    PadSlash = 0x54, PadStar = 0x55, PadMinus = 0x56, PadPlus = 0x57, PadEnter = 0x58, Pad1 = 0x59, Pad0 = 0x62, PadDot = 0x63,
    IsoBackslash = 0x64, Menu = 0x65,
    LCtrl = 0xE0, LShift = 0xE1, LAlt = 0xE2, LGui = 0xE3, RCtrl = 0xE4, RShift = 0xE5, RAlt = 0xE6, RGui = 0xE7,
};

// Біти Event::kbd.mods (ліва | права)
enum Mod : uint8_t { Ctrl = 0x11, Shift = 0x22, Alt = 0x44, Gui = 0x88 };

void attach(bool on); // клавіатура з'явилась / зникла (кількох — лічильник); зникла остання — усе відпущено
bool connected();
void set(uint8_t code, bool down); // з будь-якого таску; повторне натискання тієї самої ігнорується
void report(uint8_t mods, const uint8_t* keys, size_t n); // звіт HID: модифікатори й натиснуті зараз клавіші
void tick(); // автоповтор — таск вводу

} // namespace kbd
} // namespace nilka
