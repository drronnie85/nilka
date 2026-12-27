// TCA8418 сам сканує матрицю 7x8 і складає натискання в чергу на 10 подій: біт 7 — натиснуто, решта — номер клавіші
// (рядок * 10 + стовпець + 1). Опитуємо лічильник черги, без переривання: раз на 10 мс — це 2 байти I2C.
//
// Шар Fn: ` — Esc, 1..= — F1..F12, Backspace — Delete, ; , . / — стрілки (як намальовано на клавішах). Opt — Win.
#include "tca8418_kbd.h"
#include "config.h"

#if NILKA_HAS_TCA8418 && !defined(NILKA_SIM)

#include <Arduino.h>
#include <Wire.h>
#include <string.h>

#include "kbd.h"
#include "os.h"

namespace nilka {
namespace tcakbd {

namespace {

constexpr uint8_t REG_CFG = 0x01, REG_INT_STAT = 0x02, REG_KEY_LCK_EC = 0x03, REG_KEY_EVENT_A = 0x04, REG_KP_GPIO_1 = 0x1D;
constexpr int COLS = 14, ROWS = 4;
constexpr uint8_t FN = 0xFF; // не код HID: лише перемикає шар
constexpr uint32_t POLL_MS = 10, RETRY_MS = 500;
constexpr int MAX_ERRORS = 5;

using namespace kbd;
constexpr uint8_t letter(char c) {
    return uint8_t(A + (c - 'a'));
}
constexpr uint8_t BASE[ROWS][COLS] = {
    {Grave, D1, D1 + 1, D1 + 2, D1 + 3, D1 + 4, D1 + 5, D1 + 6, D1 + 7, D1 + 8, D0, Minus, Equal, Backspace},
    {Tab, letter('q'), letter('w'), letter('e'), letter('r'), letter('t'), letter('y'), letter('u'), letter('i'), letter('o'),
     letter('p'), LBracket, RBracket, Backslash},
    {FN, LShift, letter('a'), letter('s'), letter('d'), letter('f'), letter('g'), letter('h'), letter('j'), letter('k'),
     letter('l'), Semicolon, Quote, Enter},
    {LCtrl, LGui, LAlt, letter('z'), letter('x'), letter('c'), letter('v'), letter('b'), letter('n'), letter('m'), Comma, Dot,
     Slash, Space},
};

uint8_t fnLayer(uint8_t c) {
    if (c >= D1 && c <= D0)
        return uint8_t(F1 + (c - D1));
    switch (c) {
        case Grave: return Esc;
        case Minus: return uint8_t(F12 - 1);
        case Equal: return F12;
        case Backspace: return Delete;
        case Semicolon: return Up;
        case Comma: return Left;
        case Dot: return Down;
        case Slash: return Right;
        default: return c;
    }
}

bool ready = false, fn = false;
int errors = 0;
uint32_t nextAt = 0;
uint8_t held[ROWS][COLS] = {}; // який код надіслано на натискання: Fn могли відпустити раніше за клавішу

bool write(uint8_t reg, uint8_t v) {
    Wire.beginTransmission(uint8_t(NILKA_TCA8418_ADDR));
    Wire.write(reg);
    Wire.write(v);
    return Wire.endTransmission() == 0;
}

int read(uint8_t reg) {
    Wire.beginTransmission(uint8_t(NILKA_TCA8418_ADDR));
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(uint16_t(NILKA_TCA8418_ADDR), size_t(1), true) != 1)
        return -1;
    return Wire.read();
}

bool setup() {
    // Рядки R0-R6, стовпці C0-C7 — матриця; події клавіш — у чергу
    if (!write(REG_KP_GPIO_1, 0x7F) || !write(REG_KP_GPIO_1 + 1, 0xFF) || !write(REG_KP_GPIO_1 + 2, 0) || !write(REG_CFG, 0x01))
        return false;
    for (int i = 0; i < 16 && read(REG_KEY_EVENT_A) > 0; i++) // натиснуте до старту
        ;
    return write(REG_INT_STAT, 0x1F);
}

void onEvent(uint8_t e) {
    const int n = (e & 0x7F) - 1;
    const int r = n / 10, c = n % 10;
    if (n < 0 || r > 6 || c > 7)
        return;
    const int row = c % 4, col = r * 2 + (c > 3 ? 1 : 0); // матриця -> ряд і місце на корпусі
    const bool down = e & 0x80;
    const uint8_t code = BASE[row][col];
    if (code == FN) {
        fn = down;
        return;
    }
    uint8_t& h = held[row][col];
    if (h) {
        kbd::set(h, false);
        h = 0;
    }
    if (down) {
        h = fn ? fnLayer(code) : code;
        kbd::set(h, true);
    }
}

} // namespace

void begin() {
    Wire.begin(NILKA_I2C_SDA, NILKA_I2C_SCL, 400000);
}

void poll() {
    const uint32_t now = os::millis();
    if (int32_t(now - nextAt) < 0)
        return;
    nextAt = now + POLL_MS;
    if (!ready) {
        if (!setup()) {
            nextAt = now + RETRY_MS;
            if (errors++ == 0)
                os::log("[kbd] TCA8418 not responding\n");
            return;
        }
        ready = true;
        errors = 0;
        os::log("[kbd] TCA8418 ready\n");
        kbd::attach(true);
    }
    const int left = read(REG_KEY_LCK_EC);
    if (left < 0) {
        if (++errors >= MAX_ERRORS) { // шина зависла чи контролер без живлення — усе відпустити й шукати наново
            ready = fn = false;
            errors = 0;
            memset(held, 0, sizeof(held));
            kbd::attach(false);
        }
        return;
    }
    errors = 0;
    for (int i = left & 0x0F; i > 0; i--) {
        const int e = read(REG_KEY_EVENT_A);
        if (e <= 0)
            break;
        onEvent(uint8_t(e));
    }
}

} // namespace tcakbd
} // namespace nilka

#endif
