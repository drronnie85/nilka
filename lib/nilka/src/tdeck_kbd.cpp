// Протокол — Keyboard_ESP32C3.ino з репозиторію LilyGO. Сирий режим (команда 0x03, прошивка клавіатури від 06.2025):
// 5 байтів, по одному на стовпець, біт — рядок; видно натискання, відпускання й модифікатори. Старіша прошивка його не
// знає — тоді звичайний: 1 байт ASCII на натискання, без Alt, Ctrl і утримання.
//
// Чого немає на клавішах (сирий режим): Mic — Esc, правий Shift — Ctrl, Sym+Space — Tab, Sym+Backspace — Delete,
// Alt+Mic — Caps Lock, Shift+Sym — третій ряд знаків (EXTRA). Підсвітку клавіш перемикає сама клавіатура: Alt+B.
#include "tdeck_kbd.h"
#include "config.h"

#if NILKA_HAS_TDECK_KBD && !defined(NILKA_SIM)

#include <Arduino.h>
#include <Wire.h>
#include <string.h>

#include "kbd.h"
#include "os.h"

namespace nilka {
namespace tdeckkbd {

namespace {

constexpr int COLS = 5, ROWS = 7;
constexpr uint8_t CMD_RAW = 0x03, CMD_KEY = 0x04;
constexpr uint32_t POLL_MS = 20;
constexpr uint32_t PROBE_MS = 500;
constexpr int PROBES = 20; // стільки спроб знайти клавіатуру, далі — немає
constexpr int MAX_ERRORS = 5; // поспіль; потім шукаємо наново (контролер перезапустився)

// Місця службових клавіш: стовпець * ROWS + рядок
constexpr int K_SYM = 2, K_ALT = 4, K_SPACE = 5, K_MIC = 6, K_LSHIFT = 13, K_RSHIFT = 17, K_ENTER = 24, K_BACK = 31;

// 0 — службова або нічого
constexpr char BASE[COLS * ROWS + 1] = "qw\0a\0\0\0" "esdpxz\0" "rgt\0vcf" "uhy\0bnj" "oli\0$mk";
constexpr char SYM[COLS * ROWS + 1] = "#1\0*\0\0" "0" "245@87\0" "3/(\0?96" "_:)\0!,;" "+\"-\0\0.'";
constexpr char EXTRA[COLS * ROWS + 1] = "%\0\0^\0\0\0" "\0\0\0&\0\0\0" "\0\\[\0|\0\0" "\0{]\0\0<}" "=~\0\0\0>`";

enum class Shift : uint8_t { Physical, On, Off };
struct Latched { // що натиснуто цією клавішею: шар міг змінитись, поки її тримали
    uint8_t code = 0;
    Shift shift = Shift::Physical;
};

enum class State : uint8_t { Probe, Check, Raw, Ascii, Missing } state = State::Probe;
uint32_t nextAt = 0;
int tries = 0, errors = 0;
bool attached = false;
uint8_t matrix[COLS] = {};
Latched latched[COLS * ROWS];

bool isDown(const uint8_t* m, int key) {
    return m[key / ROWS] >> (key % ROWS) & 1;
}

// Символ -> місце клавіші в розкладці US
bool usKey(char c, uint8_t& code, bool& shift) {
    static constexpr struct {
        const char* chars;
        uint8_t first;
        bool shift;
    } SETS[] = {
        {"abcdefghijklmnopqrstuvwxyz", kbd::A, false}, {"ABCDEFGHIJKLMNOPQRSTUVWXYZ", kbd::A, true},
        {"1234567890", kbd::D1, false},                {"!@#$%^&*()", kbd::D1, true},
        {" -=[]\\", kbd::Space, false},                {"_+{}|", kbd::Minus, true},
        {";'`,./", kbd::Semicolon, false},             {":\"~<>?", kbd::Semicolon, true},
    };
    if (!c)
        return false;
    for (const auto& s : SETS)
        if (const char* p = strchr(s.chars, c)) {
            code = uint8_t(s.first + (p - s.chars));
            shift = s.shift;
            return true;
        }
    return false;
}

Latched translate(int key, bool sym, bool shift, bool alt) {
    switch (key) {
        case K_SYM:
        case K_ALT:
        case K_LSHIFT:
        case K_RSHIFT:
            return {};
        case K_SPACE:
            return {uint8_t(sym ? kbd::Tab : kbd::Space), Shift::Physical};
        case K_ENTER:
            return {kbd::Enter, Shift::Physical};
        case K_BACK:
            return {uint8_t(sym ? kbd::Delete : kbd::Backspace), Shift::Physical};
        case K_MIC:
            if (!sym)
                return {uint8_t(alt ? kbd::CapsLock : kbd::Esc), Shift::Physical};
            break;
        default:
            break;
    }
    char c = sym && shift ? EXTRA[key] : 0;
    if (!c && sym)
        c = SYM[key];
    const bool letter = !c && BASE[key] >= 'a' && BASE[key] <= 'z';
    if (!c)
        c = BASE[key];
    Latched l;
    bool s = false;
    if (usKey(c, l.code, s) && !letter)
        l.shift = s ? Shift::On : Shift::Off;
    return l;
}

void onMatrix(const uint8_t* now) {
    if (!memcmp(now, matrix, sizeof(matrix)))
        return;
    const bool sym = isDown(now, K_SYM), alt = isDown(now, K_ALT);
    bool shift = isDown(now, K_LSHIFT);
    for (int k = 0; k < COLS * ROWS; k++) {
        if (!isDown(now, k))
            latched[k] = {};
        else if (!isDown(matrix, k))
            latched[k] = translate(k, sym, shift, alt);
    }
    uint8_t keys[COLS * ROWS];
    size_t n = 0;
    for (const Latched& l : latched) {
        if (!l.code)
            continue;
        keys[n++] = l.code;
        if (l.shift != Shift::Physical)
            shift = l.shift == Shift::On;
    }
    memcpy(matrix, now, sizeof(matrix));
    // Біти — як у звіті HID: 0 — лівий Ctrl, 1 — лівий Shift, 2 — лівий Alt
    kbd::report(uint8_t((isDown(now, K_RSHIFT) ? 1 : 0) | (shift ? 2 : 0) | (alt ? 4 : 0)), keys, n);
}

void onAscii(char c) {
    uint8_t code = 0, mods = 0;
    bool shift = false;
    if (c == 0x0D)
        code = kbd::Enter;
    else if (c == 0x08)
        code = kbd::Backspace;
    else if (c == 0x0C) { // Alt+C
        code = kbd::A + 2;
        mods = 1; // Ctrl
    } else if (!usKey(c, code, shift))
        return;
    if (shift)
        mods = 2;
    kbd::report(mods, &code, 1);
    kbd::report(0, nullptr, 0);
}

bool command(uint8_t c) {
    Wire.beginTransmission(uint8_t(NILKA_TDECK_KBD_ADDR));
    Wire.write(c);
    return Wire.endTransmission() == 0;
}

bool readRaw(uint8_t* m) {
    if (Wire.requestFrom(uint16_t(NILKA_TDECK_KBD_ADDR), size_t(COLS), true) != COLS)
        return false;
    bool ok = true;
    for (int i = 0; i < COLS; i++) {
        m[i] = uint8_t(Wire.read());
        ok = ok && !(m[i] & 0x80); // рядків 7: старший біт — це не матриця (звичайний режим доповнює 0xFF)
    }
    return ok;
}

void setAttached(bool on) {
    if (on != attached)
        kbd::attach(on);
    attached = on;
}

void lost() {
    setAttached(false);
    memset(matrix, 0, sizeof(matrix));
    for (Latched& l : latched)
        l = {};
    state = State::Probe;
    tries = errors = 0;
}

} // namespace

void poll() {
    const uint32_t now = os::millis();
    if (state == State::Missing || int32_t(now - nextAt) < 0)
        return;
    nextAt = now + POLL_MS;
    uint8_t m[COLS];
    switch (state) {
        case State::Probe:
            if (command(CMD_RAW)) {
                state = State::Check;
                break;
            }
            nextAt = now + PROBE_MS;
            if (++tries >= PROBES) {
                state = State::Missing;
                os::log("[kbd] T-Deck keyboard not responding\n");
            }
            break;
        case State::Check:
            errors = 0;
            if (readRaw(m)) {
                state = State::Raw;
            } else {
                command(CMD_KEY);
                state = State::Ascii;
            }
            os::log("[kbd] T-Deck keyboard: %s mode\n", state == State::Raw ? "raw" : "ascii (old keyboard firmware)");
            setAttached(true);
            break;
        case State::Raw:
            if (readRaw(m)) {
                errors = 0;
                onMatrix(m);
            } else if (++errors >= MAX_ERRORS) {
                lost();
            }
            break;
        case State::Ascii:
            if (Wire.requestFrom(uint16_t(NILKA_TDECK_KBD_ADDR), size_t(1), true) == 1) {
                errors = 0;
                onAscii(char(Wire.read()));
            } else if (++errors >= MAX_ERRORS) {
                lost();
            }
            break;
        case State::Missing:
            break;
    }
}

} // namespace tdeckkbd
} // namespace nilka

#endif
