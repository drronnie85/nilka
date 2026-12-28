// Датчик руху BMI270 (I2C, спільна з клавіатурою й кодеком: Wire сам замикає кожен обмін). Регістри — з документації Bosch.
#include "imu.h"

#include <cmath>

#include "config.h"
#include "os.h"

#if NILKA_HAS_IMU && !defined(NILKA_SIM)
#include <Wire.h>
#endif

namespace nilka {
namespace imu {

#if !NILKA_HAS_IMU

bool available() {
    return false;
}
bool acquire() {
    return false;
}
void release() {
}
bool read(Sample&) {
    return false;
}
uint32_t steps() {
    return 0;
}
void watch(bool) {
}
bool moved() {
    return false;
}

#elif defined(NILKA_SIM) // повільно гойдається; крок — щосекунди

bool available() {
    return true;
}
bool acquire() {
    return true;
}
void release() {
}
bool read(Sample& s) {
    const float t = float(os::millis() % 60000) / 1000;
    s = Sample();
    s.ax = 0.3f * sinf(t * 1.05f);
    s.ay = 0.3f * cosf(t * 0.7f);
    s.az = sqrtf(1 - s.ax * s.ax - s.ay * s.ay);
    s.gz = 10 * sinf(t);
    return true;
}
uint32_t steps() {
    return os::millis() / 1000;
}
void watch(bool) {
}
bool moved() {
    return false;
}

#else

namespace {

constexpr uint8_t ADDR = NILKA_BMI270_ADDR;
constexpr float ACC = 4.0f / 32768, GYR = 2000.0f / 32768; // межі: 4 g, 2000 градусів за секунду

const uint8_t CONFIG[] = {
#include "bmi270_config.inc"
};

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
    return m;
}
struct Guard {
    Guard() {
        mtx().lock();
    }
    ~Guard() {
        mtx().unlock();
    }
};

int users = 0;
bool watching = false;
enum class Mode : uint8_t { None, Off, Motion, Full }; // None — програму ще не завантажено
Mode mode = Mode::None;

bool put(uint8_t reg, const uint8_t* d, size_t n) {
    Wire.beginTransmission(ADDR);
    Wire.write(reg);
    Wire.write(d, n);
    return Wire.endTransmission() == 0;
}
bool put(uint8_t reg, uint8_t v) {
    return put(reg, &v, 1);
}
bool get(uint8_t reg, uint8_t* d, size_t n) {
    Wire.beginTransmission(ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(uint16_t(ADDR), n, true) != n)
        return false;
    for (size_t i = 0; i < n; i++)
        d[i] = uint8_t(Wire.read());
    return true;
}

// Два байти «можливості» датчика: сторінка й регістр 0x30..0x3E (парний)
bool feature(uint8_t page, uint8_t reg, uint16_t clear, uint16_t set) {
    uint8_t v[2];
    if (!put(0x2F, page) || !get(reg, v, 2))
        return false;
    const uint16_t x = uint16_t(((v[0] | v[1] << 8) & ~clear) | set);
    v[0] = uint8_t(x);
    v[1] = uint8_t(x >> 8);
    return put(reg, v, 2);
}

// Програма датчика (8 КБ, ~0,2 с) — раз на ввімкнення живлення
bool load() {
    if (!put(0x7E, 0xB6)) // скинути
        return false;
    os::sleepMs(5);
    bool ok = put(0x7C, 0x00);
    os::sleepMs(2);
    ok = ok && put(0x59, 0x00);
    constexpr size_t STEP = 64;
    for (size_t at = 0; ok && at < sizeof(CONFIG); at += STEP) {
        const uint8_t a[2] = {uint8_t(at / 2 & 15), uint8_t(at / 2 >> 4)};
        ok = put(0x5B, a, 2) && put(0x5E, CONFIG + at, STEP);
    }
    ok = ok && put(0x59, 0x01);
    uint8_t st = 0;
    for (int i = 0; ok && i < 30 && (st & 15) != 1; i++) {
        os::sleepMs(5);
        ok = get(0x21, &st, 1);
    }
    ok = ok && (st & 15) == 1;
    // Кроки; рух: 5 проб по 20 мс, поріг ~80 мг, усі осі
    ok = ok && feature(6, 0x32, 0, 1 << 12) && feature(1, 0x3C, 0x1FFF, 5 | 0xE000) && feature(1, 0x3E, 0x07FF, 160 | 0x8000);
    os::log("[imu] BMI270 %s\n", ok ? "ready" : "failed to start");
    return ok;
}

bool setMode(Mode m) {
    if (mode == m)
        return true;
    if (mode == Mode::None && !load())
        return false;
    bool ok = put(0x7C, 0x00); // регістри доступні лише без сну
    os::sleepMs(1);
    ok = ok && put(0x40, m == Mode::Full ? 0xA8 : 0x17) && put(0x41, 0x01); // прискорення: 100 Гц; рух — 50 Гц, ощадно
    ok = ok && put(0x42, 0xA8) && put(0x43, 0x00);                           // обертання: 100 Гц
    ok = ok && put(0x7D, m == Mode::Full ? 0x06 : m == Mode::Motion ? 0x04 : 0x00);
    if (m != Mode::Full)
        ok = ok && put(0x7C, 0x03);
    else
        os::sleepMs(50); // гіроскоп розганяється
    mode = ok ? m : Mode::None;
    return ok;
}

Mode wanted() {
    return users ? Mode::Full : watching ? Mode::Motion : Mode::Off;
}

} // namespace

bool available() {
    static const bool ok = [] {
        Guard g;
        uint8_t id = 0;
        return get(0x00, &id, 1) && id == 0x24;
    }();
    return ok;
}

bool acquire() {
    if (!available())
        return false;
    Guard g;
    users++;
    if (setMode(Mode::Full))
        return true;
    users--;
    return false;
}

void release() {
    Guard g;
    if (users)
        users--;
    if (mode != Mode::None)
        setMode(wanted());
}

bool read(Sample& s) {
    uint8_t d[12];
    {
        Guard g;
        if (mode != Mode::Full || !get(0x0C, d, sizeof(d)))
            return false;
    }
    float v[6];
    for (int i = 0; i < 6; i++)
        v[i] = float(int16_t(d[i * 2] | d[i * 2 + 1] << 8)) * (i < 3 ? ACC : GYR);
    s.ax = v[0], s.ay = v[1], s.az = v[2];
    s.gx = v[3], s.gy = v[4], s.gz = v[5];
    return true;
}

uint32_t steps() {
    uint8_t d[2];
    Guard g;
    return mode != Mode::None && get(0x1E, d, 2) ? uint32_t(d[0] | d[1] << 8) : 0;
}

void watch(bool on) {
    if (!available())
        return;
    Guard g;
    if (watching == on)
        return;
    watching = on;
    setMode(wanted());
    if (on)
        moved(); // давнє не рахувати
}

bool moved() {
    uint8_t st = 0;
    Guard g;
    return watching && get(0x1C, &st, 1) && (st & 0x40);
}

#endif

} // namespace imu
} // namespace nilka
